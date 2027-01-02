// Tests of the isolated 16-bit gate, on a real module (LZEXPAND.DLL: formats/testdata) used as its own rebuild, against the recorded answers of check()
// (testdata/isolated16.golden.json): every function equals itself, and
// beside the next function standing in for its rebuild each is told apart -- the first input and the first thing that differs -- with the callees answered
// or run for real (chained), with the inputs given, and for a name the tables do not know; plus the parts of the comparison (what a difference says), the
// tables as a document, the linker map and the threads the work is shared over.
//
// Design notes:
//   * a difference is worded plainly (`calls: original [a, b], ours [c]`; a byte result `byte 5`): the golden is compared with the quotes taken out;
//   * the scattered inputs and the guessed ones are drawn from our own generator (verify/lanes/win16), so a function that passes is `equivalent` for the same
//     reason and a function that differs is found on the same first input (the fixed ones come first);
//   * the shares of a big check are threads.
#include "verify/gate16/isolated16.hpp"

#include <nlohmann/json.hpp>

#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "knowledge/package.hpp"

using namespace cb;
using namespace cb::store;
using namespace cb::verify;
using namespace cb::verify::gate16;
namespace sfs = std::filesystem;
namespace w16 = cb::emulate::windows16;
using nlohmann::ordered_json;

namespace {

const ordered_json& iso_golden() {
    static const ordered_json g = json::load(testing::data_path("verify/gate16/testdata/isolated16.golden.json"));
    return g;
}

sfs::path iso_module() { return testing::data_path("formats/testdata/lzexpand.dll"); }

struct IsoWorld {
    fs::ScopedTempDir dir{"cb-isolated16"};
    knowledge::Store store{dir.path() / "k.sqlite", knowledge::DataFolders::under(sfs::path(CB_SOURCE_DIR).parent_path())};
    knowledge::Knowledge kb{store};
    std::map<std::string, std::uint32_t> sizes = {{"KERNEL.@15", 6}, {"KERNEL.@84", 8}, {"KERNEL.@82", 8}, {"KERNEL.@17", 2},
                                                  {"KERNEL.@18", 2}, {"KERNEL.@81", 2}, {"KERNEL.@86", 8}, {"KERNEL.@85", 6}};

    Isolated16Spec spec() {
        Isolated16Spec s;
        s.environment = [this](emulate::native_trace::Governor& governor, const sfs::path&) {
            w16::Environment env;
            env.governor = &governor;
            env.models = w16::models_of(kb);
            env.argument_bytes = [this](std::string_view api) -> std::optional<std::uint32_t> {
                const auto it = sizes.find(std::string(api));
                if (it == sizes.end()) return std::nullopt;
                return it->second;
            };
            return env;
        };
        return s;
    }

    IsolatedTables tables() const {
        IsolatedTables t;
        for (const auto& [name, row] : iso_golden().at("funcs").items()) t.funcs.insert_or_assign(name, IsolatedTables::Function{row.at(0).get<std::int64_t>(), row.at(1).get<bool>()});
        const ordered_json& places = iso_golden().at("places");
        for (std::size_t i = 0; i < places.size(); ++i) t.place["f" + std::to_string(i)] = {places.at(i).at(0).get<std::uint32_t>(), places.at(i).at(1).get<std::uint32_t>()};
        return t;
    }

    // A build folder whose linker map puts f0 ... where `where` says.
    sfs::path folder(const std::string& label, const ordered_json& where) {
        const sfs::path d = dir.path() / label;
        std::string map = "Segment Offset Symbol\n";
        for (std::size_t i = 0; i < where.size(); ++i) map += std::format("{:04x}:{:08x}  _f{}\n", where.at(i).at(0).get<std::uint32_t>(), where.at(i).at(1).get<std::uint32_t>(), i);
        fs::write_text(d / "m.map", map);
        return d;
    }
};

std::string iso_unquoted(std::string s) {
    s.erase(std::remove(s.begin(), s.end(), '\''), s.end());
    return s;
}

void iso_compare(const std::string& label, const std::vector<Isolated16Answer>& got, const ordered_json& want) {
    CB_CHECK_EQ(got.size(), want.size());
    for (std::size_t i = 0; i < got.size() && i < want.size(); ++i) {
        const ordered_json& w = want.at(i);
        testing::count_check();
        if (got[i].name != w.at(0).get<std::string>() || std::string(word(got[i].verdict)) != w.at(1).get<std::string>() ||
            got[i].why != iso_unquoted(w.at(2).get<std::string>())) {
            testing::record_failure(__FILE__, __LINE__, std::format("{} {}: the gate said {} / {} but expected {} / {}", label, got[i].name, word(got[i].verdict), got[i].why,
                                                                   w.at(1).get<std::string>(), iso_unquoted(w.at(2).get<std::string>())));
        }
    }
}

std::vector<std::string> iso_names(std::size_t from, std::size_t to) {
    std::vector<std::string> out;
    for (std::size_t i = from; i < to; ++i) out.push_back("f" + std::to_string(i));
    return out;
}

}  // namespace

CB_TEST("verify.isolated16.every_function_beside_itself_and_beside_another_is_the_recorded_verdict", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const IsolatedTables tables = w.tables();
    const std::size_t n = iso_golden().at("names").size();
    const sfs::path own = w.folder("own", iso_golden().at("places"));
    const sfs::path swapped = w.folder("swapped", iso_golden().at("swapped_places"));
    Isolated16Options options;
    options.image = iso_module();
    options.tables = tables;
    options.workers = 1;
    iso_compare("own", gate.check(iso_module(), own, iso_names(0, n), options), iso_golden().at("cases").at("own"));
    iso_compare("swapped", gate.check(iso_module(), swapped, iso_names(0, n), options), iso_golden().at("cases").at("swapped"));
    Isolated16Options chained = options;
    chained.chain = true;
    iso_compare("own chained", gate.check(iso_module(), own, iso_names(0, 4), chained), iso_golden().at("cases").at("own_chain"));
    iso_compare("swapped chained", gate.check(iso_module(), swapped, iso_names(0, 4), chained), iso_golden().at("cases").at("swapped_chain"));
    Isolated16Options given = options;
    const std::vector<lanes::Vector16> fixed = lanes::win16_vectors();
    given.inputs = std::vector<lanes::Vector16>{fixed[0], fixed[3], fixed[8]};
    iso_compare("swapped, inputs given", gate.check(iso_module(), swapped, iso_names(0, 5), given), iso_golden().at("cases").at("swapped_given"));
    std::vector<std::string> odd = {"nope", "f0"};
    iso_compare("unknown name", gate.check(iso_module(), own, odd, options), iso_golden().at("cases").at("unknown"));
});

// A text of up to 64 characters copied to sixteen bytes of the frame, unless there is none. One with no end runs over the return address: that excuses nothing (NETDI's 36:3148 and
// 5:12A8, whose C had the frame in DS).
CB_TEST("verify.isolated16.a_text_that_overruns_the_frame_excuses_nothing", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    struct Copy {
        bool through_ds = false;   // the frame's bytes written in DS
        bool ends = true;          // it stops at the text's end
        bool once = false;         // it copies one character
    };
    const auto module_of = [&](const std::string& label, const Copy& copy) {
        // enter 10h, 0 / push si / cmp word [bp+8], 0 / jz done / les si, [bp+6] / lea bx, [bp-10h] / mov cx, 40h / again: mov al, es:[si] / mov ss:[bx], al /
        // inc si / inc bx / or al, al / jz done / loop again / done: xor ax, ax / pop si / leave / retf 4
        Bytes code{0xC8, 0x10, 0, 0, 0x56, 0x83, 0x7E, 0x08, 0, 0x74, 0x17, 0xC4, 0x76, 0x06, 0x8D, 0x5E, 0xF0, 0xB9, 0x40, 0, 0x26, 0x8A, 0x04, 0x36, 0x88, 0x07,
                   0x46, 0x43, 0x0A, 0xC0, 0x74, 0x02, 0xE2, 0xF2, 0x33, 0xC0, 0x5E, 0xC9, 0xCA, 0x04, 0};
        if (copy.through_ds) code[23] = 0x3E;
        if (!copy.ends) code[28] = 0x0C, code[29] = 0x01;     // or al, 1
        if (copy.once) code[32] = 0x90, code[33] = 0x90;
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _text\n");
        return file;
    };
    const auto judge = [&](const sfs::path& original, const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("text", IsolatedTables::Function{4, true});
        options.tables->place["text"] = {4, 0x13A};
        return gate.check(original, ours.parent_path(), {"text"}, options).at(0);
    };
    const sfs::path ending = module_of("ending", {}), endless = module_of("endless", {.ends = false});
    CB_CHECK(judge(ending, ending).verdict == store::Verdict::Equivalent);
    CB_CHECK(judge(ending, module_of("ending_ds", {.through_ds = true})).verdict == store::Verdict::Divergent);
    CB_CHECK(judge(endless, module_of("endless_ds", {.through_ds = true, .ends = false})).verdict != store::Verdict::Equivalent);
    // (it returns where there is no text, and goes another way on every text: nothing was seen of that way)
    const Isolated16Answer once = judge(endless, module_of("once", {.ends = false, .once = true}));
    CB_CHECK_EQ(std::string(word(once.verdict)) + " " + once.why.substr(0, 31), "inconclusive not judged: overruns its frame:");
});

// What is behind a test of a word another function leaves in a local, and behind a far pointer in DX:AX, is run: a build wrong there does not pass, though
// it is right in all that the plain inputs reach. (NETDI's 35:111C ran 40 of its 823 instructions, its 14:00CE 9 of 149, and both passed.)
CB_TEST("verify.isolated16.what_a_call_leaves_in_a_local_and_what_comes_in_registers_is_tried", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    // enter 14h, 0 / lea ax, [bp-14h] / push ss / push ax / call flags / test byte [bp-10h], 20h / jz no / cmp word [bp-0Eh], 1234h / jnz no / mov ax, 5 / jmp out /
    // no: xor ax, ax / out: leave / ret; then flags: ret 4; then mov es, dx / mov bx, ax / cmp word es:[bx+4], 77h / mov ax, 1 / jz out / dec ax / out: ret
    const auto module_of = [&](const std::string& label, std::uint8_t five, std::uint8_t one) {
        const Bytes code{0xC8, 0x14, 0, 0, 0x8D, 0x46, 0xEC, 0x16, 0x50, 0xE8, 0x18, 0, 0xF6, 0x46, 0xF0, 0x20, 0x74, 0x0C, 0x81, 0x7E, 0xF2, 0x34, 0x12, 0x75, 0x05,
                         0xB8, five, 0, 0xEB, 0x02, 0x33, 0xC0, 0xC9, 0xC3, 0x90, 0x90, 0xC2, 0x04, 0, 0x90,
                         0x8E, 0xC2, 0x8B, 0xD8, 0x26, 0x83, 0x7F, 0x04, 0x77, 0xB8, one, 0, 0x74, 0x03, 0xB8, 0, 0, 0xC3};
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _asks\n0004:0000015e  _flags\n0004:00000162  _pointed\n");
        return file;
    };
    const auto judge = [&](const sfs::path& original, const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("asks", IsolatedTables::Function{0, false});
        options.tables->funcs.insert_or_assign("flags", IsolatedTables::Function{4, false});
        options.tables->funcs.insert_or_assign("pointed", IsolatedTables::Function{0, false});
        options.tables->place["asks"] = {4, 0x13A};
        options.tables->place["flags"] = {4, 0x15E};
        options.tables->place["pointed"] = {4, 0x162};
        return gate.check(original, ours.parent_path(), {"asks", "pointed"}, options);
    };
    const sfs::path original = module_of("original", 5, 1);
    for (const Isolated16Answer& same : judge(original, original)) {
        CB_CHECK(same.verdict == store::Verdict::Equivalent);
        CB_CHECK(same.ran.find("ran 14 of 14 ") != std::string::npos || same.ran.find("ran 7 of 7 ") != std::string::npos);
    }
    for (const Isolated16Answer& other : judge(original, module_of("other", 6, 2))) CB_CHECK(other.verdict == store::Verdict::Divergent);
});

