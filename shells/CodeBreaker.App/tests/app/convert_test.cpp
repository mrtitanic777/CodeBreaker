// Tests of the conversion pipeline (convert.hpp): the state machine over stand-in routes (stage order, percentages, cancel, failure, the numbered
// output folder), and the real routes on small inputs the tests build or the repository keeps (a Game Boy cartridge, a 32-bit DLL, a 64-bit
// program, random bytes).
#include "app/convert.hpp"

#include <algorithm>
#include <chrono>
#include <thread>

#include "base/config.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/dell_test_image.hpp"
#include "formats/gb.hpp"
#include "formats/xboxone_test_image.hpp"
#include "formats/zip.hpp"

namespace cb::app::convert {
namespace {

namespace stdfs = std::filesystem;

// A route of the stages given, that enters each in turn (calling `during` in it) and writes two files.
Route cv_test_route(std::vector<State> stages, std::function<void(Reporter&)> during = {}) {
    Route route;
    route.name = "test";
    route.stages = stages;
    route.run = [during, stages](Reporter& r, const stdfs::path&, const stdfs::path& work) {
        for (const State s : stages) {
            r.enter(s);
            if (during) during(r);
        }
        fs::write_text(work / "out.c", "int main(void) { return 0; }\n");
        fs::write_text(work / "out.asm", "main:\n ret\n");
    };
    return route;
}

Planner cv_test_planner(Route route, std::string what = "test program") {
    return [route, what](const stdfs::path&) {
        Plan p;
        p.what = what;
        p.route = route;
        return p;
    };
}

struct CvFixture {
    fs::ScopedTempDir dir{"cb_convert"};
    stdfs::path input = dir.path() / "prog.bin";
    stdfs::path root = dir.path() / "Converted";
    std::vector<Progress> seen;
    std::atomic<bool> cancel{false};
    CvFixture() { fs::write_file(input, Bytes{1, 2, 3, 4}); }
    ProgressFn listener() {
        return [this](const Progress& p) { seen.push_back(p); };
    }
    Request request() const { return Request{.input = input, .out_dir = std::nullopt, .converted_root = root}; }
    bool percent_never_goes_down() const {
        int last = 0;
        for (const Progress& p : seen) {
            if (p.percent < last) return false;
            last = p.percent;
        }
        return true;
    }
};

CB_TEST("app.convert.the_stages_come_in_order_and_the_percentage_only_goes_up", [] {
    CvFixture f;
    const Outcome done = convert(f.request(), cv_test_planner(cv_test_route({State::Unpacking, State::Opening, State::Disassembling, State::Decompiling})),
                                 f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    const std::vector<State> expected = {State::Identifying, State::Unpacking, State::Opening, State::Disassembling, State::Decompiling, State::Writing,
                                         State::Done};
    CB_CHECK(done.stages == expected);
    CB_CHECK(f.percent_never_goes_down());
    CB_CHECK_EQ(f.seen.back().percent, 100);
    CB_CHECK_EQ(f.seen.front().percent, 0);
    CB_CHECK_EQ(done.files, 2u);
    CB_CHECK(done.output == f.root / "prog");
    CB_CHECK(fs::read_text(done.output / "out.c").find("main") != std::string::npos);
    CB_CHECK(!stdfs::exists(f.root / "prog.partial"));   // the staging folder is gone
});

CB_TEST("app.convert.a_route_that_builds_builds_in_the_output_folder_after_writing", [] {
    CvFixture f;
    Route route = cv_test_route({State::Opening});
    stdfs::path built_in;
    route.build = [&built_in](Reporter& r, const stdfs::path& out) {
        CB_CHECK(stdfs::exists(out / "out.c"));   // every file is in place before the build
        built_in = out;
        r.count(1, 1, "game.exe");
        r.note("Built game.exe.");
        r.compiled({Compiled::State::Built, "build/game.exe", "Ready to run."});
    };
    const Outcome done = convert(f.request(), cv_test_planner(route), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    const std::vector<State> expected = {State::Identifying, State::Opening, State::Writing, State::Building, State::Done};
    CB_CHECK(done.stages == expected);
    CB_CHECK(built_in == f.root / "prog" && done.output == built_in);
    CB_CHECK_EQ(done.checked, "Built game.exe.");
    CB_CHECK_EQ(compiled_words(done.compiled), "Compiled: yes, build/game.exe. Ready to run.");
    CB_CHECK(f.percent_never_goes_down());

    // a build that fails: the run fails, says why and where the source is, and the source stays
    CvFixture g;
    Route failing = cv_test_route({State::Opening});
    failing.build = [](Reporter&, const stdfs::path&) { throw std::runtime_error("The converted C++ did not build."); };
    const Outcome broken = convert(g.request(), cv_test_planner(failing), nullptr, g.cancel);
    CB_CHECK(broken.state == State::Failed);
    CB_CHECK(broken.message.starts_with("The converted C++ did not build. The source is in "));
    CB_CHECK(broken.compiled.state == Compiled::State::Failed);

    // a cancel while it is compiled stops the compile and keeps the source
    CvFixture s;
    Route stopped = cv_test_route({State::Opening});
    stopped.build = [&s](Reporter& r, const stdfs::path&) {
        s.cancel = true;
        r.check();
    };
    const Outcome half = convert(s.request(), cv_test_planner(stopped), nullptr, s.cancel);
    CB_CHECK(half.state == State::Done);
    CB_CHECK(stdfs::exists(half.output / "out.c"));
    CB_CHECK_EQ(compiled_words(half.compiled), "Compiled: no, you stopped it. There is source code only, no program to run.");

    // a route that says nothing of a build: the person is told that none was attempted
    CvFixture h;
    const Outcome plain = convert(h.request(), cv_test_planner(cv_test_route({State::Opening})), nullptr, h.cancel);
    CB_CHECK_EQ(compiled_words(plain.compiled), "Compiled: not attempted. There is source code only, no program to run.");
    CB_CHECK(stdfs::exists(g.root / "prog" / "out.c"));
});

CB_TEST("app.convert.stages_a_file_does_not_need_are_left_out", [] {
    CvFixture f;
    const Outcome done = convert(f.request(), cv_test_planner(cv_test_route({State::Opening, State::Disassembling})), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    CB_CHECK(std::find(done.stages.begin(), done.stages.end(), State::Unpacking) == done.stages.end());
    CB_CHECK(std::find(done.stages.begin(), done.stages.end(), State::Decompiling) == done.stages.end());
});

CB_TEST("app.convert.counts_inside_a_stage_move_the_percentage_honestly", [] {
    CvFixture f;
    Route route;
    route.name = "counts";
    route.stages = {State::Decompiling};
    route.weights = {{State::Identifying, 0}, {State::Decompiling, 100}, {State::Writing, 0}};
    route.run = [](Reporter& r, const stdfs::path&, const stdfs::path& work) {
        r.enter(State::Decompiling);
        for (std::uint64_t i = 0; i <= 4; ++i) r.count(i, 4, std::to_string(i) + " of 4 functions");
        fs::write_text(work / "a.c", "x");
    };
    const Outcome done = convert(f.request(), cv_test_planner(route), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    std::vector<int> in_stage;
    for (const Progress& p : f.seen)
        if (p.state == State::Decompiling && p.total == 4 && (in_stage.empty() || in_stage.back() != p.percent)) in_stage.push_back(p.percent);   // (a slow moment may repeat a count while the stream trickles)
    // 0, 25, 50, 75 as counted; the last count is 99 (100 is Done's alone)
    const std::vector<int> expected = {0, 25, 50, 75, 99};
    CB_CHECK(in_stage == expected);
    CB_CHECK(f.percent_never_goes_down());
});

CB_TEST("app.convert.the_stream_carries_the_files_first_bytes_the_source_written_and_the_files_moved", [] {
    CvFixture f;
    Route route = cv_test_route({State::Opening, State::Disassembling});
    const Outcome done = convert(f.request(), cv_test_planner(route), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    std::vector<std::string> lines;
    for (const Progress& p : f.seen) lines.insert(lines.end(), p.lines.begin(), p.lines.end());
    CB_CHECK(!lines.empty());
    CB_CHECK_EQ(lines.front().substr(0, 18), std::string("0000  01 02 03 04 "));   // the input's first bytes, while it is identified
    const auto has = [&](std::string_view s) { return std::find(lines.begin(), lines.end(), s) != lines.end(); };
    CB_CHECK(has("=== out.asm ==="));          // each source file the route wrote, by name, then its text
    CB_CHECK(has("main:"));
    CB_CHECK(has("int main(void) { return 0; }"));
    CB_CHECK(has("-> out.c"));                 // and the files moved into the output folder
    for (const Progress& p : f.seen) CB_CHECK(p.lines.size() <= 12);   // a few at a time: the stream trickles
    CB_CHECK(f.percent_never_goes_down());
    CB_CHECK_EQ(fs::read_text(done.output / "out.asm"), std::string("main:\n ret\n"));   // what is written is untouched
});

CB_TEST("app.convert.a_route_may_stream_lines_of_its_own", [] {
    CvFixture f;
    Route route = cv_test_route({State::Disassembling}, [](Reporter& r) { r.preview("mov ax, 4C00h"); });
    const Outcome done = convert(f.request(), cv_test_planner(route), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    bool found = false;
    for (const Progress& p : f.seen) found = found || std::find(p.lines.begin(), p.lines.end(), "mov ax, 4C00h") != p.lines.end();
    CB_CHECK(found);
});

// The progress of a quiet moment repeats the last detail. Its text was freed before it was read (Windows XP: a crash after "97 of 97 functions").
CB_TEST("app.convert.a_quiet_moment_repeats_the_detail_as_it_was", [] {
    CvFixture f;
    const std::string detail = "97 of 97 functions, a text too long to lie inside the string itself";
    Route route = cv_test_route({State::Decompiling}, [&detail](Reporter& r) {
        for (int i = 0; i < 60; ++i) r.preview("line " + std::to_string(i));
        r.count(97, 97, detail);
        for (int i = 0; i < 3; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(90));
            r.check();
        }
    });
    const Outcome done = convert(f.request(), cv_test_planner(route), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    int reports = 0;
    for (const Progress& p : f.seen) {
        if (p.total != 97) continue;
        ++reports;
        CB_CHECK_EQ(p.detail, detail);
    }
    CB_CHECK(reports >= 3);   // (the count, and the quiet moments while lines waited)
});

CB_TEST("app.convert.a_route_may_record_the_functions_of_its_result_and_a_route_that_does_not_leaves_none", [] {
    CvFixture f;
    Route route = cv_test_route({State::Decompiling}, [](Reporter& r) {
        FunctionRecord a{"LZRead", "0x11F0", FunctionVerdict::Differs, "out.c", 1};
        FunctionRecord b{"LZInit", "0x1024", FunctionVerdict::Matches, "out.c", 9};
        r.functions({a, b}, true);
    });
    const Outcome done = convert(f.request(), cv_test_planner(route), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    CB_CHECK_EQ(done.functions.size(), 2u);
    CB_CHECK(done.functions[0].verdict == FunctionVerdict::Differs && done.functions[1].name == "LZInit" && done.functions[1].source_line == 9);
    CB_CHECK(done.can_recheck);
    CvFixture g;
    const Outcome plain = convert(g.request(), cv_test_planner(cv_test_route({State::Decompiling})), g.listener(), g.cancel);
    CB_CHECK(plain.state == State::Done && plain.functions.empty() && !plain.can_recheck);   // (nothing is said about a function nobody judged)
});

CB_TEST("app.convert.a_cancel_in_the_middle_ends_cancelled_and_leaves_nothing", [] {
    CvFixture f;
    ProgressFn cancelling = [&f](const Progress& p) {
        f.seen.push_back(p);
        if (p.state == State::Disassembling) f.cancel = true;
    };
    const Outcome done = convert(
        f.request(), cv_test_planner(cv_test_route({State::Opening, State::Disassembling, State::Decompiling}, [](Reporter& r) { r.check(); })), cancelling, f.cancel);
    CB_CHECK(done.state == State::Cancelled);
    CB_CHECK(done.stages.back() == State::Cancelled);
    CB_CHECK(std::find(done.stages.begin(), done.stages.end(), State::Writing) == done.stages.end());
    CB_CHECK(done.output.empty());
    CB_CHECK(!stdfs::exists(f.root / "prog"));
    CB_CHECK(!stdfs::exists(f.root / "prog.partial"));
});

CB_TEST("app.convert.a_failure_says_what_went_wrong", [] {
    CvFixture f;
    Route route = cv_test_route({State::Opening});
    route.run = [](Reporter& r, const stdfs::path&, const stdfs::path&) {
        r.enter(State::Opening);
        throw std::runtime_error("the file is cut short");
    };
    const Outcome done = convert(f.request(), cv_test_planner(route), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Failed);
    CB_CHECK_EQ(done.message, "the file is cut short");
    CB_CHECK(!stdfs::exists(f.root / "prog.partial"));
});

CB_TEST("app.convert.a_route_that_finds_it_cannot_convert_ends_unsupported", [] {
    CvFixture f;
    Route route = cv_test_route({State::Opening});
    route.run = [](Reporter& r, const stdfs::path&, const stdfs::path&) {
        r.enter(State::Opening);
        throw NotConvertible("This is a 64-bit program.");
    };
    const Outcome done = convert(f.request(), cv_test_planner(route), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Unsupported);
    CB_CHECK_EQ(done.message, "This is a 64-bit program.");
});

CB_TEST("app.convert.a_file_with_no_route_is_unsupported_and_says_what_it_is", [] {
    CvFixture f;
    Planner planner = [](const stdfs::path&) {
        Plan p;
        p.what = "PNG image";
        return p;
    };
    const Outcome done = convert(f.request(), planner, f.listener(), f.cancel);
    CB_CHECK(done.state == State::Unsupported);
    CB_CHECK_EQ(done.what, "PNG image");
    CB_CHECK_EQ(done.message, "This looks like a PNG image. CodeBreaker cannot convert it.");
    const std::vector<State> expected = {State::Identifying, State::Unsupported};
    CB_CHECK(done.stages == expected);
    CB_CHECK(!stdfs::exists(f.root));
});

CB_TEST("app.convert.a_missing_file_fails", [] {
    CvFixture f;
    Request r = f.request();
    r.input = f.dir.path() / "nothing.exe";
    const Outcome done = convert(r, cv_test_planner(cv_test_route({State::Opening})), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Failed);
});

CB_TEST("app.convert.the_output_is_never_written_over_a_numbered_sibling_instead", [] {
    CvFixture f;
    const Planner planner = cv_test_planner(cv_test_route({State::Opening}));
    const Outcome first = convert(f.request(), planner, nullptr, f.cancel);
    const Outcome second = convert(f.request(), planner, nullptr, f.cancel);
    const Outcome third = convert(f.request(), planner, nullptr, f.cancel);
    CB_CHECK(first.output == f.root / "prog");
    CB_CHECK(second.output == f.root / "prog_2");
    CB_CHECK(third.output == f.root / "prog_3");
    Request explicit_out = f.request();
    explicit_out.out_dir = f.dir.path() / "mine";
    const Outcome a = convert(explicit_out, planner, nullptr, f.cancel);
    const Outcome b = convert(explicit_out, planner, nullptr, f.cancel);
    CB_CHECK(a.output == f.dir.path() / "mine");
    CB_CHECK(b.output == f.dir.path() / "mine_2");
});

CB_TEST("app.convert.the_article_agrees_with_the_sound", [] {
    CB_CHECK_EQ(with_article("PNG image"), "a PNG image");
    CB_CHECK_EQ(with_article("MP3 audio"), "an MP3 audio");
    CB_CHECK_EQ(with_article("ELF executable"), "an ELF executable");
    CB_CHECK_EQ(with_article("Xbox 360 executable"), "an Xbox 360 executable");
    CB_CHECK_EQ(with_article("original Xbox executable"), "an original Xbox executable");
    CB_CHECK_EQ(with_article("ZIP archive"), "a ZIP archive");
    CB_CHECK_EQ(with_article("JPEG image"), "a JPEG image");
});

// ---- the real routes ---------------------------------------------------------------------------------------------------------------------

// A Game Boy cartridge of its own: NOP; JP $0150, a main loop and a subroutine (as source/console_writer_gb_test.cpp has it).
Bytes cv_cartridge() {
    Bytes rom(0x8000, 0xFF);
    rom[0x40] = 0xD9;
    const Bytes entry = {0x00, 0xC3, 0x50, 0x01};
    std::copy(entry.begin(), entry.end(), rom.begin() + 0x100);
    std::copy(formats::gb::kLogo.begin(), formats::gb::kLogo.end(), rom.begin() + 0x104);
    std::fill(rom.begin() + 0x134, rom.begin() + 0x150, std::uint8_t{0});
    const std::string_view title = "DEMO";
    std::copy(title.begin(), title.end(), rom.begin() + 0x134);
    rom[0x143] = 0;
    rom[0x147] = 0;
    const Bytes main_code = {0xCD, 0x70, 0x01, 0xF0, 0x44, 0xFE, 0x90, 0x20, 0xFA, 0x21, 0x80, 0x01, 0xEA, 0x00, 0x20, 0xC3, 0x5F, 0x01};
    std::copy(main_code.begin(), main_code.end(), rom.begin() + 0x150);
    const Bytes sub = {0x3E, 0x91, 0xE0, 0x40, 0xC9};
    std::copy(sub.begin(), sub.end(), rom.begin() + 0x170);
    return rom;
}

CB_TEST("app.convert.a_game_boy_cartridge_becomes_assembly_source", [] {
    CvFixture f;
    f.input = f.dir.path() / "demo.gb";
    fs::write_file(f.input, cv_cartridge());
    const Outcome done = convert(f.request(), standard_planner(), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    CB_CHECK_EQ(done.route, "machine:gb");
    // a console program has no C: Opening, Disassembling, Writing
    const std::vector<State> expected = {State::Identifying, State::Opening, State::Disassembling, State::Writing, State::Done};
    CB_CHECK(done.stages == expected);
    CB_CHECK(f.percent_never_goes_down());
    CB_CHECK(stdfs::exists(done.output / "demo.asm"));
    CB_CHECK(!stdfs::exists(done.output / "demo.built.gb"));   // the program the writer built again to check itself is not source
});

CB_TEST("app.convert.a_game_in_a_zip_is_found_and_converted", [] {
    CvFixture f;
    f.input = f.dir.path() / "games.zip";
    formats::ZipWriter zip;
    zip.add("old/demo.gb", cv_cartridge());
    zip.add("readme.txt", Bytes{'h', 'i'});
    fs::write_file(f.input, zip.finish());
    const Outcome done = convert(f.request(), standard_planner(), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    CB_CHECK_EQ(done.route, "container");
    CB_CHECK(stdfs::exists(done.output / "demo" / "demo.asm"));
});

CB_TEST("app.convert.a_dell_bios_update_is_converted_as_what_it_holds", [] {
    CvFixture f;
    f.input = f.dir.path() / "D9999A07.EXE";
    fs::write_file(f.input, formats::dell_test::updater());
    const Plan plan = standard_planner()(f.input);
    CB_CHECK_EQ(plan.what, std::string("Dell BIOS update"));
    CB_CHECK(plan.route && plan.route->name == "container");   // (the updater alone would be "pe")
});

CB_TEST("app.convert.random_bytes_are_unsupported", [] {
    CvFixture f;
    Bytes noise(4096);
    std::uint32_t x = 0x9E3779B9u;
    for (std::uint8_t& b : noise) {
        x = x * 1664525u + 1013904223u;
        b = static_cast<std::uint8_t>(x >> 24);
    }
    noise[0] = 0x07;   // (no file magic)
    noise[1] = 0x13;
    fs::write_file(f.input, noise);
    const Outcome done = convert(f.request(), standard_planner(), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Unsupported);
    CB_CHECK(!done.message.empty());
    CB_CHECK(!stdfs::exists(f.root));
});

CB_TEST("app.convert.a_png_is_unsupported_and_says_it_is_a_png", [] {
    CvFixture f;
    Bytes png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    png.resize(64, 0);
    fs::write_file(f.input, png);
    const Outcome done = convert(f.request(), standard_planner(), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Unsupported);
    CB_CHECK(done.message.find("a PNG image") != std::string::npos);
});

CB_TEST("app.convert.a_32_bit_dll_is_disassembled_and_decompiled", [] {
    CvFixture f;
    f.input = testing::data_path("formats/testdata/lz32.dll");
    const Outcome done = convert(f.request(), standard_planner(), f.listener(), f.cancel);
    if (done.state == State::Failed) {   // (the decompiler program is not set up either)
        CB_CHECK(done.message.find("decompiler") != std::string::npos);
        return;
    }
    CB_CHECK(done.state == State::Done);
    const std::vector<State> expected = {State::Identifying, State::Opening, State::Disassembling, State::Decompiling, State::Writing, State::Done};
    CB_CHECK(done.stages == expected);
    CB_CHECK(f.percent_never_goes_down());
    CB_CHECK(stdfs::exists(done.output / "lz32.h"));   // (its source files, and how far each is known: pe_split)
    CB_CHECK(stdfs::exists(done.output / "lz32_part01.c"));
    CB_CHECK(stdfs::exists(done.output / "SOURCE_FILES.txt"));
    CB_CHECK(stdfs::exists(done.output / "lz32.dll.asm"));
    // the built program: assembled from that source, the original byte for byte, with a note of how it was made
    CB_CHECK(stdfs::exists(done.output / "build" / "lz32.dll"));
    CB_CHECK(compiled_words(done.compiled).starts_with("Compiled: yes, build/lz32.dll. Ready to run: it is the original byte for byte."));
    CB_CHECK(fs::read_file(done.output / "build" / "lz32.dll") == fs::read_file(f.input));
    CB_CHECK(fs::read_text(done.output / "build" / "BUILD.txt").find("It is the original program byte for byte") != std::string::npos);
    bool counted = false;   // real counts from the decompiler: functions of the total
    for (const Progress& p : f.seen) counted = counted || (p.state == State::Decompiling && p.total > 0 && p.done == p.total);
    CB_CHECK(counted);
});

CB_TEST("app.convert.a_64_bit_windows_program_becomes_its_c_with_no_whole_file_assembly", [] {
    CvFixture f;
    f.input = f.dir.path() / "demo.exe";
    fs::write_file(f.input, formats::xboxone_test::pe(false));   // (an x64 PE32+ without the app-sandbox flag: an ordinary Windows program)
    const Outcome done = convert(f.request(), standard_planner(), f.listener(), f.cancel);
    CB_CHECK_EQ(done.route, "pe64");
    if (done.state == State::Failed) {   // (the decompiler program is not set up)
        CB_CHECK(done.message.find("decompiler") != std::string::npos);
        return;
    }
    CB_CHECK(done.state == State::Done);
    const std::vector<State> expected = {State::Identifying, State::Opening, State::Decompiling, State::Checking, State::Writing, State::Done};
    CB_CHECK(done.stages == expected);
    CB_CHECK(f.percent_never_goes_down());
    // judged as `check` does (the win64 lane), or not judged and why (Visual C++'s x64 compiler is not installed)
    CB_CHECK(done.checked.find("judged in the win64 lane") != std::string::npos || done.checked.starts_with("Not judged."));
    CB_CHECK(!stdfs::exists(done.output / "demo.exe.asm"));   // (the whole-file NASM source is `convert --asm`'s)
    CB_CHECK(!stdfs::exists(done.output / "build" / "demo.exe"));
    CB_CHECK(done.compiled.state == Compiled::State::NotTried && !done.compiled.words.empty());
    CB_CHECK(stdfs::exists(done.output / "demo.c"));   // its C, as the decompiler gives it (nothing in it says C++)
    CB_CHECK(fs::read_text(done.output / "demo.c").find("Sleep") != std::string::npos);
    CB_CHECK(fs::read_text(done.output / "demo.c").find("#include \"demo.h\"") != std::string::npos);   // (with the types and declarations it is compiled with)
    CB_CHECK(fs::read_text(done.output / "demo.h").find("typedef") != std::string::npos);
});

CB_TEST("app.convert.a_32_bit_program_with_much_code_goes_straight_to_its_c", [] {
    // lz32.dll as it is: written whole as assembly too. Its last section made 3 MB of code: decompiled only
    const stdfs::path lz32 = testing::data_path("formats/testdata/lz32.dll");
    const Plan small = standard_planner()(lz32);
    CB_CHECK(small.route.has_value());
    CB_CHECK(std::ranges::find(small.route->stages, State::Disassembling) != small.route->stages.end());
    CvFixture f;
    Bytes pe = fs::read_file(lz32);
    const std::uint32_t lfanew = pe[0x3C] | pe[0x3D] << 8 | pe[0x3E] << 16 | static_cast<std::uint32_t>(pe[0x3F]) << 24;
    const std::uint32_t sections = pe[lfanew + 6] | pe[lfanew + 7] << 8, optional = pe[lfanew + 20] | pe[lfanew + 21] << 8;
    const std::size_t last = lfanew + 24 + optional + 40 * (sections - 1);
    const std::uint32_t raw = 3u << 20;
    const auto put32 = [&](std::size_t at, std::uint32_t v) {
        for (int k = 0; k < 4; ++k) pe[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (8 * k));
    };
    put32(last + 16, raw);                                     // raw size
    put32(last + 20, static_cast<std::uint32_t>(pe.size()));   // raw pointer: the bytes appended
    put32(last + 36, 0x60000020);                              // code, executable, readable
    pe.resize(pe.size() + raw, 0x90);
    f.input = f.dir.path() / "big.dll";
    fs::write_file(f.input, pe);
    const Plan big = standard_planner()(f.input);
    CB_CHECK(big.route.has_value());
    CB_CHECK_EQ(big.route->name, std::string("pe"));
    CB_CHECK(std::ranges::find(big.route->stages, State::Disassembling) == big.route->stages.end());
    CB_CHECK(std::ranges::find(big.route->stages, State::Decompiling) != big.route->stages.end());
});

CB_TEST("app.convert.a_packed_64_bit_program_is_refused_at_once_and_says_why", [] {
    namespace xt = formats::xboxone_test;
    CvFixture f;
    Bytes pe = xt::pe(false);
    // a third section, executable: 128 KB of noise (what a packed program's code is on disk); the entry point stays in .text
    const std::uint32_t raw = 0x20000;
    xt::put16(pe, 0x86, 3);
    xt::put32(pe, 0x98 + 56, 0x14000 + raw);   // size of image
    const std::size_t s = 0x188 + 2 * 40;
    xt::put_text(pe, s, ".big");
    xt::put32(pe, s + 8, raw * 4);
    xt::put32(pe, s + 12, 0x4000);
    xt::put32(pe, s + 16, raw);
    xt::put32(pe, s + 20, static_cast<std::uint32_t>(pe.size()));
    xt::put32(pe, s + 36, 0x60000020);
    std::uint32_t x = 12345;
    for (std::uint32_t k = 0; k < raw; ++k) {
        x = x * 1103515245u + 12345u;
        pe.push_back(static_cast<std::uint8_t>(x >> 24));
    }
    f.input = f.dir.path() / "packed.exe";
    fs::write_file(f.input, pe);
    const Outcome done = convert(f.request(), standard_planner(), f.listener(), f.cancel);
    CB_CHECK_EQ(done.route, "pe64");
    CB_CHECK(done.state != State::Done);
    CB_CHECK(done.message.find("packed") != std::string::npos);
    CB_CHECK(std::ranges::find(done.stages, State::Decompiling) == done.stages.end());   // (refused while opening it)
});

CB_TEST("app.convert.a_program_packed_by_upx_is_unpacked_then_converted", [] {
    CvFixture f;
    f.input = f.dir.path() / "upx_tiny_nrv2b.exe";
    stdfs::copy_file(testing::data_path("formats/testdata/upx_tiny_nrv2b.exe"), f.input);
    const Outcome done = convert(f.request(), standard_planner(), f.listener(), f.cancel);
    CB_CHECK_EQ(done.route, "upx+pe64");
    CB_CHECK(!done.stages.empty() && done.stages.size() > 1 && done.stages[1] == State::Unpacking);
    // the program it held, as `upx -d` gives it back, kept beside the source
    CB_CHECK(stdfs::exists(done.output / "unpacked" / "upx_tiny_nrv2b.exe"));
    CB_CHECK(fs::read_file(done.output / "unpacked" / "upx_tiny_nrv2b.exe") == fs::read_file(testing::data_path("formats/testdata/upx_tiny_upxd.exe")));
    if (done.state == State::Failed) {   // (the decompiler program is not set up)
        CB_CHECK(done.message.find("decompiler") != std::string::npos);
        throw cb::testing::Skipped("needs the decompiler program set up");
    }
    CB_CHECK(done.state == State::Done);
    CB_CHECK(stdfs::exists(done.output / "upx_tiny_nrv2b.c") || stdfs::exists(done.output / "upx_tiny_nrv2b.cpp"));
});

CB_TEST("app.convert.a_windows_program_for_arm64_is_refused_and_names_the_processor", [] {
    CvFixture f;
    Bytes pe = formats::xboxone_test::pe(false);
    const std::uint32_t lfanew = pe[0x3C] | pe[0x3D] << 8;
    formats::xboxone_test::put16(pe, lfanew + 4, 0xAA64);
    f.input = f.dir.path() / "arm.exe";
    fs::write_file(f.input, pe);
    const Outcome done = convert(f.request(), standard_planner(), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Unsupported);
    CB_CHECK(done.message.find("arm64") != std::string::npos);
});

CB_TEST("app.convert.a_dotnet_program_goes_to_csharp_not_to_assembly", [] {
    CvFixture f;
    Bytes pe = formats::xboxone_test::pe(false);
    formats::xboxone_test::put32(pe, 0x98 + 112 + 14 * 8, 0x2000);   // a CLR header (the bytes there are not one: ILSpy, when it is set up, fails)
    formats::xboxone_test::put32(pe, 0x98 + 112 + 14 * 8 + 4, 0x48);
    f.input = f.dir.path() / "app.exe";
    fs::write_file(f.input, pe);
    const Outcome done = convert(f.request(), standard_planner(), f.listener(), f.cancel);
    CB_CHECK_EQ(done.route, "dotnet");
    CB_CHECK(done.state != State::Done);
    CB_CHECK(!stdfs::exists(f.root) || !stdfs::exists(done.output / "app.exe.asm"));
});

// ---- a language other than Original: translating through the hub ---------------------------------------------------------------------------

namespace cap = cb::translate::capability;

// A fixture whose input is a source file of the repository's translator corpus, and whose output folder is under work.
struct CvTranslateFixture : CvFixture {
    CvTranslateFixture(const std::string& corpus_file) {
        input = testing::data_path("../tools/tests/translate/corpus/" + corpus_file);
    }
};

bool cv_tools_for(const std::string& from, const std::string& to) { return cap::missing_tool(*cap::find_path(from, to)).empty(); }

CB_TEST("app.convert.translating_and_checking_are_stages_between_decompiling_and_writing", [] {
    CB_CHECK_EQ(std::string(state_name(State::Translating)), "translating");
    CB_CHECK_EQ(std::string(state_name(State::Checking)), "checking");
    CB_CHECK_EQ(std::string(state_label(State::Translating)), "Translating");
    CB_CHECK_EQ(std::string(state_label(State::Checking)), "Checking");
    CB_CHECK(is_stage(State::Translating) && is_stage(State::Checking) && !is_final(State::Checking));
    CvFixture f;
    Route route = cv_test_route({State::Opening, State::Translating, State::Checking}, [](Reporter& r) {
        r.count(0, 4, "0 of 4 functions");
        r.count(4, 4, "4 of 4 functions");
        r.note("both printed the same");
    });
    const Outcome done = convert(f.request(), cv_test_planner(route), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    const std::vector<State> expected = {State::Identifying, State::Opening, State::Translating, State::Checking, State::Writing, State::Done};
    CB_CHECK(done.stages == expected);
    CB_CHECK(f.percent_never_goes_down());
    CB_CHECK_EQ(done.checked, "both printed the same");
});

CB_TEST("app.convert.an_unsupported_target_is_refused_before_any_work_and_says_why", [] {
    CvTranslateFixture f("csharp/Sieve.cs");
    f.root = f.dir.path() / "Converted";
    const Outcome done = convert(f.request(), standard_planner("python"), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Unsupported);
    CB_CHECK(done.message.starts_with("Python output is not supported yet."));
    CB_CHECK(done.message.find("C#") != std::string::npos);   // (what it can write from C# source is named)
    const std::vector<State> expected = {State::Identifying, State::Unsupported};
    CB_CHECK(done.stages == expected);   // no stage of work was entered
    CB_CHECK(!stdfs::exists(f.root));
    // a pair that has a back end but no path (C# to Java, Go and Rust have one; C# to Pascal has a rule set but no file path yet)
    const Outcome pascal = convert(f.request(), standard_planner("pascal"), nullptr, f.cancel);
    CB_CHECK(pascal.state == State::Unsupported);
    CB_CHECK(pascal.message.starts_with("C# to Pascal is not supported yet."));
    // an unknown name
    CB_CHECK(convert(f.request(), standard_planner("cobol"), nullptr, f.cancel).state == State::Unsupported);
});

CB_TEST("app.convert.source_code_with_the_target_original_is_refused_and_names_the_choices", [] {
    CvTranslateFixture f("csharp/Sieve.cs");
    const Outcome done = convert(f.request(), standard_planner("original"), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Unsupported);
    CB_CHECK_EQ(done.what, "C# source code");
    CB_CHECK(done.message.find("already") != std::string::npos);
    CB_CHECK(done.stages.size() == 2);
});

CB_TEST("app.convert.a_program_cannot_be_translated_yet_and_original_is_unchanged", [] {
    // (Java is a target only where a JDK is: without one the conversion stops at that, before what this checks)
    if (!cap::missing_tool("jdk").empty()) throw testing::Skipped("needs a JDK");
    CvFixture f;
    f.input = testing::data_path("formats/testdata/lz32.dll");
    const Outcome done = convert(f.request(), standard_planner("java"), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Unsupported);
    CB_CHECK_EQ(done.message.substr(0, 54), "Translating a decompiled program is not available yet.");   // (C to Java exists for C source since daba9397c; a decompiled program's L2 is not C source)
    CB_CHECK(!stdfs::exists(f.root));
    // the lists the window shows
    const std::vector<cap::Target> list = targets_for(f.input);
    CB_CHECK(list.front().id == "original" && list.front().supported);
    CB_CHECK(!list[1].supported && !list[1].reason.empty());
});

CB_TEST("app.convert.csharp_source_becomes_cpp17_and_is_done_only_because_both_programs_agree", [] {
    if (!cv_tools_for("csharp", "cpp17")) throw cb::testing::Skipped("needs the tools for csharp to cpp17");
    CvTranslateFixture f("csharp/Sieve.cs");
    const Outcome done = convert(f.request(), standard_planner("cpp17"), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    CB_CHECK_EQ(done.route, "translate:csharp:cpp17");
    const std::vector<State> expected = {State::Identifying, State::Opening, State::Translating, State::Checking, State::Writing, State::Done};
    CB_CHECK(done.stages == expected);
    CB_CHECK(f.percent_never_goes_down());
    CB_CHECK(done.output == f.root / "Sieve_cpp17");
    CB_CHECK(stdfs::exists(done.output / "Sieve.cpp"));
    CB_CHECK(!done.checked.empty());
    CB_CHECK(!stdfs::exists(f.root / "Sieve_cpp17.partial"));
    bool counted_functions = false, steps = false;   // real counts in both stages
    for (const Progress& p : f.seen) {
        counted_functions = counted_functions || (p.state == State::Translating && p.total > 0 && p.done == p.total && p.detail.find("functions") != std::string::npos);
        steps = steps || (p.state == State::Checking && p.total == 4 && p.done == 4);
    }
    CB_CHECK(counted_functions);
    CB_CHECK(steps);
    // asked again, the folder is not written into: a numbered sibling
    CB_CHECK(convert(f.request(), standard_planner("cpp17"), nullptr, f.cancel).output == f.root / "Sieve_cpp17_2");
});

CB_TEST("app.convert.python_source_becomes_cpp17", [] {
    if (!cv_tools_for("python", "cpp17")) throw cb::testing::Skipped("needs the tools for python to cpp17");
    CvTranslateFixture f("python/Generators.py");
    const Outcome done = convert(f.request(), standard_planner("C++17"), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Done);
    CB_CHECK(stdfs::exists(done.output / "Generators.cpp"));
    CB_CHECK(done.checked.find("CPython") != std::string::npos);
    CB_CHECK(f.percent_never_goes_down());
});

CB_TEST("app.convert.a_translation_that_cannot_be_proved_leaves_nothing", [] {
    if (!cv_tools_for("python", "cpp17")) throw cb::testing::Skipped("needs the tools for python to cpp17");
    CvFixture f;
    f.input = f.dir.path() / "plain.py";
    fs::write_text(f.input, "def double(x):\n    return x * 2\n");
    const Outcome done = convert(f.request(), standard_planner("cpp17"), f.listener(), f.cancel);
    CB_CHECK(done.state == State::Unsupported);   // (nothing to run beside CPython: not translated, not guessed)
    CB_CHECK(done.message.find("run_*") != std::string::npos);
    CB_CHECK(done.output.empty());
    CB_CHECK(!stdfs::exists(f.root / "plain_cpp17"));
    CB_CHECK(!stdfs::exists(f.root / "plain_cpp17.partial"));
});

CB_TEST("app.convert.a_cancel_while_translating_stops_the_run", [] {
    if (!cv_tools_for("csharp", "cpp17")) throw cb::testing::Skipped("needs the tools for csharp to cpp17");
    CvTranslateFixture f("csharp/Sieve.cs");
    ProgressFn cancelling = [&f](const Progress& p) {
        f.seen.push_back(p);
        if (p.state == State::Translating && p.total > 0) f.cancel = true;
    };
    const Outcome done = convert(f.request(), standard_planner("cpp17"), cancelling, f.cancel);
    CB_CHECK(done.state == State::Cancelled);
    CB_CHECK(!stdfs::exists(f.root / "Sieve_cpp17"));
    CB_CHECK(!stdfs::exists(f.root / "Sieve_cpp17.partial"));
});

CB_TEST("app.convert.the_language_last_chosen_is_remembered_per_user", [] {
    fs::ScopedTempDir dir{"cb_convert_settings"};
    const std::string settings_path = fs::to_text(dir.path() / "app.json");
    fs::ScopedEnv named("CB_APP_SETTINGS", std::string_view(settings_path));
    CB_CHECK_EQ(remembered_target(), "original");   // (nothing remembered yet)
    remember_target("cpp17");
    CB_CHECK_EQ(remembered_target(), "cpp17");
    remember_target("csharp");
    CB_CHECK_EQ(remembered_target(), "csharp");
    fs::write_text(dir.path() / "app.json", "not json");   // (an unreadable setting is no setting)
    CB_CHECK_EQ(remembered_target(), "original");
});

CB_TEST("app.convert.the_picker_and_the_hint_take_source_files_too", [] {
    const std::vector<std::string> extensions = program_extensions();
    for (const char* e : {".exe", ".cs", ".py", ".java"}) CB_CHECK(std::find(extensions.begin(), extensions.end(), e) != extensions.end());
    CB_CHECK(drop_hint().find(".cs") != std::string::npos);
    CB_CHECK(drop_hint().find(".exe") != std::string::npos);
});

// A Minecraft workspace made in the test (the shape of one, nothing of the game): dropped at any folder inside it, Convert takes the whole game.
CB_TEST("app.convert.a_minecraft_workspace_folder_is_converted_whole", [] {
    fs::ScopedTempDir dir{"cb_convert_rmcp"};
    const stdfs::path root = dir.path() / "ws";
    fs::write_text(root / "options.cfg", "setup=in-20100213\n");
    fs::write_text(root / "conf" / "version.json", R"({"id": "in-20100213"})");
    const stdfs::path mc = root / "minecraft";
    fs::write_text(mc / "src" / "net" / "minecraft" / "client" / "MinecraftApplet.java", "package net.minecraft.client;\npublic class MinecraftApplet extends Applet {}");
    fs::write_text(mc / "src" / "util" / "MathHelper.java", "package util;\npublic class MathHelper {}");
    for (const stdfs::path& dropped : {mc, mc / "src" / "net" / "minecraft" / "client", root}) {
        const Plan plan = standard_planner()(dropped);
        CB_CHECK(plan.route.has_value() && plan.route->name == "java-port");
        CB_CHECK(plan.route.has_value() && static_cast<bool>(plan.route->build));   // and the C++ is built after it is written
        CB_CHECK(plan.what.starts_with("Minecraft workspace (Minecraft in-20100213, 2 Java files)"));
        CB_CHECK_EQ(plan.output_name, "in_20100213");   // named after the game, not after the folder dropped
    }
    const Plan other = standard_planner("csharp")(mc);
    CB_CHECK(!other.route && other.refusal.find("C++03") != std::string::npos);

    // a folder with no Java source is still refused as a folder
    CvFixture f;
    Request r = f.request();
    r.input = f.dir.path() / "empty";
    fs::make_dirs(r.input);
    const Outcome done = convert(r, standard_planner(), nullptr, f.cancel);
    CB_CHECK(done.state == State::Unsupported);
    CB_CHECK_EQ(done.what, "folder");
});

CB_TEST("app.convert.an_xbox360_program_is_recompiled_as_a_project", [] {
    CvFixture f;
    Bytes xex = {'X', 'E', 'X', '2'};
    xex.resize(64);
    fs::write_file(f.input, xex);
    const Plan plan = standard_planner()(f.input);
    CB_CHECK(plan.route.has_value());
    CB_CHECK_EQ(plan.route->name, "xbox360-project");

    fs::write_file(f.input, Bytes{1, 2, 3, 4});   // (four bytes that are no title: not this route)
    const Plan other = standard_planner()(f.input);
    CB_CHECK(!other.route || other.route->name != "xbox360-project");
});

}  // namespace
}  // namespace cb::app::convert

CB_TEST("app.convert.a_program_says_the_language_it_was_written_in_and_what_comes_of_it", [] {
    const cb::app::convert::Plan cpp = cb::app::convert::standard_planner()(cb::testing::data_path("formats/testdata/language/msvc_cpp_md.exe"));
    CB_CHECK(cpp.route.has_value());
    CB_CHECK(cpp.language.find("Written in C++ (MSVC)") == 0);
    CB_CHECK(cpp.language.find("it comes back as cpp17.") != std::string::npos);   // (it has a class of its own: Shape: the C++ route writes it)
    // a C++ program with classes of its own (it has run-time type information to read them from) comes back as C++, on x64 and on x86
    for (const char* zoo : {"zoo_x64_Od.exe", "zoo_x86_Od.exe"}) {
        const cb::app::convert::Plan classes = cb::app::convert::standard_planner()(cb::testing::data_path(std::string("decompile/testdata/native_cpp/") + zoo));
        CB_CHECK(classes.language.find("Written in C++ (MSVC)") == 0);
        CB_CHECK(classes.language.find("it comes back as cpp17.") != std::string::npos);
    }
    const cb::app::convert::Plan c = cb::app::convert::standard_planner()(cb::testing::data_path("formats/testdata/language/msvc_c_md.exe"));
    CB_CHECK(c.language.find("Written in C (MSVC)") == 0);
    CB_CHECK(c.language.find("it comes back as c.") != std::string::npos);
});