// A local of one byte that a callee is handed is given one byte in the build too, whatever its C has beside it (NETDI's 42:05C0); and two words read one on each
// side of a segment's end are no reason to tell a build apart that reads both at once (its 53:1ABC).
CB_TEST("verify.isolated16.a_byte_handed_out_is_a_byte_and_a_record_over_a_segments_end_is_no_input", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, const Bytes& letter, const Bytes& sum) {
        Bytes bytes = module;
        const auto put = [&](std::size_t where, const Bytes& code) { std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + where)); };
        put(0, letter);
        put(0x30, {0xC2, 0x04, 0});   // letter's callee: ret 4
        put(0x34, sum);
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _letter\n0004:0000016a  _gives\n0004:0000016e  _sum\n");
        return file;
    };
    // enter 2, 0 / lea ax, [bp-1] / push ss / push ax / call gives / mov al, [bp-1] / sub ah, ah / leave / ret
    // enter 0, 0 / push si / mov si, [bp+4] / mov ax, [si+2] / add ax, [si+4] / pop si / leave / ret 2
    const sfs::path original = module_of("original", {0xC8, 2, 0, 0, 0x8D, 0x46, 0xFF, 0x16, 0x50, 0xE8, 0x24, 0, 0x8A, 0x46, 0xFF, 0x2A, 0xE4, 0xC9, 0xC3},
                                         {0xC8, 0, 0, 0, 0x56, 0x8B, 0x76, 0x04, 0x8B, 0x44, 0x02, 0x03, 0x44, 0x04, 0x5E, 0xC9, 0xC2, 2, 0});
    // enter 4, 0 / mov byte [bp-2], 55h / lea ax, [bp-3] ... mov al, [bp-3] / sub ah, ah / cmp byte [bp-2], 55h / jz out / mov al, 99h / out: leave / ret
    // ... mov eax, [si+2] / mov edx, eax / shr edx, 16 / add ax, dx ...
    const sfs::path ours = module_of("ours", {0xC8, 4, 0, 0, 0xC6, 0x46, 0xFE, 0x55, 0x8D, 0x46, 0xFD, 0x16, 0x50, 0xE8, 0x20, 0, 0x8A, 0x46, 0xFD, 0x2A, 0xE4,
                                              0x80, 0x7E, 0xFE, 0x55, 0x74, 0x02, 0xB0, 0x99, 0xC9, 0xC3},
                                     {0xC8, 0, 0, 0, 0x56, 0x8B, 0x76, 0x04, 0x66, 0x8B, 0x44, 0x02, 0x66, 0x8B, 0xD0, 0x66, 0xC1, 0xEA, 0x10, 0x03, 0xC2, 0x5E, 0xC9, 0xC2, 2, 0});
    Isolated16Options options;
    options.workers = 1;
    options.image = ours;
    options.tables.emplace();
    options.tables->funcs.insert_or_assign("letter", IsolatedTables::Function{0, false});
    options.tables->funcs.insert_or_assign("gives", IsolatedTables::Function{4, false});
    options.tables->funcs.insert_or_assign("sum", IsolatedTables::Function{2, false});
    options.tables->place["letter"] = {4, 0x13A};
    options.tables->place["gives"] = {4, 0x16A};
    options.tables->place["sum"] = {4, 0x16E};
    for (const Isolated16Answer& got : gate.check(original, ours.parent_path(), {"letter", "sum"}, options))
        CB_CHECK_EQ(got.name + " " + std::string(word(got.verdict)), got.name + " " + std::string(word(store::Verdict::Equivalent)));
});

// A Windows function nobody knows the size of removes what the original pushes for it: a register the build saves is still its own after the call, and the
// arguments are told, so that a wrong one shows. (PIFMGR's 2:487A calls SHELL.166)
CB_TEST("verify.isolated16.what_an_unknown_windows_function_removes_is_what_the_original_pushes", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x1B0;
    // (what stands from 1B0h to the module's call of KERNEL.19 at 1B9h, and what follows it)
    const auto module_of = [&](const std::string& label, const Bytes& before, const Bytes& after) {
        Bytes bytes = module;
        const auto put = [&](std::size_t where, const Bytes& code) { std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + where)); };
        put(0, before);
        put(9, {0x9A});
        put(14, after);
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:000001b0  _frees\n");
        return file;
    };
    // enter 2, 0 / push 5 / call KERNEL.19 / leave / retf; the build's saves SI: enter 2, 0 / push si / push 5 / call KERNEL.19 / pop si / leave / retf
    const sfs::path original = module_of("original", {0xC8, 2, 0, 0, 0x6A, 5, 0x90, 0x90, 0x90}, {0xC9, 0xCB});
    const auto ours = [&](const std::string& label, std::uint8_t argument) { return module_of(label, {0xC8, 2, 0, 0, 0x56, 0x6A, argument, 0x90, 0x90}, {0x5E, 0xC9, 0xCB}); };
    Isolated16Options options;
    options.workers = 1;
    options.tables.emplace();
    options.tables->funcs.insert_or_assign("frees", IsolatedTables::Function{0, true});
    options.tables->place["frees"] = {4, 0x1B0};
    const auto judge = [&](const sfs::path& image) {
        options.image = image;
        return gate.check(original, image.parent_path(), {"frees"}, options).at(0).verdict;
    };
    CB_CHECK(judge(ours("ours", 5)) == store::Verdict::Equivalent);
    CB_CHECK(judge(ours("other", 6)) == store::Verdict::Divergent);

    emulate::native_trace::Governor governor;
    w16::Runner runner(w.spec().environment(governor, {}));
    const auto pushes = [&](const sfs::path& image) {
        const auto pushed = pushed_for_imports(runner, image, *options.tables, [](std::string_view) { return std::optional<std::uint32_t>(); });
        const auto it = pushed.find("KERNEL.@19");
        return it == pushed.end() ? std::string("none") : std::format("{} of {}{}", it->second.bytes, it->second.calls, it->second.cleared ? " cleared" : "");
    };
    CB_CHECK_EQ(pushes(original), std::string("2 of 1"));
    // Registers saved around the call are no arguments of it: push bx / push cx / push dx / call / pop dx / pop cx / pop bx / retf, and with push 5 before the call
    CB_CHECK_EQ(pushes(module_of("saves", {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x53, 0x51, 0x52}, {0x5A, 0x59, 0x5B, 0xCB})), std::string("0 of 1"));
    CB_CHECK_EQ(pushes(module_of("saves_one", {0x90, 0x90, 0x90, 0x90, 0x53, 0x51, 0x90, 0x6A, 5}, {0x59, 0x5B, 0xCB})), std::string("2 of 1"));
    // The first arguments of a call that gets its result are not its own either: push 7 / push 5 / call / push ax / call takes_two / retf ... takes_two: ret 4
    options.tables->funcs.insert_or_assign("takes_two", IsolatedTables::Function{4, false});
    options.tables->place["takes_two"] = {4, 0x1C8};
    CB_CHECK_EQ(pushes(module_of("gives", {0x90, 0x90, 0x90, 0x90, 0x90, 0x6A, 7, 0x6A, 5}, {0x50, 0xE8, 0x06, 0, 0xCB, 0x90, 0x90, 0x90, 0x90, 0x90, 0xC2, 4, 0})), std::string("2 of 1"));
    // (put back only after a jump: it does not tell; taken off by the caller: it removes none)
    CB_CHECK_EQ(pushes(module_of("later", {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x53, 0x6A, 5}, {0x74, 0x00, 0x5B, 0xCB})), std::string("none"));
    CB_CHECK_EQ(pushes(module_of("clears", {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x6A, 5}, {0x83, 0xC4, 0x02, 0xCB})), std::string("0 of 0 cleared"));
    // What stands behind a switch's table is read as well: jmp cs:[bx+1A5h] / 1A5h: five times 1AFh / 1AFh: push 5 / ... / call. Read in a line, the table's last word took the push with it.
    const sfs::path table = module_of("table", {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90}, {0xCB});
    Bytes bytes = fs::read_file(table);
    const Bytes jumps{0x2E, 0xFF, 0xA7, 0xA5, 0x01, 0xAF, 0x01, 0xAF, 0x01, 0xAF, 0x01, 0xAF, 0x01, 0xAF, 0x01, 0x6A, 5};
    std::ranges::copy(jumps, bytes.begin() + static_cast<std::ptrdiff_t>(at - 0x10));
    fs::write_file(table, bytes);
    options.tables->place["frees"] = {4, 0x1A0};
    CB_CHECK_EQ(pushes(table), std::string("2 of 1"));
});

// A register the C did not set for an interrupt, and reads after it, holds what the original's holds: not what the build's code had in it before.
CB_TEST("verify.isolated16.a_register_not_set_for_an_interrupt_is_as_the_function_was_entered", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, const Bytes& code) {
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        // push bp / mov bp, sp / mov bp, [bp+4] / mov ax, [bp] / int 2Fh / mov [bp], ax / mov [bp+2], bx / pop bp / ret 4
        const Bytes routine{0x55, 0x8B, 0xEC, 0x8B, 0x6E, 0x04, 0x8B, 0x46, 0x00, 0xCD, 0x2F, 0x89, 0x46, 0x00, 0x89, 0x5E, 0x02, 0x5D, 0xC2, 4, 0};
        std::copy(routine.begin(), routine.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 0x30));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _asks\n0004:0000016a  _codebreaker_int2f\n");
        return file;
    };
    // mov ax, 1600h / int 2Fh / mov ax, bx / inc ax / retf
    const sfs::path original = module_of("original", {0xB8, 0x00, 0x16, 0xCD, 0x2F, 0x8B, 0xC3, 0x40, 0xCB});
    // enter 14h, 0 / mov word [bp-14h], 1600h / mov word [bp-2], 1 / mov bx, 77h / lea ax, [bp-14h] / push ss / push ax / call routine / mov ax, [bp-12h] / inc ax / leave / retf;
    // the wrong one reads AX
    const auto ours = [&](const std::string& label, std::uint8_t read) {
        return module_of(label, {0xC8, 0x14, 0, 0, 0xC7, 0x46, 0xEC, 0x00, 0x16, 0xC7, 0x46, 0xFE, 1, 0, 0xBB, 0x77, 0, 0x8D, 0x46, 0xEC, 0x16, 0x50, 0xE8, 0x17, 0,
                                 0x8B, 0x46, read, 0x40, 0xC9, 0xCB});
    };
    Isolated16Options options;
    options.workers = 1;
    options.tables.emplace();
    options.tables->funcs.insert_or_assign("asks", IsolatedTables::Function{0, true});
    options.tables->place["asks"] = {4, 0x13A};
    const auto judge = [&](const sfs::path& image) {
        options.image = image;
        return gate.check(original, image.parent_path(), {"asks"}, options).at(0).verdict;
    };
    CB_CHECK(judge(ours("ours", 0xEE)) == store::Verdict::Equivalent);
    CB_CHECK(judge(ours("other", 0xEC)) == store::Verdict::Divergent);
});

// An input that names what one call left in a local, on which the original makes another call too: what that one leaves is made up and told to the build, whose
// locals are elsewhere and hold other bytes (NETDI's 36:29D2).
CB_TEST("verify.isolated16.a_local_an_input_does_not_name_is_filled_on_both_sides", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    // enter N, 0 / lea ax, [bp-4] / push ss / push ax / call gives / lea ax, [bp-M] / push ss / push ax / call gives / mov ax, [bp-M] / add ax, [bp-4] / leave / ret
    const auto module_of = [&](const std::string& label, std::uint8_t size, std::uint8_t second) {
        const Bytes code{0xC8, size, 0, 0, 0x8D, 0x46, 0xFC, 0x16, 0x50, 0xE8, 0x24, 0, 0x8D, 0x46, second, 0x16, 0x50, 0xE8, 0x1C, 0, 0x8B, 0x46, second, 0x03, 0x46, 0xFC, 0xC9, 0xC3};
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const Bytes gives{0xC2, 4, 0};
        std::copy(gives.begin(), gives.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 0x30));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _adds\n0004:0000016a  _gives\n");
        return file;
    };
    const sfs::path original = module_of("original", 8, 0xF8), ours = module_of("ours", 0x20, 0xE0);
    Isolated16Options options;
    options.workers = 1;
    options.image = ours;
    options.tables.emplace();
    options.tables->funcs.insert_or_assign("adds", IsolatedTables::Function{0, false});
    options.tables->funcs.insert_or_assign("gives", IsolatedTables::Function{4, false});
    options.tables->place["adds"] = {4, 0x13A};
    options.tables->place["gives"] = {4, 0x16A};
    lanes::Vector16 v;
    v.args = {0, 0, 0, 0};
    v.answers["gives#0>0+0"] = 0x1234;
    options.inputs = std::vector<lanes::Vector16>{v};
    CB_CHECK(gate.check(original, ours.parent_path(), {"adds"}, options).at(0).verdict == store::Verdict::Equivalent);
});

// The same where the local not named is a byte: the original's run leaves one there by two rules, one after the other, and the build is told the one that was read
// (SUWIN's 4:7688, whose own instructions were refused).
CB_TEST("verify.isolated16.a_byte_an_input_does_not_name_is_the_same_on_both_sides", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    // enter N, 0 / lea ax, [bp-4] / push ss / push ax / call gives / lea ax, [bp-M] / push ss / push ax / call gives / mov al, [bp-R] / xor ah, ah / leave / ret
    // (two bytes of room, not more: with four the local is taken for a text)
    const auto module_of = [&](const std::string& label, std::uint8_t size, std::uint8_t second, std::uint8_t read) {
        const Bytes code{0xC8, size, 0, 0, 0x8D, 0x46, 0xFC, 0x16, 0x50, 0xE8, 0x24, 0, 0x8D, 0x46, second, 0x16, 0x50, 0xE8, 0x1C, 0, 0x8A, 0x46, read, 0x32, 0xE4, 0xC9, 0xC3};
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const Bytes gives{0xC2, 4, 0};
        std::copy(gives.begin(), gives.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 0x30));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _byte\n0004:0000016a  _gives\n");
        return file;
    };
    const sfs::path original = module_of("original", 8, 0xFA, 0xFA);
    const auto judge = [&](const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("byte", IsolatedTables::Function{0, false});
        options.tables->funcs.insert_or_assign("gives", IsolatedTables::Function{4, false});
        options.tables->place["byte"] = {4, 0x13A};
        options.tables->place["gives"] = {4, 0x16A};
        lanes::Vector16 v;
        v.args = {0, 0, 0, 0};
        v.answers["gives#0>0+0"] = 0x1234;
        options.inputs = std::vector<lanes::Vector16>{v};
        return gate.check(original, ours.parent_path(), {"byte"}, options).at(0).verdict;
    };
    CB_CHECK(judge(original) == store::Verdict::Equivalent);
    CB_CHECK(judge(module_of("ours", 0x20, 0xE0, 0xE0)) == store::Verdict::Equivalent);
    CB_CHECK(judge(module_of("other", 0x20, 0xE0, 0xFC)) == store::Verdict::Divergent);   // (it reads the other call's)
});

// Two numbers that meet by chance and would be the address of one of the module's functions: they are that function only where the judged one, or the data, can
// have its address (DEFRAG's 4:99C8, which passes a 0 and, beside it, a word of a record: the function at 3:0000 is another one in each build).
CB_TEST("verify.isolated16.a_number_is_a_function_only_where_its_address_is_handed_out", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, bool address, std::string_view places) {
        // push bp / mov bp, sp / push word [bp+6] / push word [bp+4] / call given / pop bp / ret 4, and for `address` behind it push cs / push 160h; then given: ret 4
        Bytes code{0x55, 0x8B, 0xEC, 0xFF, 0x76, 6, 0xFF, 0x76, 4, 0xE8, 0x13, 0, 0x5D, 0xC2, 4, 0, 0x90, 0x90, 0x90, 0x90};
        if (address) code[16] = 0x0E, code[17] = 0x68, code[18] = 0x60, code[19] = 0x01;
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const Bytes given{0xC2, 4, 0, 0x90, 0x90, 0x90, 0x90, 0xC3, 0xC3, 0xC3};   // (at 159h; "one" at 160h, and at 161h in the build)
        std::copy(given.begin(), given.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 0x1F));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _passes\n0004:00000159  _given\n" + std::string(places));
        return file;
    };
    const auto judge = [&](const sfs::path& original, const sfs::path& image) {
        Isolated16Options options;
        options.workers = 1;
        options.image = image;
        options.tables.emplace();
        for (const auto& [name, removes, off] : {std::tuple{"passes", 4, 0x13Au}, std::tuple{"given", 4, 0x159u}, std::tuple{"one", 0, 0x160u}}) {
            options.tables->funcs.insert_or_assign(name, IsolatedTables::Function{removes, false});
            options.tables->place[name] = {4, off};
        }
        const std::int64_t selector = (w16::kModuleSlot + 3) << 3;
        lanes::Vector16 place, turned;
        place.args = {0x160, selector};
        turned.args = {selector, 0x160};
        options.inputs = std::vector<lanes::Vector16>{place, turned};
        return gate.check(original, image.parent_path(), {"passes"}, options).at(0).verdict;
    };
    constexpr std::string_view kThere = "0004:00000160  _one\n", kMoved = "0004:00000161  _one\n";
    CB_CHECK(judge(module_of("number", false, kThere), module_of("number_moved", false, kMoved)) == store::Verdict::Equivalent);
    CB_CHECK(judge(module_of("address", true, kThere), module_of("address_moved", true, kMoved)) == store::Verdict::Divergent);
});

// An input that holds the address of one of the module's functions, as the original's data does, holds in the build the place it has there (DEFRAG's 1:1FC0
// calls 3:4542 through its data: the original's place for it is the middle of another function in the build). And one that takes such an address for a number is
// judged over the original's data, though it never ends (SETUPX's IPCLOSE hands on what lies behind its list, word by word).
CB_TEST("verify.isolated16.a_functions_address_in_an_input_is_the_builds", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const formats::ne::Module ne = formats::ne::Module::open(module);
    const std::vector<formats::ne::Segment> segments = ne.segments();
    const unsigned data_segment = ne.header().autodata_segment;
    CB_CHECK(data_segment >= 1 && data_segment <= segments.size());
    const formats::ne::Segment& data = segments[data_segment - 1];
    CB_CHECK(data.length >= 0x20);
    const std::uint32_t kept = (data.length - 0x10) & ~1u;   // (what the data segment gives up holds its one fix-up)
    const std::size_t header = module[0x3C] | module[0x3D] << 8, entry = header + (module[header + 0x22] | module[header + 0x23] << 8) + 8 * (data_segment - 1);
    const auto module_of = [&](const std::string& label, std::uint8_t gives, const Bytes& function) {
        Bytes bytes = module;
        const auto put = [&](std::size_t to, const Bytes& what) { std::copy(what.begin(), what.end(), bytes.begin() + static_cast<std::ptrdiff_t>(to)); };
        bytes[entry + 2] = static_cast<std::uint8_t>(kept);
        bytes[entry + 3] = static_cast<std::uint8_t>(kept >> 8);
        bytes[entry + 5] |= 1;   // (it has fix-ups)
        put(data.file_offset + 8, {0xFF, 0xFF, 0, 0});
        put(data.file_offset + kept, {1, 0, 3, 0, 8, 0, 4, 0, gives, 0x01});   // a far pointer at 8: segment 4, offset 1xxh
        const std::size_t code = segments[3].file_offset + 0x100;
        put(code + 0x3A, function);
        put(code + 0x70, {0xC2, 2, 0});
        put(code + 0x50, {0xB8, 7, 0, 0xC3, 0x90, 0x90, 0x90, 0x90, 0xB8, 7, 0, 0xC3});   // (what is there when it is no function: a near return)
        put(code + gives, {0xCB});
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", std::format("0004:0000013a  _calls\n0004:000001{:02x}  _gives\n0004:00000170  _given\n", gives));
        return file;
    };
    Isolated16Options options;
    options.workers = 1;
    options.tables.emplace();
    options.tables->funcs.insert_or_assign("calls", IsolatedTables::Function{0, false});
    options.tables->funcs.insert_or_assign("gives", IsolatedTables::Function{0, true});
    options.tables->funcs.insert_or_assign("given", IsolatedTables::Function{2, false});
    options.tables->place["calls"] = {4, 0x13A};
    options.tables->place["gives"] = {4, 0x150};
    options.tables->place["given"] = {4, 0x170};
    lanes::Vector16 v;
    v.args = {0, 0, 0, 0};
    const std::uint32_t selector = (w16::kModuleSlot + 3) << 3;
    v.mem.push_back({w16::DataOffset{8}, Bytes{0x50, 0x01, static_cast<std::uint8_t>(selector), static_cast<std::uint8_t>(selector >> 8)}});
    const auto judge = [&](const std::string& label, const Bytes& function, const Bytes& in_the_build) {
        const sfs::path original = module_of(label, 0x50, function), ours = module_of(label + "_built", 0x58, in_the_build);
        options.image = ours;
        return gate.check(original, ours.parent_path(), {"calls"}, options).at(0).verdict;
    };
    options.inputs = std::vector<lanes::Vector16>{v};
    const Bytes calls{0xFF, 0x1E, 8, 0, 0xC3};                                   // call far [8] / ret
    const Bytes hands_on{0xFF, 0x36, 8, 0, 0xE8, 0x2F, 0, 0xEB, 0xF7};           // push word [8] / call given / and again
    const Bytes hands_on_other{0xFF, 0x36, 10, 0, 0xE8, 0x2F, 0, 0xEB, 0xF7};    // push word [10]
    CB_CHECK(judge("calls", calls, calls) == store::Verdict::Equivalent);
    v.mem.clear();
    options.inputs = std::vector<lanes::Vector16>{v};
    CB_CHECK(judge("hands_on", hands_on, hands_on) == store::Verdict::Equivalent);
    CB_CHECK(judge("hands_on_other", hands_on, hands_on_other) == store::Verdict::Divergent);
});

// A function that takes a count in AX, and one that never looks at it: each run entered it with the same word there, and the two "agreed" (GDI's 34:134A, whose C
// refused every point: no page was printed).
CB_TEST("verify.isolated16.an_argument_in_a_register_is_more_than_one_value", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, const Bytes& test) {
        // the test / jb few / mov ax, 1 / retf 4 / few: mov ax, 0 / retf 4
        Bytes code = test;
        const Bytes rest{0x72, 0x06, 0xB8, 0x01, 0, 0xCA, 0x04, 0, 0xB8, 0, 0, 0xCA, 0x04, 0};
        code.insert(code.end(), rest.begin(), rest.end());
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _few\n");
        return file;
    };
    const sfs::path original = module_of("counts", {0x3D, 0, 0x01});   // cmp ax, 100h
    const auto judge = [&](const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("few", IsolatedTables::Function{4, true});
        options.tables->place["few"] = {4, 0x13A};
        return gate.check(original, ours.parent_path(), {"few"}, options).at(0);
    };
    CB_CHECK(judge(original).verdict == store::Verdict::Equivalent);
    const Isolated16Answer never = judge(module_of("never_few", {0xF8, 0x90, 0x90}));   // clc
    CB_CHECK(never.verdict == store::Verdict::Divergent);
    CB_CHECK(never.why.find("AX=") != std::string::npos);
});

CB_TEST("verify.isolated16.the_work_is_shared_over_threads_and_the_answers_come_in_the_order_asked", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const std::size_t n = iso_golden().at("names").size();
    const sfs::path swapped = w.folder("swapped", iso_golden().at("swapped_places"));
    Isolated16Options options;
    options.image = iso_module();
    options.tables = w.tables();
    options.workers = 2;   // more names than twice the workers: shared out
    std::vector<std::string> names = iso_names(0, n);
    std::reverse(names.begin(), names.end());
    const std::vector<Isolated16Answer> got = gate.check(iso_module(), swapped, names, options);
    CB_CHECK_EQ(got.size(), n);
    options.workers = 1;
    const std::vector<Isolated16Answer> serial = gate.check(iso_module(), swapped, names, options);
    for (std::size_t i = 0; i < n; ++i) {
        CB_CHECK_EQ(got[i].name, names[i]);
        CB_CHECK(got[i].verdict == serial[i].verdict);
        CB_CHECK_EQ(got[i].why, serial[i].why);
    }
});

CB_TEST("verify.isolated16.the_image_defaults_to_the_file_named_as_the_original_and_the_tables_to_the_spec", [] {
    IsoWorld w;
    Isolated16Spec spec = w.spec();
    bool asked = false;
    spec.tables = [&](const sfs::path&) {
        asked = true;
        return w.tables();
    };
    const Isolated16 gate(spec);
    const sfs::path own = w.folder("own", iso_golden().at("places"));
    sfs::copy_file(iso_module(), own / "LZEXPAND.DLL");   // (the file is found by name, in any case)
    const auto got = gate.check(iso_module(), own, {"f0"});
    CB_CHECK(asked);
    CB_CHECK_EQ(got.size(), std::size_t(1));
    CB_CHECK(got[0].verdict == Verdict::Equivalent);
    // no such file in the folder, no tables to ask: said
    const sfs::path empty = w.folder("empty", ordered_json::array());
    CB_CHECK_THROWS_AS(NotFoundError, (void)gate.check(iso_module(), empty, {"f0"}));
    CB_CHECK_THROWS_AS(UsageError, (void)Isolated16(w.spec()).check(iso_module(), own, {"f0"}));
});

// Over the patterned data a text has no end and is copied on over a pointer to one of the module's functions: another number in the build, whose low byte is 0
// there. That is no difference; copying from one place further is. (SYSDETMG's 5:60DA, which hands on an address of its own as well)
CB_TEST("verify.isolated16.a_text_read_on_over_a_pointer_ends_at_the_same_place_on_both_sides", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    Bytes module = fs::read_file(iso_module());
    const std::vector<formats::ne::Segment> segments = formats::ne::Module::open(module).segments();
    const std::size_t code_at = segments[3].file_offset;
    // the data segment, the last, put at the file's end: 200h bytes, a far pointer at 100h to the function at 4:0181 (a fix-up of its selector)
    constexpr std::size_t kData = 0x200, kPointer = 0x100;
    const std::size_t header = module[0x3C] | static_cast<std::size_t>(module[0x3D]) << 8, align = module[header + 0x32];
    const std::size_t row = header + (module[header + 0x22] | static_cast<std::size_t>(module[header + 0x23]) << 8) + (segments.size() - 1) * 8;
    module.resize(((module.size() >> align) + 1) << align, 0);
    const std::size_t data_at = module.size();
    const auto word = [&](std::size_t at, std::size_t value) {
        module[at] = static_cast<std::uint8_t>(value);
        module[at + 1] = static_cast<std::uint8_t>(value >> 8);
    };
    module.resize(data_at + kData + 10, 0);
    word(row, data_at >> align);
    word(row + 2, kData);
    word(row + 4, segments.back().flags | 0x100);
    word(row + 6, kData);
    word(data_at + kPointer, 0x181);
    word(data_at + kPointer + 2, 0xFFFF);
    const Bytes fix_up{1, 0, 2, 0, 0x02, 0x01, 4, 0, 0, 0};
    std::copy(fix_up.begin(), fix_up.end(), module.begin() + static_cast<std::ptrdiff_t>(data_at + kData));
    const auto module_of = [&](const std::string& label, std::uint8_t place, std::uint8_t from, std::string_view other) {
        // push bp / mov bp, sp / push si / push di / mov word [4], place / mov [6], cs / les di, [bp+6] / mov si, from / again: mov al, [si] / mov es:[di], al /
        // inc si / inc di / or al, al / jnz again / xor ax, ax / pop di / pop si / pop bp / retf 4
        const Bytes code{0x55, 0x8B, 0xEC, 0x56, 0x57, 0xC7, 0x06, 4, 0, place, 1, 0x8C, 0x0E, 6, 0, 0xC4, 0x7E, 6, 0xBE, from, 0,
                         0x8A, 0x04, 0x26, 0x88, 0x05, 0x46, 0x47, 0x0A, 0xC0, 0x75, 0xF5, 0x33, 0xC0, 0x5F, 0x5E, 0x5D, 0xCA, 4, 0};
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(code_at + 0x100 + place));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", std::format("0004:000001{:02x}  _adds\n0004:0000{}  _other\n", place, other));
        return file;
    };
    const sfs::path original = module_of("original", 0x3A, 0x10, "0181");
    Isolated16Options options;
    options.workers = 1;
    options.tables.emplace();
    options.tables->funcs.insert_or_assign("adds", IsolatedTables::Function{4, true});
    options.tables->funcs.insert_or_assign("other", IsolatedTables::Function{0, true});
    options.tables->place["adds"] = {4, 0x13A};
    options.tables->place["other"] = {4, 0x181};
    const auto judge = [&](const sfs::path& image) {
        options.image = image;
        return gate.check(original, image.parent_path(), {"adds"}, options).at(0).verdict;
    };
    CB_CHECK(judge(module_of("moved", 0x42, 0x10, "0183")) == store::Verdict::Equivalent);     // (no zero in the pointer)
    CB_CHECK(judge(module_of("ends", 0x42, 0x10, "0100")) == store::Verdict::Equivalent);
    CB_CHECK(judge(module_of("further", 0x42, 0x11, "0100")) == store::Verdict::Divergent);
});

// (a copy of such memory would store "a pointer to an import", another one in the original and in the build: SUWIN's 2:3592)
CB_TEST("verify.isolated16.what_lies_behind_a_pointer_is_never_an_imports_address", [] {
    std::size_t scratch = 0;
    for (std::uint32_t seed = 1; seed <= 256; ++seed) {
        const Bytes bytes = behind_pointers(seed);
        CB_CHECK_EQ(bytes.size(), std::size_t(0x10000));
        std::size_t imports = 0;
        for (std::size_t i = 0; i < bytes.size(); i += 2) {
            const unsigned word = bytes[i] | static_cast<unsigned>(bytes[i + 1]) << 8;
            imports += word == w16::kImportSelector;
            scratch += word == w16::kSafeSelector || word == w16::kOtherSelector;
        }
        CB_CHECK_EQ(imports, std::size_t(0));
    }
    CB_CHECK(scratch > 256 * 0x8000 / 2);   // (more than half of the words lead back into it)
});

// A number equal to the place an import has is that number, where the module only calls the import: SUWIN's 4:0000 passes one on that a call answered, "USER.125" by the
// original's list of imports and "GDI.29" by the build's. Of an import whose address the module stores or passes it is the import.
CB_TEST("verify.isolated16.a_number_is_an_import_only_where_the_modules_fix_ups_give_its_address", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const formats::ne::Module ne = formats::ne::Module::open(module);
    const std::vector<formats::ne::Segment> segments = ne.segments();
    const std::vector<formats::ne::Relocation> fix_ups = ne.relocations(segments[0]);
    CB_CHECK(fix_ups.size() >= 2 && fix_ups[0].source == 3 && fix_ups[1].source == 3);   // (two imports called, the first two of all: at 10h and 20h)
    const auto module_of = [&](const std::string& label, bool other_way_round, bool address) {
        Bytes bytes = module;
        // push bp / mov bp, sp / push word [bp+6] / push word [bp+4] / call given / pop bp / ret 4; then given: ret 4
        const Bytes code{0x55, 0x8B, 0xEC, 0xFF, 0x76, 6, 0xFF, 0x76, 4, 0xE8, 6, 0, 0x5D, 0xC2, 4, 0, 0x90, 0x90, 0xC2, 4, 0};
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(segments[3].file_offset + 0x13A));
        if (address)   // (the call's opcode made a `nop`: the address alone is there)
            for (const std::size_t k : {0u, 1u}) bytes[segments[0].file_offset + fix_ups[k].offset - 1] = 0x90;
        const auto first = bytes.begin() + static_cast<std::ptrdiff_t>(segments[0].file_offset + segments[0].length + 2);
        if (other_way_round) std::swap_ranges(first, first + 8, first + 8);
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _passes\n0004:0000014c  _given\n");
        return file;
    };
    const auto judge = [&](const sfs::path& original, const sfs::path& image) {
        Isolated16Options options;
        options.workers = 1;
        options.image = image;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("passes", IsolatedTables::Function{4, false});
        options.tables->funcs.insert_or_assign("given", IsolatedTables::Function{4, false});
        options.tables->place["passes"] = {4, 0x13A};
        options.tables->place["given"] = {4, 0x14C};
        lanes::Vector16 place, turned;
        place.args = {0x10, w16::kImportSelector};
        turned.args = {w16::kImportSelector, 0x10};
        options.inputs = std::vector<lanes::Vector16>{place, turned};
        return gate.check(original, image.parent_path(), {"passes"}, options).at(0).verdict;
    };
    const sfs::path calls = module_of("calls", false, false), hands_out = module_of("hands_out", false, true);
    CB_CHECK(judge(calls, module_of("calls_moved", true, false)) == store::Verdict::Equivalent);
    CB_CHECK(judge(hands_out, hands_out) == store::Verdict::Equivalent);
    CB_CHECK(judge(hands_out, module_of("hands_out_moved", true, true)) == store::Verdict::Divergent);
});

CB_TEST("verify.isolated16.the_linker_map_gives_each_name_its_first_place", [] {
    fs::ScopedTempDir dir("cb-isolated16-map");
    fs::write_text(dir.path() / "m.map",
                   "Address        Symbol\n"
                   "0001:0000049e  _Alpha@8\n"
                   "0002:00000010+ Beta\n"
                   "0003:0010*     _gamma_one\n"
                   "0001:00000000  _Alpha\n"
                   "junk line\n"
                   "0004:zz        _bad\n"
                   "0005:00000020  _delta   \n");
    const auto places = built_places(dir.path());
    CB_CHECK_EQ(places.size(), std::size_t(4));
    CB_CHECK_EQ(places.at("Alpha").seg, 1u);
    CB_CHECK_EQ(places.at("Alpha").off, 0x49eu);   // the first place a name is given
    CB_CHECK_EQ(places.at("Beta").seg, 2u);
    CB_CHECK_EQ(places.at("gamma_one").off, 0x10u);
    CB_CHECK_EQ(places.at("delta").seg, 5u);
    CB_CHECK_THROWS_AS(NotFoundError, (void)built_places(dir.path() / "none"));
});

CB_TEST("verify.isolated16.data_beside_the_code_has_one_name_in_the_original_and_in_the_build", [] {
    fs::ScopedTempDir dir("cb-isolated16-code-data");
    fs::write_text(dir.path() / "m.h",
                   "_Packed struct codebreaker_code_2 {\n  uint1 at_078d[21];\n  uint1 __based(__segname(\"_CODE\")) *at_0900[2];\n  uint1 at_8e6e[4];\n};\n"
                   "_Packed struct codebreaker_code_3 {\n  uint1 at_0010[4];\n};\n");
    const auto places = code_data_places(dir.path(), {{"codebreaker_code_2", {2, 0x5000}}});
    CB_CHECK_EQ(places.original.size(), std::size_t(29));   // (segment 3's are not in the build)
    CB_CHECK_EQ(places.original.at({2, 0x78d}), places.built.at({2, 0x5000}));
    CB_CHECK_EQ(places.original.at({2, 0x8e6f}), places.built.at({2, 0x5000 + 21 + 4 + 1}));
    CB_CHECK(places.original.at({2, 0x8e6e}) != places.original.at({2, 0x78d}));
    fs::write_text(dir.path() / "m.h", "_Packed struct codebreaker_code_2 {\n  uint1 at_0010[4];\n  unsigned char gap_0014[12];\n  uint1 at_0020[2];\n};\n");
    const auto in_place = code_data_places(dir.path(), {{"codebreaker_code_2", {2, 0x10}}});   // (the original's own bytes)
    CB_CHECK_EQ(in_place.original.size(), std::size_t(6));
    CB_CHECK(in_place.original == in_place.built);
    CB_CHECK(code_data_places(dir.path() / "none", {}).original.empty());
});

CB_TEST("verify.isolated16.the_tables_are_a_document_and_back", [] {
    IsolatedTables t;
    t.funcs.insert_or_assign("b", IsolatedTables::Function{8, true});
    t.funcs.insert_or_assign("a", IsolatedTables::Function{-1, false});
    t.wide = {"b"};
    t.place["a"] = {2, 0x10};
    t.place["b"] = {3, 0x20};
    const knowledge::Value doc = t.to_value();
    const IsolatedTables back = IsolatedTables::from_value(doc);
    CB_CHECK_EQ(back.funcs.size(), std::size_t(2));
    CB_CHECK(back.funcs.at("b") == t.funcs.at("b"));
    CB_CHECK(back.funcs.at("a") == t.funcs.at("a"));
    CB_CHECK_EQ(back.funcs.begin()->first, "b");   // (in the order given)
    CB_CHECK(back.wide == t.wide);
    CB_CHECK_EQ(back.place.at("b").off, 0x20u);
    CB_CHECK_THROWS_AS(FormatError, (void)IsolatedTables::from_value(knowledge::Value("not a document")));
    CB_CHECK_THROWS_AS(FormatError, (void)IsolatedTables::from_value(knowledge::Value(knowledge::Value::Map{{"funcs", knowledge::Value(knowledge::Value::Map{{"x", knowledge::Value("y")}})},
                                                                                                           {"wide", knowledge::Value(knowledge::Value::List{})},
                                                                                                           {"place", knowledge::Value(knowledge::Value::Map{})}})));
});

// USER's 13:0AA4: an answer halved until it is 0000:D040 looked like the first function of segment 8 in the original, another in the build.
CB_TEST("verify.isolated16.calls_that_differ_in_names_alone", [] {
    CB_CHECK(names_alone_differ({"sub_13_0462(ce12,&sub_8_0000,d040)"}, {"sub_13_0462(ce12,&sub_8_48FA,d040)"}));
    CB_CHECK(names_alone_differ({"sub_9_02EA(14,b03c)"}, {"sub_9_02EA(14,stack)"}));
    CB_CHECK(!names_alone_differ({"sub_9_02EA(14,b03c)"}, {"sub_9_02EA(15,stack)"}));
    CB_CHECK(!names_alone_differ({"sub_9_02EA(&sub_1_0000,1)"}, {"sub_9_02EB(&sub_1_0010,1)"}));
    CB_CHECK(!names_alone_differ({"sub_9_02EA(1)"}, {"sub_9_02EA(1)"}));
    CB_CHECK(!names_alone_differ({"sub_9_02EA(1)"}, {}));
});

CB_TEST("verify.isolated16.what_a_difference_says", [] {
    GatePrint a, b;
    a.exit = b.exit = "ret";
    a.result_kind = b.result_kind = GatePrint::ResultKind::Number;
    a.result = b.result = 5;
    a.pop = b.pop = 8;
    a.kept = b.kept = std::array<bool, 3>{true, true, true};
    CB_CHECK(!gate_difference(a, b).has_value());
    GatePrint c = b;
    c.exit = "fault";
    CB_CHECK_EQ(gate_difference(a, c).value(), "ends: original ret, ours fault");
    c = b;
    // its frame used through DS, by ours alone
    c.frame_through_ds = 0xFE82;
    CB_CHECK_EQ(gate_difference(a, c).value(), "uses its frame through DS: ours at DS:fe82, the original never");
    a.frame_through_ds = 0xFEA0;
    CB_CHECK(!gate_difference(a, c).has_value());
    a.frame_through_ds.reset();
    c = b;
    a.calls = {"x()", "y()", "z()"};
    c.calls = {"x()", "w()"};
    CB_CHECK_EQ(gate_difference(a, c).value(), "calls: original [y(), z()], ours [w()]");
    // a run cut off at the step limit says nothing past where it stopped: the calls up to the shorter run's last are what compares
    c.exit = "truncated";
    c.calls = {"x()", "y()"};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.calls = {"x()", "q()"};
    CB_CHECK_EQ(gate_difference(a, c).value(), "calls: original [y(), z()], ours [q()]");
    // ... nor where the original goes on to a fault (SYSDETMG's 4:5484)
    a.exit = "fault";
    c.calls = {"x()", "y()"};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.calls = {"x()", "q()"};
    CB_CHECK(gate_difference(a, c).has_value());
    a.exit = "ret";
    // a function that leaves its arguments to the caller: the words the original takes off after it are the ones to pass
    c = b;
    a.calls = c.calls = {"api SETUPX.132()"};
    a.open[0] = {2, {"api SETUPX.132()", "api SETUPX.132(1)", "api SETUPX.132(1,2)", "api SETUPX.132(1,2,3)"}};
    c.open[0] = {0, {"api SETUPX.132()", "api SETUPX.132(1)", "api SETUPX.132(1,2)", "api SETUPX.132(1,2,9)"}};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.open[0].as[2] = "api SETUPX.132(1,7)";
    CB_CHECK_EQ(gate_difference(a, c).value(), "calls: original [api SETUPX.132(1,2)], ours [api SETUPX.132(1,7)]");
    a.open.clear();
    a.calls.clear();
    // what it leaves in the data segment and through a far pointer
    c = b;
    a.data = {{4, std::uint8_t{1}}, {6, std::uint8_t{2}}};
    c.data = {{4, std::uint8_t{1}}, {6, std::uint8_t{3}}, {8, std::uint8_t{4}}};
    CB_CHECK_EQ(gate_difference(a, c).value(), "leaves in the data segment: original [0006=2, 0008=none], ours [0006=3, 0008=4]");
    a.data.clear();
    c.data.clear();
    // a far pointer to one of the module's own functions is the function it names (where it sits differs in a rebuild)
    a.code_pointers = {{0x10 * 2, "WNDPROC"}};
    c.code_pointers = {{0x10 * 2, "WNDPROC"}};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.code_pointers = {{0x10 * 2, "OTHER"}};
    CB_CHECK_EQ(gate_difference(a, c).value(), "stores pointers to functions: original [DS:0010=&WNDPROC], ours [DS:0010=&OTHER]");
    a.code_pointers.clear();
    c.code_pointers.clear();
    a.far = {{0x5000, std::uint8_t{7}}};
    CB_CHECK_EQ(gate_difference(a, c).value(), "leaves through a far pointer: original [5000=7], ours [5000=none]");
    a.far_kept = {0x5000};   // (it held 7 already)
    CB_CHECK(!gate_difference(a, c).has_value());
    a.far_kept.clear();
    a.far.clear();
    // the result: a number, a function that sets none matches anything, a byte matches by its low byte
    c.result = 6;
    CB_CHECK_EQ(gate_difference(a, c).value(), "returns: original 5, ours 6");
    a.result_kind = GatePrint::ResultKind::NoResult;
    CB_CHECK(!gate_difference(a, c).has_value());
    a.result_kind = GatePrint::ResultKind::Byte;
    a.result = 0x12;
    c.result = 0x3412;
    c.result_kind = GatePrint::ResultKind::Number;
    CB_CHECK(!gate_difference(a, c).has_value());
    c.result = 0x3413;
    CB_CHECK_EQ(gate_difference(a, c).value(), "returns: original byte 12, ours 3413");
    c.result_kind = GatePrint::ResultKind::DataSelector;
    CB_CHECK(gate_difference(a, c).has_value());
    // (the original's own DS left in AX by its prologue: no result, ours anything)
    a.result_kind = GatePrint::ResultKind::DataSelector;
    c.result_kind = GatePrint::ResultKind::Number;
    c.result = 5;
    CB_CHECK(!gate_difference(a, c).has_value());
    // four bytes whose upper two are DX as it came in: the lower two alone
    a.result_kind = GatePrint::ResultKind::Number;
    a.result = 0x0C54000D;
    c.result = 0xD;
    CB_CHECK(gate_difference(a, c).has_value());
    a.low_word_only = true;
    CB_CHECK(!gate_difference(a, c).has_value());
    c.result = 0xE;
    CB_CHECK(gate_difference(a, c).has_value());
    // the stack and the registers
    a = b;
    c = b;
    c.pop = 10;
    CB_CHECK_EQ(gate_difference(a, c).value(), "removes argument bytes: original 8, ours 10");
    c = b;
    c.kept = std::array<bool, 3>{true, false, true};
    CB_CHECK_EQ(gate_difference(a, c).value(), "keeps SI, DI, DS: original kept/kept/kept, ours kept/changed/kept");
    // an interrupt: the registers the build set are the original's; one it did not set says nothing, but AX it must
    a = b;
    a.calls = {"api INT 31h"};
    a.interrupts[0] = {{"6", "87", "3", "4", "5", "6", "DS", "DS"}, 0xFF};
    c = a;
    c.interrupts[0] = {{"6", "87", "0", "0", "0", "0", "DS", "DS"}, 0x03};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.interrupts[0].registers[1] = "88";
    CB_CHECK_EQ(gate_difference(a, c).value(), "api INT 31h: original BX = 87, ours 88");
    c.interrupts[0].set = 0x02;
    CB_CHECK_EQ(gate_difference(a, c).value(), "api INT 31h: ours does not set AX");
    // one it did not set at the first interrupt and hands on at the second as it found it: what each side happened to have there
    a.calls = c.calls = {"api INT 21h", "api INT 21h"};
    a.interrupts[0] = a.interrupts[1] = {{"6", "87", "3", "4", "5", "0", "DS", "DS"}, 0xFF, 0x20};
    c.interrupts[0] = {{"6", "87", "3", "4", "5", "100", "DS", "DS"}, 0x01};
    c.interrupts[1] = {{"6", "87", "3", "4", "5", "100", "DS", "DS"}, 0x21};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.interrupts[1].registers[5] = "101";
    CB_CHECK_EQ(gate_difference(a, c).value(), "api INT 21h: original DI = 0, ours 101");
    c.interrupts[1].registers[5] = "100";
    a.interrupts[0].entered = 0;   // (the original put it there for the first)
    CB_CHECK_EQ(gate_difference(a, c).value(), "api INT 21h: original DI = 0, ours 100");
});

// BX beside ES is an offset only where the build set ES for the interrupt: left holding the stack's selector, it made BX = 0 a place in the stack.
// A run that writes more than its record keeps: what it left in memory is not all there, on either side (SYSDETMG's 2:23B4).
CB_TEST("verify.isolated16.a_record_that_is_full_says_nothing_of_memory", [] {
    GatePrint a, b;
    a.exit = b.exit = "ret";
    a.result_kind = b.result_kind = GatePrint::ResultKind::Number;
    a.far[0xB067EE] = 230;
    CB_CHECK(gate_difference(a, b).has_value());
    b.writes_lost = true;
    CB_CHECK(!gate_difference(a, b).has_value());
    b.result = 1;   // (its result still does)
    CB_CHECK(gate_difference(a, b).has_value());
});

// A byte written with the value it had is let pass only where the function read it first (`or dword ptr`): COMMCTRL's 6:2404, whose C stored one byte of four.
CB_TEST("verify.isolated16.a_store_over_the_same_value_still_says_its_width", [] {
    const auto print = [](std::uint32_t size, bool reads) {
        auto t = std::make_shared<w16::Trace16>();
        t->observed.mem_writes.push_back({.pc = 0, .addr = 0xB05000, .size = size, .value = 0, .n = 9, .old = 0});
        if (reads) t->observed.mem_reads.push_back({.pc = 0, .addr = 0xB05000, .size = 4, .value = 0, .n = 9});
        emulate::Run run;
        run.writes.push_back({.address = 0xB05000, .size = size, .value = 0, .old = 0});
        run.raw = std::shared_ptr<const w16::Trace16>(t);
        return gate_print(run, false, 0, {});
    };
    CB_CHECK(gate_difference(print(4, false), print(1, false)).has_value());
    CB_CHECK(!gate_difference(print(4, true), print(1, true)).has_value());
    CB_CHECK(!gate_difference(print(4, false), print(4, false)).has_value());
});

CB_TEST("verify.isolated16.an_interrupts_offset_is_told_with_the_segment_it_was_given", [] {
    const auto bx = [](std::uint16_t set) {
        auto t = std::make_shared<w16::Trace16>();
        t->entry_regs.ds = 0x400;
        t->entry_regs.ss = 0x330;
        emulate::ImportHit hit;
        hit.api = "INT 2Fh";
        hit.interrupt = 0x2F;
        hit.registers = {0x4A11, 0, 0, 0, 0, 0, 0x400, 0x330};
        hit.registers_set = set;
        t->imports_hit.push_back(hit);
        emulate::Run run;
        run.raw = std::shared_ptr<const w16::Trace16>(t);
        return gate_print(run, false, 0, {}).interrupts.at(0).registers[1];
    };
    CB_CHECK_EQ(bx(0x03), "0");       // (AX and BX)
    CB_CHECK_EQ(bx(0x83), "stack");   // (and ES)
});

// A place of the frame read through DS is another place in a DLL, and the same one in a program.
CB_TEST("verify.isolated16.a_programs_frame_is_in_its_data_segment", [] {
    auto t = std::make_shared<w16::Trace16>();
    t->entry_regs.ds = 0x400;
    t->entry_regs.ss = 0x330;
    t->layout.data_base = 0x100000;
    t->observed.mem_writes.push_back({.addr = w16::kStackBase + 0xFFC0, .size = 2, .n = 1});
    t->observed.mem_reads.push_back({.addr = 0x100000 + 0xFFDA, .size = 2, .n = 2});
    emulate::Run run;
    run.raw = std::shared_ptr<const w16::Trace16>(t);
    CB_CHECK(gate_print(run, false, 0, {}).frame_through_ds == 0xFFDA);
    CB_CHECK(!gate_print(run, false, 0, {}, true).frame_through_ds.has_value());
});

CB_TEST("verify.isolated16.an_input_as_a_verdict_names_it", [] {
    lanes::Vector16 v;
    v.args = {0x10, 0x20, 0xFFFF, 0x4, 0x99};
    CB_CHECK_EQ(gate_input_text(v), "args 10 20 ffff 4");
    v.guided = true;
    v.stub_ret = 0x1234;
    v.mem.push_back({w16::DataOffset{0x1c}, Bytes{1, 2}});
    v.mem.push_back({std::uint32_t{0xB00010}, Bytes{0xAB}});
    v.mem.push_back({w16::DataOffset{0x99}, Bytes{9}});   // (the first two only)
    CB_CHECK_EQ(gate_input_text(v), "guided args 10 20 ffff 4, DS:001c=0102, b00010=ab, windows returns 1234");
    v.mem = {{std::uint32_t{0xB00000}, Bytes(0x10000, 0x80)}};
    CB_CHECK(gate_input_text(v).ends_with("80808080... (65536 bytes), windows returns 1234"));
    v.vary = 7;   // (told by its seed, not by the 64 KB behind its pointers)
    CB_CHECK_EQ(gate_input_text(v), "varied 7, args 10 20 ffff 4");
});

// A number that happens to be a place among the function's own arguments is a number: what lies there is compared only where the original takes the address of one.
CB_TEST("verify.isolated16.a_number_that_is_a_place_among_the_arguments_is_a_number", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, const Bytes& first, const Bytes& place) {
        // enter 0, 0 / first / push the place / push 5 / call takes / leave / retf 4 ... takes: ret 4
        Bytes code{0xC8, 0, 0, 0};
        code.insert(code.end(), first.begin(), first.end());
        code.insert(code.end(), place.begin(), place.end());
        code.insert(code.end(), {0x6A, 5, 0xE8});
        const std::uint8_t to = static_cast<std::uint8_t>(0x30 - (code.size() + 2));
        code.insert(code.end(), {to, 0, 0xC9, 0xCA, 4, 0});
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const Bytes takes{0xC2, 4, 0};
        std::copy(takes.begin(), takes.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 0x30));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _hands\n0004:0000016a  _takes\n");
        return file;
    };
    const auto judge = [&](const sfs::path& original, const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("hands", IsolatedTables::Function{4, true});
        options.tables->funcs.insert_or_assign("takes", IsolatedTables::Function{4, false});
        options.tables->place["hands"] = {4, 0x13A};
        options.tables->place["takes"] = {4, 0x16A};
        return gate.check(original, ours.parent_path(), {"hands"}, options).at(0).verdict;
    };
    const Bytes set{0xC7, 0x46, 0x06, 1, 0};                                     // mov word [bp+6], 1
    const Bytes number{0x68, 0xE0, 0xFF}, address{0x8D, 0x46, 0x06, 0x50};       // push FFE0h; lea ax, [bp+6] / push ax
    CB_CHECK(judge(module_of("number", {}, number), module_of("number_set", set, number)) == store::Verdict::Equivalent);
    CB_CHECK(judge(module_of("address", {}, address), module_of("address_set", set, address)) == store::Verdict::Divergent);
});

// Two bytes that calls answer, compared: the C that has a sign for one and none for the other finds them equal below 80h only. (SUWIN's 6:78E2)
CB_TEST("verify.isolated16.two_bytes_that_are_equal_are_tried_from_80h_on", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, const Bytes& compare) {
        // enter 2, 0 / call one / mov [bp-1], al / call other / the compare / mov ax, 1 / je out / inc ax / out: leave / ret ... one: ret, other: ret
        Bytes code{0xC8, 2, 0, 0, 0xE8, 0x29, 0, 0x88, 0x46, 0xFF, 0xE8, 0x27, 0};
        code.insert(code.end(), compare.begin(), compare.end());
        code.insert(code.end(), {0xB8, 1, 0, 0x74, 0x01, 0x40, 0xC9, 0xC3});
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        bytes[at + 0x30] = bytes[at + 0x34] = 0xC3;
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _same\n0004:0000016a  _one\n0004:0000016e  _other\n");
        return file;
    };
    const sfs::path original = module_of("original", {0x3A, 0x46, 0xFF});   // cmp al, [bp-1]
    const auto judge = [&](const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        for (const auto& [name, offset] : {std::pair{"same", 0x13Au}, {"one", 0x16Au}, {"other", 0x16Eu}}) {
            options.tables->funcs.insert_or_assign(name, IsolatedTables::Function{0, false});
            options.tables->place[name] = {4, offset};
        }
        return gate.check(original, ours.parent_path(), {"same"}, options).at(0).verdict;
    };
    // cbw / mov cx, ax / mov al, [bp-1] / then cbw, or sub ah, ah / cmp ax, cx
    CB_CHECK(judge(module_of("signed", {0x98, 0x8B, 0xC8, 0x8A, 0x46, 0xFF, 0x98, 0x3B, 0xC1})) == store::Verdict::Equivalent);
    CB_CHECK(judge(module_of("mixed", {0x98, 0x8B, 0xC8, 0x8A, 0x46, 0xFF, 0x2A, 0xE4, 0x3B, 0xC1})) == store::Verdict::Divergent);
});

// Every case of a jump through a table is asked for, and counted: one that is another number in ours is found wherever it is.
CB_TEST("verify.isolated16.every_case_of_a_table_of_jumps_is_run", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, int wrong) {
        // enter 0, 0 / mov bx, [bp+4] / cmp bx, 5 / ja none / shl bx, 1 / jmp cs:[bx+14Eh] / nop / the table / six cases / none: xor ax, ax / leave / ret 2
        Bytes code{0xC8, 0, 0, 0, 0x8B, 0x5E, 4, 0x83, 0xFB, 5, 0x77, 0x3E, 0xD1, 0xE3, 0x2E, 0xFF, 0xA7, 0x4E, 0x01, 0x90};
        for (int i = 0; i < 6; ++i) code.insert(code.end(), {static_cast<std::uint8_t>(0x5A + 7 * i), 0x01});
        for (int i = 0; i < 6; ++i) code.insert(code.end(), {0xB8, static_cast<std::uint8_t>(0x30 + i + (i == wrong ? 0x10 : 0)), 0, 0xC9, 0xC2, 2, 0});   // mov ax, n / leave / ret 2
        code.insert(code.end(), {0x33, 0xC0, 0xC9, 0xC2, 2, 0});
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _chooses\n");
        return file;
    };
    const sfs::path original = module_of("original", -1);
    const auto judge = [&](const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("chooses", IsolatedTables::Function{2, false});
        options.tables->place["chooses"] = {4, 0x13A};
        return gate.check(original, ours.parent_path(), {"chooses"}, options).at(0);
    };
    const Isolated16Answer same = judge(module_of("same", -1));
    CB_CHECK_EQ(same.why, "");
    CB_CHECK_EQ(same.ran, "ran 27 of 27 instructions, 0 of 0 calls");   // (six before the table, three in each case and in the default)
    for (int wrong = 0; wrong < 6; ++wrong) CB_CHECK(judge(module_of(std::format("wrong{}", wrong), wrong)).verdict == store::Verdict::Divergent);
});

// A word read as a byte is found: one with a high byte is put there, and what each of the two leads to is told apart (PROGMAN's 2:196A).
CB_TEST("verify.isolated16.a_word_that_is_read_as_a_byte_is_another_place", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, std::uint8_t clears) {
        // enter 0, 0 / call one / mov es, dx / mov bx, ax / mov bx, es:[bx+4] / two nops, or sub bh, bh / mov al, es:[bx] / sub ah, ah / leave / ret ... one: ret
        Bytes code{0xC8, 0, 0, 0, 0xE8, 0x29, 0, 0x8E, 0xC2, 0x8B, 0xD8, 0x26, 0x8B, 0x5F, 4};
        code.insert(code.end(), {clears, static_cast<std::uint8_t>(clears == 0x2A ? 0xFF : 0x90), 0x26, 0x8A, 0x07, 0x2A, 0xE4, 0xC9, 0xC3});
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        bytes[at + 0x30] = 0xC3;
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _reads\n0004:0000016a  _one\n");
        return file;
    };
    const sfs::path original = module_of("original", 0x90);
    const auto judge = [&](const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        for (const auto& [name, offset] : {std::pair{"reads", 0x13Au}, {"one", 0x16Au}}) {
            options.tables->funcs.insert_or_assign(name, IsolatedTables::Function{0, false});
            options.tables->place[name] = {4, offset};
        }
        return gate.check(original, ours.parent_path(), {"reads"}, options).at(0).verdict;
    };
    CB_CHECK(judge(module_of("same", 0x90)) == store::Verdict::Equivalent);
    CB_CHECK(judge(module_of("byte", 0x2A)) == store::Verdict::Divergent);
});

// What a function does with what it read through a null selector is nothing it ever does: a difference there is none, and one before it is.
CB_TEST("verify.isolated16.what_is_done_after_a_null_selector_is_no_difference", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, std::uint8_t first, std::uint8_t then) {
        // push 5, or 6 / call one / xor bx, bx / mov es, bx / mov ax, es:[6] / add ax, 1, or 2 / push ax / call one / ret ... one: ret 2
        const Bytes code{0x6A, first, 0xE8, 0x2B, 0, 0x33, 0xDB, 0x8E, 0xC3, 0x26, 0xA1, 6, 0, 0x05, then, 0, 0x50, 0xE8, 0x1C, 0, 0xC3}, called{0xC2, 2, 0};
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        std::copy(called.begin(), called.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 0x30));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _reads\n0004:0000016a  _one\n");
        return file;
    };
    const sfs::path original = module_of("original", 5, 1);
    const auto judge = [&](const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        for (const auto& [name, offset, removes] : {std::tuple{"reads", 0x13Au, 0}, {"one", 0x16Au, 2}}) {
            options.tables->funcs.insert_or_assign(name, IsolatedTables::Function{removes, false});
            options.tables->place[name] = {4, offset};
        }
        return gate.check(original, ours.parent_path(), {"reads"}, options).at(0);
    };
    CB_CHECK(judge(module_of("same", 5, 1)).verdict == store::Verdict::Equivalent);
    const Isolated16Answer after = judge(module_of("after", 5, 2));
    CB_CHECK(after.verdict == store::Verdict::Inconclusive);
    CB_CHECK(after.why.starts_with("not judged: goes through a null selector: "));
    CB_CHECK(judge(module_of("before", 6, 1)).verdict == store::Verdict::Divergent);
});

// A call that is the same whatever is in the frame is compared, though a later one is handed a local nothing set: that one alone says nothing (PROGMAN's 2:196A).
CB_TEST("verify.isolated16.a_call_before_the_first_that_minds_the_frame_is_compared", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, std::uint8_t less) {
        // enter 2, 0 / call one / push ax / call one / pop dx / sub dx, ax, or sub dx, dx / push dx / call two / push [bp-2] / call two / xor ax, ax / leave / ret ...
        // one: ret / two: ret 2. (Only where the two calls of one answer differently, in a varied run, is what two is handed first not 0.)
        const Bytes code{0xC8, 2, 0, 0, 0xE8, 0x29, 0, 0x50, 0xE8, 0x25, 0, 0x5A, 0x2B, less, 0x52, 0xE8, 0x20, 0, 0xFF, 0x76, 0xFE, 0xE8, 0x1A, 0, 0x33, 0xC0, 0xC9, 0xC3};
        const Bytes called{0xC3, 0x90, 0xC2, 2, 0};
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        std::copy(called.begin(), called.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 0x30));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _calls\n0004:0000016a  _one\n0004:0000016c  _two\n");
        return file;
    };
    const sfs::path original = module_of("original", 0xD0);
    const auto judge = [&](const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        for (const auto& [name, offset, removes] : {std::tuple{"calls", 0x13Au, 0}, {"one", 0x16Au, 0}, {"two", 0x16Cu, 2}}) {
            options.tables->funcs.insert_or_assign(name, IsolatedTables::Function{removes, false});
            options.tables->place[name] = {4, offset};
        }
        return gate.check(original, ours.parent_path(), {"calls"}, options).at(0);
    };
    CB_CHECK(judge(module_of("same", 0xD0)).verdict == store::Verdict::Equivalent);
    const Isolated16Answer other = judge(module_of("nothing", 0xD2));
    CB_CHECK(other.verdict == store::Verdict::Divergent);
    CB_CHECK(other.why.starts_with("varied "));
});

// Two bodies of one function of segment 4, each put in its own copy of the module, judged one against the other. It may call `one`, which takes a far pointer, and name
// `other`, which begins elsewhere in the second.
struct HandingOver {
    static constexpr std::uint32_t kFunction = 0x13A, kOne = 0x1C0, kOther = 0x1C4, kOtherMoved = 0x1C8, kText = 0x1D0;
    IsoWorld w;
    Bytes module = fs::read_file(iso_module());
    std::string text, text_ours, elsewhere;   // (what lies at kText, and in ours 10h further on)
    std::uint32_t text_segment = 4;
    std::uint32_t further = 0;   // (segment 3 is bytes 1, 2, 3 ...; in ours they begin so much further on)

    static void call_one(Bytes& code) {
        const std::uint32_t rel = kOne - (kFunction + static_cast<std::uint32_t>(code.size()) + 3);
        code.insert(code.end(), {0xE8, static_cast<std::uint8_t>(rel), static_cast<std::uint8_t>(rel >> 8)});
    }
    // push ss / lea ax, [bp+at] / push ax / call one
    static void hand_over(Bytes& code, int at) {
        code.insert(code.end(), {0x16, 0x8D, 0x46, static_cast<std::uint8_t>(at), 0x50});
        call_one(code);
    }
    // xor ax, ax / leave / ret 2
    static Bytes ended(Bytes code) {
        code.insert(code.end(), {0x33, 0xC0, 0xC9, 0xC2, 2, 0});
        return code;
    }
    Isolated16Answer judge(const Bytes& original, const Bytes& ours) {
        const formats::ne::Segment segment = formats::ne::Module::open(module).segments()[3];
        const std::size_t at = segment.file_offset;
        int n = 0;
        const auto module_of = [&](const Bytes& code, std::uint32_t other, const std::string& beside) {
            Bytes bytes = module;
            std::ranges::copy(code, bytes.begin() + static_cast<std::ptrdiff_t>(at + kFunction));
            const Bytes one{0xC2, 4, 0}, ret{0xC3};
            std::ranges::copy(one, bytes.begin() + static_cast<std::ptrdiff_t>(at + kOne));
            std::ranges::copy(ret, bytes.begin() + static_cast<std::ptrdiff_t>(at + other));
            const std::size_t texts = formats::ne::Module::open(module).segments()[text_segment - 1].file_offset + kText;
            if (!beside.empty()) std::copy_n(beside.c_str(), beside.size() + 1, bytes.begin() + static_cast<std::ptrdiff_t>(texts));
            if (further != 0) {
                const formats::ne::Module m = formats::ne::Module::open(module);
                const formats::ne::Segment third = m.segments()[2];
                const std::uint32_t moved = other == kOtherMoved ? further : 0, length = third.length + moved;
                for (std::uint32_t i = 0; i < length; ++i) bytes[third.file_offset + i] = i < moved ? 0 : static_cast<std::uint8_t>(i - moved + 1);
                const std::size_t entry = bytes[0x3C] + 256u * bytes[0x3D];
                const std::size_t table = entry + bytes[entry + 0x22] + 256u * bytes[entry + 0x23] + 2 * 8;   // (the third of its segments)
                bytes[table + 2] = bytes[table + 6] = static_cast<std::uint8_t>(length);
                bytes[table + 5] &= 0xFE;   // (no relocations)
            }
            if (!elsewhere.empty() && other == kOtherMoved) std::copy_n(elsewhere.c_str(), elsewhere.size() + 1, bytes.begin() + static_cast<std::ptrdiff_t>(texts + 0x10));
            bytes[at + segment.length] = bytes[at + segment.length + 1] = 0;   // (no relocations: they are the code's that was there, and one fell on the call)
            const sfs::path file = w.dir.path() / std::format("handing{}", n++) / "lz.dll";
            fs::write_file(file, bytes);
            fs::write_text(file.parent_path() / "m.map", std::format("0004:{:08x}  _hands\n0004:{:08x}  _one\n0004:{:08x}  _other\n", kFunction, kOne, other));
            return file;
        };
        const sfs::path first = module_of(original, kOther, text), second = module_of(ours, kOtherMoved, text_ours);
        Isolated16Options options;
        options.workers = 1;
        options.image = second;
        options.tables.emplace();
        for (const auto& [name, offset, removes] : {std::tuple{"hands", kFunction, 2}, {"one", kOne, 4}, {"other", kOther, 0}}) {
            options.tables->funcs.insert_or_assign(name, IsolatedTables::Function{removes, false});
            options.tables->place[name] = {4, offset};
        }
        return Isolated16(w.spec()).check(first, second.parent_path(), {"hands"}, options).at(0);
    }
};

// What a function puts in a record in its frame is what the call gets that is handed the record's address (SYSDETMG's 4:4B3C: seven numbers, each of which was wrong in
// a copy of the build and passed).
CB_TEST("verify.isolated16.a_record_a_call_is_handed_the_address_of_is_compared", [] {
    HandingOver h;
    const auto hands = [](std::size_t wrong) {
        // enter 4, 0 / mov word [bp-4], 1 / mov word [bp-2], 0 / mov bx, [bp+4] / cmp bx, 6 / ja end / shl bx, 1 / jmp cs:[bx+T] / T: seven places / each: mov word [bp-4], n / jmp end
        Bytes code{0xC8, 4, 0, 0, 0xC7, 0x46, 0xFC, 1, 0, 0xC7, 0x46, 0xFE, 0, 0, 0x8B, 0x5E, 4, 0x83, 0xFB, 6, 0x77, 0, 0xD1, 0xE3, 0x2E, 0xFF, 0xA7};
        constexpr std::size_t kCases = 7, kEach = 7, kJa = 20;
        const std::size_t table = code.size() + 2, bodies = table + 2 * kCases, end = bodies + kEach * kCases;
        code[kJa + 1] = static_cast<std::uint8_t>(end - (kJa + 2));
        const auto word = [&](std::size_t place) {
            const std::size_t offset = HandingOver::kFunction + place;
            code.insert(code.end(), {static_cast<std::uint8_t>(offset), static_cast<std::uint8_t>(offset >> 8)});
        };
        word(table);
        for (std::size_t c = 0; c < kCases; ++c) word(bodies + kEach * c);
        constexpr std::array<std::uint8_t, kCases> kNumbers{7, 9, 10, 11, 13, 14, 5};
        for (std::size_t c = 0; c < kCases; ++c)
            code.insert(code.end(), {0xC7, 0x46, 0xFC, static_cast<std::uint8_t>(kNumbers[c] + (c == wrong ? 0x20 : 0)), 0, 0xEB, static_cast<std::uint8_t>(kEach * (kCases - 1 - c))});
        HandingOver::hand_over(code, -4);
        return HandingOver::ended(std::move(code));
    };
    constexpr std::size_t kNone = 7;
    const Isolated16Answer same = h.judge(hands(kNone), hands(kNone));
    CB_CHECK_EQ(same.why, "");
    CB_CHECK(same.verdict == store::Verdict::Equivalent);
    for (std::size_t wrong = 0; wrong < kNone; ++wrong) {
        const Isolated16Answer other = h.judge(hands(kNone), hands(wrong));
        CB_CHECK(other.verdict == store::Verdict::Divergent);
        CB_CHECK(other.why.find("hands one another record: byte 0 at argument 1") != std::string::npos);
    }
});

// What a call through a pointer is handed is compared, though nobody knows its callee: how many words, and which. DSKMAINT's 4:BC80 pushed fourteen and its C two, and
// that passed.
CB_TEST("verify.isolated16.a_call_through_a_pointer_is_handed_the_same_words", [] {
    HandingOver h;
    using Words = std::vector<std::uint8_t>;
    const auto push = [](Bytes& code, const Words& words) {
        for (const std::uint8_t w : words) code.insert(code.end(), {0x6A, w});
    };
    // enter 2, 0 / cmp word [bp+4], 0 / je end / ... / end: xor ax, ax / leave / ret 2
    const auto ended = [](const Bytes& inner) {
        Bytes code{0xC8, 2, 0, 0, 0x83, 0x7E, 4, 0, 0x74, static_cast<std::uint8_t>(inner.size())};
        code.insert(code.end(), inner.begin(), inner.end());
        return HandingOver::ended(std::move(code));
    };
    const Bytes call{0xFF, 0x1E, 0x20, 0};   // call far [20h]
    const auto calls = [&](const Words& words, const Bytes& after = {}) {
        Bytes code;
        push(code, words);
        code.insert(code.end(), call.begin(), call.end());
        code.insert(code.end(), after.begin(), after.end());
        return ended(code);
    };
    const auto refused = [&](const Bytes& a, const Bytes& b, std::string_view why) {
        const Isolated16Answer answer = h.judge(a, b);
        CB_CHECK(answer.verdict == store::Verdict::Divergent);
        CB_CHECK(answer.why.find(why) != std::string::npos);
    };
    const Isolated16Answer same = h.judge(calls({1, 2, 3}), calls({1, 2, 3}));
    CB_CHECK_EQ(same.why, "");
    CB_CHECK(same.verdict == store::Verdict::Equivalent);
    CB_CHECK(same.ran.find("arguments not known") == std::string::npos);
    // (its result goes, with a word pushed before it, to another nobody knows: whose word that was is not known, and the verdict says so)
    const Bytes unknown = calls({1, 2}, {0x50, 0xFF, 0x1E, 0x24, 0});   // push ax / call far [24h]
    const Isolated16Answer open = h.judge(unknown, unknown);
    CB_CHECK(open.verdict == store::Verdict::Equivalent);
    CB_CHECK(open.ran.find("; arguments not known: 0148") != std::string::npos);
    refused(calls({1, 2, 3}), calls({2, 3}), "handed 3 words by the original, 2 by ours");
    refused(calls({1, 2, 3}), calls({0, 1, 2, 3}), "handed 3 words by the original, 4 by ours");
    refused(calls({1, 2, 3}), calls({1, 5, 3}), "handed 5 as argument 2 from the last, the original 2");
    // (the caller's to take off: add sp, n)
    const auto cleaned = [](std::uint8_t n) { return Bytes{0x83, 0xC4, n}; };
    CB_CHECK_EQ(h.judge(calls({1, 2, 3}, cleaned(6)), calls({1, 2, 3}, cleaned(6))).why, "");
    refused(calls({1, 2, 3}, cleaned(6)), calls({2, 3}, cleaned(4)), "handed 3 words by the original, 2 by ours");
    // (one among the arguments of a call of its own: the word pushed before it is the other's, as in ours that makes this call first. push 7 / push 1 / call far [20h] /
    // push ax / call one; push 1 / call far [20h] / push 7 / push ax / call one)
    const auto inside = [&](bool first, std::uint8_t handed) {
        constexpr std::size_t kStart = 10;
        Bytes code;
        if (!first) push(code, {7});
        push(code, {1, handed});
        code.insert(code.end(), call.begin(), call.end());
        if (first) code.insert(code.end(), {0x8B, 0xD8}), push(code, {7});   // (mov bx, ax)
        code.push_back(first ? 0x53 : 0x50);
        const std::uint32_t rel = HandingOver::kOne - (HandingOver::kFunction + static_cast<std::uint32_t>(kStart + code.size()) + 3);
        code.insert(code.end(), {0xE8, static_cast<std::uint8_t>(rel), static_cast<std::uint8_t>(rel >> 8)});
        return ended(code);
    };
    CB_CHECK_EQ(h.judge(inside(false, 2), inside(true, 2)).why, "");
    // (the same words pushed on two ways to one call: cmp word [bp+4], 1 / push 1 / je a / push 2 / jmp b / a: push 3 / b: call far [20h])
    const auto shared = [&](bool lost) {
        Bytes code{0x6A, 1, 0x83, 0x7E, 4, 1, 0x74, 4, 0x6A, 2, 0xEB, 2, 0x6A, 3};
        if (lost) code = {0x83, 0x7E, 4, 1, 0x74, 4, 0x6A, 2, 0xEB, 2, 0x6A, 3};
        code.insert(code.end(), call.begin(), call.end());
        return ended(code);
    };
    CB_CHECK_EQ(h.judge(shared(false), shared(false)).why, "");
    refused(shared(false), shared(true), "handed 2 words by the original, 1 by ours");
});

// A text beside the code whose address the C gives as a number is right while the build has the text there, and wrong when it has something else (CTL3DV2's
// CTL3DWININICHANGE in a build that ordered the segment otherwise).
CB_TEST("verify.isolated16.a_number_that_is_a_texts_address_is_the_text", [] {
    HandingOver h;
    Bytes code{0xC8, 0, 0, 0, 0x0E, 0x68, static_cast<std::uint8_t>(HandingOver::kText), HandingOver::kText >> 8};   // enter 0, 0 / push cs / push offset text / call one
    HandingOver::call_one(code);
    code = HandingOver::ended(std::move(code));
    h.text = "kanji", h.text_ours = "kanji";
    CB_CHECK_EQ(h.judge(code, code).why, "");
    h.text_ours = "hangeul";
    const Isolated16Answer other = h.judge(code, code);
    CB_CHECK(other.verdict == store::Verdict::Divergent);
    CB_CHECK(other.why.find("the text 'kanji'") != std::string::npos);
    h.text = "\x01\x02\x03\x04";   // (no text)
    CB_CHECK_EQ(h.judge(code, code).why, "");
});

// And one the C names is the text wherever the build puts it, in a segment beside code or in one that holds texts only (NETDI's 54): what the call answers is the same too.
CB_TEST("verify.isolated16.a_text_the_build_has_elsewhere_is_the_text", [] {
    for (const std::uint32_t segment : {4u, 2u}) {   // (the functions are all in 4)
        HandingOver h;
        h.text_segment = segment;
        // enter 0, 0 / push the segment / push offset text / call one / mov [20h], ax
        const auto hands = [segment](std::uint32_t text) {
            const std::uint32_t selector = (w16::kModuleSlot + segment - 1) * 8;
            Bytes code{0xC8, 0, 0, 0, 0x68, static_cast<std::uint8_t>(selector), static_cast<std::uint8_t>(selector >> 8), 0x68, static_cast<std::uint8_t>(text), static_cast<std::uint8_t>(text >> 8)};
            HandingOver::call_one(code);
            code.insert(code.end(), {0xA3, 0x20, 0});
            return HandingOver::ended(std::move(code));
        };
        constexpr std::uint32_t kElsewhere = HandingOver::kText + 0x10;
        h.text = "kanji", h.text_ours = "hangeul", h.elsewhere = "kanji";
        CB_CHECK_EQ(h.judge(hands(HandingOver::kText), hands(kElsewhere)).why, "");
        CB_CHECK(h.judge(hands(HandingOver::kText), hands(HandingOver::kText)).verdict == store::Verdict::Divergent);   // (the number, where another text lies)
        h.elsewhere = "kanja";
        CB_CHECK(h.judge(hands(HandingOver::kText), hands(kElsewhere)).verdict == store::Verdict::Divergent);
        h.text = h.elsewhere = "%";   // (two bytes beside code are no text, in a segment without code they are)
        CB_CHECK((h.judge(hands(HandingOver::kText), hands(kElsewhere)).verdict == store::Verdict::Divergent) == (segment == 4));
    }
    // What is no text, a table in such a segment, is the same place where the build has the whole segment further on: segment 3, 18h bytes, lies 2 bytes further in ours.
    HandingOver h;
    h.further = 2;
    const auto hands = [](std::uint8_t at) {
        constexpr std::uint32_t kSelector = (w16::kModuleSlot + 2) * 8;
        Bytes code{0xC8, 0, 0, 0, 0x68, kSelector & 0xFF, kSelector >> 8, 0x6A, at};
        HandingOver::call_one(code);
        code.insert(code.end(), {0xA3, 0x20, 0});
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK_EQ(h.judge(hands(4), hands(6)).why, "");
    CB_CHECK(h.judge(hands(4), hands(7)).verdict == store::Verdict::Divergent);
    CB_CHECK(h.judge(hands(4), hands(4)).verdict == store::Verdict::Divergent);
});

// A double is eight bytes. Its upper half, which is all there is of 1.0 and 2.0, is compared where it is left in memory and where a call gets its address; two stores
// of four bytes are as good as one of eight.
CB_TEST("verify.isolated16.the_upper_half_of_a_double_is_compared", [] {
    HandingOver h;
    const Bytes one{0x9B, 0xD9, 0xE8}, two{0x9B, 0xD9, 0xE8, 0xDC, 0xC0};   // fld1; fld1 / fadd st(0), st(0)
    const auto left = [](const Bytes& number) {   // enter 0, 0 / the number / fstp qword [20h]
        Bytes code{0xC8, 0, 0, 0};
        code.insert(code.end(), number.begin(), number.end());
        code.insert(code.end(), {0xDD, 0x1E, 0x20, 0});
        return HandingOver::ended(std::move(code));
    };
    // mov dword [20h], 0 / mov dword [24h], 3FF00000h
    const Bytes halves = HandingOver::ended({0xC8, 0, 0, 0, 0x66, 0xC7, 0x06, 0x20, 0, 0, 0, 0, 0, 0x66, 0xC7, 0x06, 0x24, 0, 0, 0, 0xF0, 0x3F});
    CB_CHECK_EQ(h.judge(left(one), left(one)).why, "");
    CB_CHECK_EQ(h.judge(left(one), halves).why, "");
    CB_CHECK(h.judge(left(one), left(two)).verdict == store::Verdict::Divergent);
    const auto handed = [](const Bytes& number) {   // enter 8, 0 / the number / fstp qword [bp-8] / call one
        Bytes code{0xC8, 8, 0, 0};
        code.insert(code.end(), number.begin(), number.end());
        code.insert(code.end(), {0xDD, 0x5E, 0xF8});
        HandingOver::hand_over(code, -8);
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK_EQ(h.judge(handed(one), handed(one)).why, "");
    CB_CHECK(h.judge(handed(one), handed(two)).verdict == store::Verdict::Divergent);
});

// The same for a record in the data segment that holds something else again when the function returns.
CB_TEST("verify.isolated16.a_record_in_the_data_segment_is_compared_as_it_is_at_the_call", [] {
    HandingOver h;
    const auto hands = [](std::uint8_t number) {
        // enter 0, 0 / mov word [10h], number / push ds / push 10h / call one / mov word [10h], 0
        Bytes code{0xC8, 0, 0, 0, 0xC7, 0x06, 0x10, 0, number, 0, 0x1E, 0x6A, 0x10};
        HandingOver::call_one(code);
        code.insert(code.end(), {0xC7, 0x06, 0x10, 0, 0, 0});
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK(h.judge(hands(7), hands(7)).verdict == store::Verdict::Equivalent);
    CB_CHECK(h.judge(hands(7), hands(8)).verdict == store::Verdict::Divergent);
});

// What lies behind the record in the frame is another local in each build: one the function reads itself, or one whose address it takes.
CB_TEST("verify.isolated16.a_local_behind_a_record_is_no_part_of_it", [] {
    HandingOver h;
    // enter 6, 0 / mov word [bp-4], 7 / mov word [bp-2], number / mov word [bp-6], 5 / ... / mov ax or cx, [bp-2]: of no use
    const auto read = [](std::uint8_t number) {
        Bytes code{0xC8, 6, 0, 0, 0xC7, 0x46, 0xFC, 7, 0, 0xC7, 0x46, 0xFE, number, 0};
        HandingOver::hand_over(code, -4);
        code.insert(code.end(), {0x8B, 0x46, 0xFE});
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK_EQ(h.judge(read(5), read(9)).why, "");
    // (the same, and lea cx, [bp-2] in place of the read)
    const auto taken = [](std::uint8_t number) {
        Bytes code{0xC8, 6, 0, 0, 0xC7, 0x46, 0xFC, 7, 0, 0xC7, 0x46, 0xFE, number, 0, 0x8D, 0x4E, 0xFE};
        HandingOver::hand_over(code, -4);
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK_EQ(h.judge(taken(5), taken(9)).why, "");
    // (neither: it can only be there for the call)
    const auto unread = [](std::uint8_t number) {
        Bytes code{0xC8, 6, 0, 0, 0xC7, 0x46, 0xFC, 7, 0, 0xC7, 0x46, 0xFE, number, 0};
        HandingOver::hand_over(code, -4);
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK(h.judge(unread(5), unread(9)).verdict == store::Verdict::Divergent);
    // (nor does `or word ptr [bp-2], number` read it)
    const auto flags = [](std::uint8_t number) {
        Bytes code{0xC8, 6, 0, 0, 0xC7, 0x46, 0xFC, 7, 0, 0xC7, 0x46, 0xFE, 1, 0, 0x83, 0x4E, 0xFE, number};
        HandingOver::hand_over(code, -4);
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK(h.judge(flags(4), flags(8)).verdict == store::Verdict::Divergent);
    // (one instruction filled the place from its start through that byte: it is the record's, though the function reads it too. push ss / pop es / lea di, [bp-6] /
    // mov cx, 3 / mov ax, number / rep stosw / mov word [bp-6], 7 / mov word [bp-4], 7)
    const auto filled = [](std::uint8_t number) {
        Bytes code{0xC8, 6, 0, 0, 0x57, 0x16, 0x07, 0x8D, 0x7E, 0xFA, 0xB9, 3, 0, 0xB8, number, 0, 0xF3, 0xAB, 0xC7, 0x46, 0xFA, 7, 0, 0xC7, 0x46, 0xFC, 7, 0};
        HandingOver::hand_over(code, -6);
        code.insert(code.end(), {0x8B, 0x46, 0xFE, 0x5F});
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK_EQ(h.judge(filled(5), filled(5)).why, "");
    CB_CHECK(h.judge(filled(5), filled(9)).verdict == store::Verdict::Divergent);
});

// An application's stack is in its data segment: there a near pointer to a local is one word, and a library hands that on to nobody.
CB_TEST("verify.isolated16.a_near_pointer_to_a_local_is_one_in_an_application", [] {
    HandingOver h;
    // enter 4, 0 / mov word [bp-4], number / push 7 / lea ax, [bp-4] / push ax / call one
    const auto hands = [](std::uint8_t number) {
        Bytes code{0xC8, 4, 0, 0, 0xC7, 0x46, 0xFC, number, 0, 0x6A, 7, 0x8D, 0x46, 0xFC, 0x50};
        HandingOver::call_one(code);
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK_EQ(h.judge(hands(5), hands(9)).why, "");
    const std::size_t header = h.module[0x3C] + 256u * h.module[0x3D];
    h.module[header + 0x0D] &= 0x7F;   // (no library)
    CB_CHECK_EQ(h.judge(hands(5), hands(5)).why, "");
    CB_CHECK(h.judge(hands(5), hands(9)).verdict == store::Verdict::Divergent);
});

// What ours alone stores is another record's byte only where the original's goes on behind it: a local nobody reads may lie behind the record in ours.
CB_TEST("verify.isolated16.a_store_of_ours_alone_counts_within_the_record", [] {
    HandingOver h;
    // enter 8, 0 / mov word [bp-8], 7 / mov word [bp-6], 5 or nops / mov word [bp-4], 9 or nops
    const auto hands = [](bool second, bool third) {
        Bytes code{0xC8, 8, 0, 0, 0xC7, 0x46, 0xF8, 7, 0};
        const Bytes none(5, 0x90), middle{0xC7, 0x46, 0xFA, 5, 0}, last{0xC7, 0x46, 0xFC, 9, 0};
        code.insert(code.end(), (second ? middle : none).begin(), (second ? middle : none).end());
        code.insert(code.end(), (third ? last : none).begin(), (third ? last : none).end());
        HandingOver::hand_over(code, -8);
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK_EQ(h.judge(hands(false, false), hands(false, true)).why, "");
    CB_CHECK(h.judge(hands(false, true), hands(true, true)).verdict == store::Verdict::Divergent);
    CB_CHECK(h.judge(hands(true, true), hands(true, false)).verdict == store::Verdict::Divergent);
});

// A byte of the record that the original copied from a local nothing had set says nothing.
CB_TEST("verify.isolated16.a_byte_of_a_record_copied_from_nothing_says_nothing", [] {
    HandingOver h;
    const auto hands = [](const Bytes& sets) {
        Bytes code{0xC8, 6, 0, 0};
        code.insert(code.end(), sets.begin(), sets.end());
        HandingOver::hand_over(code, -4);
        return HandingOver::ended(std::move(code));
    };
    // mov ax, [bp-6] / mov [bp-4], ax; and mov word [bp-4], 5 / nop
    CB_CHECK_EQ(h.judge(hands({0x8B, 0x46, 0xFA, 0x89, 0x46, 0xFC}), hands({0xC7, 0x46, 0xFC, 5, 0, 0x90})).why, "");
});

// An address in the record is the place it names: one in the frame, or one of the module's functions, wherever the build has it.
CB_TEST("verify.isolated16.an_address_in_a_record_is_the_place_it_names", [] {
    HandingOver h;
    // enter 12, 0 / lea ax, [bp+local] / mov [bp-8], ax / mov [bp-6], ss
    const auto local = [](int at) {
        Bytes code{0xC8, 12, 0, 0, 0x8D, 0x46, static_cast<std::uint8_t>(at), 0x89, 0x46, 0xF8, 0x8C, 0x56, 0xFA};
        HandingOver::hand_over(code, -8);
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK_EQ(h.judge(local(-2), local(-12)).why, "");
    // enter 4, 0 / mov word [bp-4], function / mov [bp-2], cs
    const auto function = [](std::uint32_t at) {
        Bytes code{0xC8, 4, 0, 0, 0xC7, 0x46, 0xFC, static_cast<std::uint8_t>(at), static_cast<std::uint8_t>(at >> 8), 0x8C, 0x4E, 0xFE};
        HandingOver::hand_over(code, -4);
        return HandingOver::ended(std::move(code));
    };
    CB_CHECK_EQ(h.judge(function(HandingOver::kOther), function(HandingOver::kOtherMoved)).why, "");
    CB_CHECK(h.judge(function(HandingOver::kOther), function(HandingOver::kOne)).verdict == store::Verdict::Divergent);
});

// A function whose far address is in a table of the code segment, which C reads as data, is that function wherever a build has it (PIFMGR's ENUMPROPERTYSHEETS).
CB_TEST("verify.isolated16.a_function_named_in_a_table_of_the_code_segment_is_that_function", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const formats::ne::Segment segment = formats::ne::Module::open(module).segments()[3];
    const std::size_t at = segment.file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, std::uint8_t function, std::uint8_t named) {
        // enter 0, 0 / les bx, [bp+4] / mov eax, cs:[18Ah] / mov es:[bx], eax / xor ax, ax / leave / ret 4 ... one: ret ... 18Ah: one, and the segment it is in
        const Bytes code{0xC8, 0, 0, 0, 0xC4, 0x5E, 4, 0x66, 0x2E, 0xA1, 0x8A, 0x01, 0x66, 0x26, 0x89, 0x07, 0x33, 0xC0, 0xC9, 0xC2, 4, 0};
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        bytes[segment.file_offset + 0x100 + function] = 0xC3;
        const Bytes table{named, 0x01, 0xFF, 0xFF};
        std::copy(table.begin(), table.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 0x50));
        const Bytes fix{2, 0, 0x8C, 0x01, 4, 0, 0, 0};   // (the segment's first relocation: a selector at 18Ch, segment 4's)
        std::copy(fix.begin(), fix.end(), bytes.begin() + static_cast<std::ptrdiff_t>(segment.file_offset + segment.length + 2));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", std::format("0004:0000013a  _stores\n0004:0000018a  _codebreaker_code_4\n0004:000001{:02x}  _one\n", function));
        fs::write_text(w.dir.path() / label / "m.h", "_Packed struct codebreaker_code_4 {\n  void __far *at_018a[1];\n};\n");
        return file;
    };
    const sfs::path original = module_of("original", 0x6A, 0x6A);
    const auto judge = [&](const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        for (const auto& [name, offset, removes] : {std::tuple{"stores", 0x13Au, 4}, {"one", 0x16Au, 0}}) {
            options.tables->funcs.insert_or_assign(name, IsolatedTables::Function{removes, false});
            options.tables->place[name] = {4, offset};
        }
        return gate.check(original, ours.parent_path(), {"stores"}, options).at(0);
    };
    const Isolated16Answer moved = judge(module_of("moved", 0x72, 0x72));
    CB_CHECK_EQ(moved.why, "");
    CB_CHECK(moved.verdict == store::Verdict::Equivalent);
    CB_CHECK(judge(module_of("another", 0x72, 0x74)).verdict == store::Verdict::Divergent);
});

// A loop of ours with no end, or one that only takes longer than a run may: the first passed, its run cut off with nothing done differently (SETUPX's 25:0838, where
// Setup of Windows 95 hung).
CB_TEST("verify.isolated16.a_loop_with_no_end_is_not_the_same", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, const Bytes& body) {
        // push bp / mov bp, sp / push si / the body / mov ax, result / pop si / leave / retf 4
        Bytes code{0x55, 0x8B, 0xEC, 0x56};
        code.insert(code.end(), body.begin(), body.end());
        const Bytes leave{0x5E, 0xC9, 0xCA, 0x04, 0x00};
        code.insert(code.end(), leave.begin(), leave.end());
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _text\n");
        return file;
    };
    const sfs::path original = module_of("original", {0xB9, 0x04, 0, 0xE2, 0xFE, 0xB8, 0x07, 0});   // mov cx, 4 / loop $ / mov ax, 7
    const auto beside = [&](const sfs::path& retail, const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("text", IsolatedTables::Function{4, true});
        options.tables->place["text"] = {4, 0x13A};
        return gate.check(retail, ours.parent_path(), {"text"}, options).at(0);
    };
    const auto judge = [&](const sfs::path& ours) { return beside(original, ours); };
    CB_CHECK(judge(original).verdict == store::Verdict::Equivalent);
    const Isolated16Answer endless = judge(module_of("endless", {0xEB, 0xFE, 0x90, 0xB8, 0x07, 0}));   // jmp $
    // (nor where the original faults: mov ax, 1234h / mov es, ax)
    const sfs::path faulting = module_of("faulting", {0xB8, 0x34, 0x12, 0x8E, 0xC0, 0x90});
    CB_CHECK(beside(faulting, w.dir.path() / "endless" / "lz.dll").why.ends_with("ends: original fault, ours never"));
    CB_CHECK(endless.verdict == store::Verdict::Divergent);
    CB_CHECK(endless.why.ends_with("ends: original ret, ours never"));
    CB_CHECK(judge(module_of("longer", {0xB9, 0, 0, 0xE2, 0xFE, 0xB8, 0x07, 0})).verdict == store::Verdict::Equivalent);      // mov cx, 0: 65,536 rounds
    CB_CHECK(judge(module_of("longer_wrong", {0xB9, 0, 0, 0xE2, 0xFE, 0xB8, 0x08, 0})).verdict == store::Verdict::Divergent);
});

// A loop over the memory behind a pointer comes to the place of the frame in the data segment, ours a few instructions sooner: a run cut off between the two said
// that ours used its frame through DS (MSACM's 4:0832). A function that does use its frame so, with a long loop after it, is wrong as before; and where the original
// is cut off once more before it could come there, nothing is known.
CB_TEST("verify.isolated16.a_loop_that_comes_to_the_frames_place_later_is_no_difference", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, const Bytes& body) {
        // enter 4, 0 / the body / mov ax, 7 / leave / retf 4
        Bytes code{0xC8, 4, 0, 0};
        code.insert(code.end(), body.begin(), body.end());
        const Bytes leave{0xB8, 7, 0, 0xC9, 0xCA, 4, 0};
        code.insert(code.end(), leave.begin(), leave.end());
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _text\n");
        return file;
    };
    const auto judge = [&](const sfs::path& retail, const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("text", IsolatedTables::Function{4, true});
        options.tables->place["text"] = {4, 0x13A};
        return gate.check(retail, ours.parent_path(), {"text"}, options).at(0);
    };
    // mov bx, from / mov cx, passes / again: mov al, [bx] / inc bx / the nops / loop again
    const auto walk = [](std::uint16_t from, std::uint16_t passes, std::size_t nops) {
        Bytes body{0xBB, static_cast<std::uint8_t>(from), static_cast<std::uint8_t>(from >> 8), 0xB9, static_cast<std::uint8_t>(passes), static_cast<std::uint8_t>(passes >> 8), 0x8A, 0x07, 0x43};
        body.insert(body.end(), nops, 0x90);
        body.insert(body.end(), {0xE2, static_cast<std::uint8_t>(0xFB - nops)});
        return body;
    };
    const sfs::path original = module_of("original", walk(0xEC00, 0x2000, 1));   // (four instructions a pass: 20,000 of them end before the frame's place)
    CB_CHECK(judge(original, original).verdict == store::Verdict::Equivalent);
    CB_CHECK(judge(original, module_of("sooner", walk(0xEC00, 0x2000, 0))).verdict == store::Verdict::Equivalent);
    CB_CHECK(judge(original, module_of("elsewhere", walk(0xEC01, 0x2000, 0))).verdict == store::Verdict::Divergent);
    // mov word ptr [bp-4], 0 / lea bx, [bp-4] / mov al, [bx], and a loop of 40,000 instructions the original has too
    const Bytes long_loop = walk(0x1000, 0x2800, 1);
    const Bytes used{0xC7, 0x46, 0xFC, 0, 0, 0x8D, 0x5E, 0xFC, 0x8A, 0x07};
    Bytes frame = used;
    frame.insert(frame.end(), long_loop.begin(), long_loop.end());
    const Isolated16Answer wrong = judge(module_of("long", long_loop), module_of("frame", frame));
    CB_CHECK(wrong.verdict == store::Verdict::Divergent);
    CB_CHECK(wrong.why.find("uses its frame through DS") != std::string::npos);
    // jmp $: the original never comes there and never ends
    Bytes frame_endless = used;
    frame_endless.insert(frame_endless.end(), {0xEB, 0xFE});
    const Isolated16Answer unknown = judge(module_of("endless", {0xEB, 0xFE}), module_of("frame_endless", frame_endless));
    CB_CHECK(unknown.verdict == store::Verdict::Inconclusive);
    CB_CHECK(unknown.why.starts_with("not judged: cut off"));
});
