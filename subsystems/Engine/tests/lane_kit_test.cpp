// Tests of the lane kit (engine/lane_kit): the lanes' surroundings made from the settings, and the reconstruction path run through them on real
// modules.
//
// The first tests need nothing but the checkout: the kit is made over the settings of the main checkout, its lanes are the ones the reconstruction
// path is told of, and a lane whose tools are not set up on this machine is left out (the tests say so and pass).
//
// `engine.lane_kit.proof` is the product check: with CB_LANE_KIT_PROOF set to a folder and CB_LANE_KIT_MODULES to the modules to run (corpus
// names or paths, separated by ';'), it runs the new Reconstructor with the wired lanes on each module -- the decompiler, WinCompiler, the
// emulators, the judge -- and writes <folder>/<module>.json: {module, seconds, functions: {address: {name, verdict, reason, limits, detail}}},
// the same shape as the recorded <module>.python.json documents. It is slow
// (minutes per module), so it is off unless asked for; CB_STATE should name a folder of its own.
#include "formats/ne.hpp"
#include "engine/lane_kit.hpp"

#include <chrono>
#include <iostream>
#include <set>

#include <nlohmann/json.hpp>

#include "base/tree_config.hpp"
#include "build/own_front.hpp"
#include "build/period_link.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "engine/argument_sizes.hpp"
#include "engine/lane_kit_internal.hpp"
#include "engine/lane_kit_shared.hpp"
#include "engine/lane_registry.hpp"
#include "store/verdicts.hpp"
#include "verify/lanes/image_lane.hpp"

using namespace cb;
using namespace cb::engine;
namespace stdfs = std::filesystem;

namespace {

config::Config kit_main_config() { return cb::testing::config_of_this_tree(); }

}  // namespace

CB_TEST("engine.lane_kit.the_kit_is_made_of_the_settings_and_says_which_lanes_it_has", [] {
    const config::Config config = kit_main_config();
    fs::ScopedTempDir state("cb-lane-kit");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(config);
    verify::reconstruct::Kinds kinds;
    kit.add_lanes(kinds);
    const std::vector<std::string> names = kinds.names();
    // the lanes that can be wired are filed under the corpus's names for them; the Java lane is wired when a host C++ compiler is set up, and says what it needs when not
    // (a machine is one a lane registered: engine/lane_registry.hpp; the rest are the corpus's own kinds)
    register_all_lanes();
    std::set<std::string> machines;
    for (const auto& lane : registered_lanes()) machines.insert(lane->name);
    for (const std::string& name : names)
        CB_CHECK(name == "pe" || name == "ne" || name == "le" || name == "powerpc" || name == "dos" || name == "java" || name == "win64" || machines.contains(name));
    // every lane the registry has is a lane the kit can name, a built-in one among them
    for (const std::string& machine : machines) CB_CHECK(kit.lane_named(machine) != nullptr);
    CB_CHECK(std::find(names.begin(), names.end(), "gb") != names.end());   // (the machines need no tools but CodeBreaker's own)
    CB_CHECK(!LaneKit::java_missing().empty());
    // a lane made again is the same lane: one decompiler, one builder, one knowledge base
    CB_CHECK(kit.win32_lane() == kit.win32_lane());
    CB_CHECK(&kit.knowledge() == &kit.knowledge());
    CB_CHECK(&kit.decompiler() == &kit.decompiler());
});

CB_TEST("engine.lane_kit.the_worker_kinds_are_registered_and_no_launcher_means_this_process_judges", [] {
    jobs::WorkerKinds kinds;
    LaneKit::register_worker_kinds(kinds);
    CB_CHECK(kinds.find("lane-judge") != nullptr);
    CB_CHECK(kinds.find("lane-build") != nullptr);
    CB_CHECK(kinds.find("nonesuch") == nullptr);
    const config::Config config = kit_main_config();
    fs::ScopedTempDir state("cb-lane-kit");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(config);
    const std::vector<std::string> names{"a", "b", "c", "d", "e", "f", "g", "h"};
    const stdfs::path module = "m.dll";
    if (!kit.win32_lane()) throw cb::testing::Skipped("needs the tools of the win32 lane");
    const verify::lanes::Built built;
    // no launcher: the threads of the caller judge, which is what nullopt says; a program with workers disabled is the same
    CB_CHECK(!kit.judge_apart({*kit.win32_lane(), built, names, module}));
    kit.set_worker_launcher(jobs::WorkerLauncher(stdfs::path()));
    CB_CHECK(!kit.judge_apart({*kit.win32_lane(), built, names, module}));
    CB_CHECK(!kit.build_apart("lz32.dll", std::nullopt, true));
    // a lane is found by the name results are filed under
    CB_CHECK(kit.lane_named("nonesuch") == nullptr);
    CB_CHECK(kit.lane_named("pe") == kit.win32_lane());
    CB_CHECK(kit.lane_named("powerpc") == kit.powerpc_lane());
});

namespace {

// The functions of `module`, every `step`th of them, get the verdict from a build handed over that they get where it was made.
void kit_check_handed_over(std::string_view lane, const stdfs::path& module, std::size_t least, std::size_t step) {
    const config::Config config = kit_main_config();
    if (!stdfs::exists(module)) throw cb::testing::Skipped("needs " + fs::to_text(module));
    fs::ScopedTempDir state("cb-lane-kit");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit maker(config), judge(config);
    const auto makes = maker.lane_named(lane), judges = judge.lane_named(lane);
    if (!makes || !judges) throw cb::testing::Skipped("needs the lane's tools");
    const auto prepared = makes->prepare(module, state.path() / "work");
    const verify::lanes::Built made = [&] {
        try {
            return makes->build(*prepared, module, state.path() / "work");
        } catch (const UsageError& e) {   // (a tool this machine lacks)
            if (std::string_view(e.what()).find("is not set up") == std::string_view::npos) throw;
            throw cb::testing::Skipped(std::string("needs the lane's tools: ") + e.what());
        }
    }();
    CB_CHECK(!made.handed.empty());
    const verify::lanes::Built opened = judges->reopen(made.handed, module);
    CB_CHECK(std::set<std::string>(opened.items.begin(), opened.items.end()) == std::set<std::string>(made.items.begin(), made.items.end()));
    CB_CHECK(made.items.size() >= least);
    for (std::size_t i = 0; i < made.items.size(); i += step) {
        const store::Judgement here = made.judge(made.items[i]), there = opened.judge(made.items[i]);
        CB_CHECK(here.verdict == there.verdict && here.reason == there.reason && here.limits == there.limits && here.detail == there.detail);
    }
}

}  // namespace

CB_TEST("engine.lane_kit.a_32_bit_build_handed_over_is_judged_as_where_it_was_made", [] { kit_check_handed_over("pe", "C:/Windows/SysWOW64/version.dll", 50, 6); });
CB_TEST("engine.lane_kit.a_64_bit_build_handed_over_is_judged_as_where_it_was_made", [] {
    // (a 32-bit program is shown the 32-bit files under System32's name, and the 64-bit ones as Sysnative)
    const stdfs::path native = "C:/Windows/Sysnative/version.dll";
    kit_check_handed_over("win64", stdfs::exists(native) ? native : stdfs::path("C:/Windows/System32/version.dll"), 20, 4);
});
CB_TEST("engine.lane_kit.a_16_bit_build_handed_over_is_judged_as_where_it_was_made", [] {
    kit_check_handed_over("ne", testing::data_path("formats/testdata/lzexpand.dll"), 10, 1);
});
CB_TEST("engine.lane_kit.a_driver_handed_over_is_judged_as_where_it_was_made", [] {
    kit_check_handed_over("le", testing::data_path("formats/testdata/bios.vxd"), 6, 1);
});

CB_TEST("engine.lane_kit.a_console_program_handed_over_is_judged_as_where_it_was_made", [] {
    fs::ScopedTempDir dir("cb-lane-kit-gb");
    Bytes rom(0x8000, 0);
    rom[0x100] = 0xC3, rom[0x101] = 0x50, rom[0x102] = 0x01;   // jp 0150h
    rom[0x150] = 0x3C, rom[0x151] = 0xC9;                      // inc a; ret
    fs::write_file(dir.path() / "x.gb", rom);
    kit_check_handed_over("gb", dir.path() / "x.gb", 1, 1);
});

CB_TEST("engine.lane_kit.an_import_by_name_has_the_size_its_module_says", [] {
    const config::Config config = kit_main_config();
    fs::ScopedTempDir state("cb-lane-kit");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    if (const std::optional<stdfs::path> corpus = config.path("corpus"); !corpus || !stdfs::is_directory(*corpus)) throw cb::testing::Skipped("needs the corpus");
    LaneKit kit(config);
    ArgumentSizes sizes(kit.corpus(), kit.knowledge());
    // SUWIN imports these by name: (name, handle) and (name, handle, size, buffer)
    CB_CHECK_EQ(sizes.win16_bytes("VERX.GETFILEVERSIONINFOSIZE").value_or(99), 8u);
    CB_CHECK_EQ(sizes.win16_bytes("VERX.GetFileVersionInfo").value_or(99), 16u);
    CB_CHECK(!sizes.win16_bytes("VERX.NONESUCH").has_value());
});

// What a function removes in the caller's own Windows: a module made for Windows 1 or 2 is not told what later ones do; one made for 3.0 or later is told
// what it always was.
CB_TEST("engine.lane_kit.an_old_module_has_the_sizes_of_its_own_windows", [] {
    const config::Config config = kit_main_config();
    fs::ScopedTempDir state("cb-lane-kit");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(config);
    ArgumentSizes sizes(kit.corpus(), kit.knowledge());
    constexpr std::uint32_t kWith = 10;
    const Bytes module = fs::read_file(testing::data_path("formats/testdata/lzexpand.dll"));
    const formats::ne::Module lz = formats::ne::Module::open(module);
    const std::vector<formats::ne::Entry> entries = lz.entries();
    const auto entry = std::ranges::find_if(entries, [](const formats::ne::Entry& e) { return e.ordinal == 1; });
    CB_CHECK(entry != entries.end());
    if (entry == entries.end()) return;
    const std::size_t at = lz.segments()[entry->segment - 1u].file_offset + entry->offset, header = module[0x3C] | module[0x3D] << 8;
    Bytes old = module;
    old[header + 2] = 4;   // (the linker's version)
    const Bytes code{0xB8, 0, 0, 0xCA, kWith, 0};   // mov ax, 0 / retf 10
    std::copy(code.begin(), code.end(), old.begin() + static_cast<std::ptrdiff_t>(at));
    const auto put = [&](const char* folder, const char* name, const Bytes& bytes) {
        const std::filesystem::path file = state.path() / folder / name;
        fs::write_file(file, bytes);
        return file;
    };
    const std::filesystem::path beside = put("beside", "caller.exe", old), alone = put("alone", "caller.exe", old), later = put("later", "caller.exe", module);
    put("beside", "lzexpand.dll", old);
    put("later", "lzexpand.dll", old);
    CB_CHECK(sizes.before_windows3(beside) && !sizes.before_windows3(later));
    CB_CHECK_EQ(sizes.win16_bytes_for(beside, "LZEXPAND.@1").value_or(99), kWith);
    CB_CHECK(!sizes.win16_bytes_for(alone, "KERNEL.@1").has_value());
    // mov cl, 1 / jmp on / pop bx / pop dx / push 5 / push dx / push bx / jb (the second) / retf 12 / retf 14: it puts a word of its own below its return
    // address and goes two ways, so its return does not say what its caller pushed. What only saves a register first (push si / pop si / retf 10) says it
    Bytes moves = old, saves = old;
    const Bytes moving{0xB1, 1, 0xEB, 0, 0x5B, 0x5A, 0x6A, 5, 0x52, 0x53, 0x72, 3, 0xCA, 12, 0, 0xCA, 14, 0}, saving{0x56, 0x5E, 0xCA, kWith, 0};
    std::copy(moving.begin(), moving.end(), moves.begin() + static_cast<std::ptrdiff_t>(at));
    std::copy(saving.begin(), saving.end(), saves.begin() + static_cast<std::ptrdiff_t>(at));
    const std::filesystem::path moved = put("moves", "caller.exe", old), saved = put("saves", "caller.exe", old);
    put("moves", "lzexpand.dll", moves);
    put("saves", "lzexpand.dll", saves);
    CB_CHECK(!sizes.win16_bytes_for(moved, "LZEXPAND.@1").has_value());
    CB_CHECK_EQ(sizes.win16_bytes_for(saved, "LZEXPAND.@1").value_or(99), kWith);
    CB_CHECK(sizes.win16_bytes("KERNEL.@1").has_value());
    for (const char* api : {"LZEXPAND.@1", "KERNEL.@1", "KERNEL.@15", "KERNEL.@85", "KERNEL.@87", "USER.@1", "GDI.@29", "VERX.GETFILEVERSIONINFO"}) CB_CHECK(sizes.win16_bytes_for(later, api) == sizes.win16_bytes(api));
});

// A module the corpus has not got, by its folder: the size of an export by name and by number, read from its code.
// The gate compares DX of an export that the SDK gives four bytes, whatever size the decompiler told.
CB_TEST("engine.lane_kit.an_export_declared_as_four_bytes_is_judged_as_such", [] {
    struct Sdk final : decompile::describe::Knowledge {
        std::optional<decompile::describe::Declared> declared16(std::string_view name) override {
            decompile::describe::Declared d;
            if (name == "first" || name == "inner" || name == "told" || name == "_llseek") d.returns = "LONG";
            else if (name == "second") d.returns = "int";
            else if (name == "third") d.returns = "void NEAR *";
            else return std::nullopt;
            return d;
        }
        std::optional<std::string> export_name(std::string_view module, std::uint32_t ordinal) override {
            return module == "KERNEL" && ordinal == 84 ? std::optional<std::string>("_llseek") : std::nullopt;
        }
    } sdk;
    const formats::ne::Module m = formats::ne::Module::open_file(testing::data_path("formats/testdata/lzexpand.dll"));
    std::vector<formats::ne::Entry> out;
    for (const formats::ne::Entry& e : m.entries())
        if (e.kind != formats::ne::Entry::Kind::Unused && (e.flags & 1)) out.push_back(e);
    CB_CHECK(out.size() >= 3);
    verify::gate16::IsolatedTables tables;
    tables.wide = {"told"};
    tables.place["told"] = {out[0].segment, out[0].offset};
    const auto place = [&](const std::string& name, const formats::ne::Entry& e, std::uint32_t further) { tables.place[name] = {e.segment, e.offset + further}; };
    place("first", out[0], 0);
    place("second", out[1], 0);
    place("third", out[2], 0);
    place("inner", out[0], 1);   // (no export, whatever its name)
    engine::kit_detail::add_declared_wide16(tables, m, sdk);
    CB_CHECK(tables.wide == (std::vector<std::string>{"told"}));
    CB_CHECK(tables.declared_wide == (std::vector<std::string>{"first"}));
    CB_CHECK(tables.wide_imports == (std::vector<std::string>{"KERNEL.@84"}));
});

CB_TEST("engine.lane_kit.an_import_has_the_size_the_module_beside_says", [] {
    const config::Config config = kit_main_config();
    fs::ScopedTempDir state("cb-lane-kit");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    fs::write_text(state.path() / "t.c", "int __stdcall three(int a, int b, int c) { return a * b + c; }\nint __stdcall one(int a) { return a + 1; }\n");
    const auto compiled = build::own_front::compile_as_cl(build::Processor::i386, {"/c", "/NF", "/Zl", "/Ox", "/Gz", "t.c"}, state.path());
    CB_CHECK_EQ(std::to_string(compiled.exit_code) + compiled.out, "0t.c\n");
    const auto linked = build::period_link::link({"option", "quiet", "format", "windows", "nt", "dll", "option", "nodefaultlibs", "option", "start='_one@4'", "name", "Beside1.dll", "file", "t.obj",
                                              "export", "Three.21='_three@12'", "export", "One.22='_one@4'"}, state.path());
    CB_CHECK_EQ(linked.out + linked.err, "");
    LaneKit kit(config);
    ArgumentSizes sizes(kit.corpus(), kit.knowledge());
    CB_CHECK_EQ(sizes.argc_in(state.path(), "BESIDE1.dll", "Three").value_or(99), 3);
    CB_CHECK_EQ(sizes.argc_in(state.path(), "beside1", "#22").value_or(99), 1);
    CB_CHECK(!sizes.argc_in(state.path(), "BESIDE1", "#23").has_value());
    CB_CHECK(!sizes.argc_in(state.path(), "beside2.dll", "Three").has_value());
    CB_CHECK(!sizes.argc_in(state.path() / "none", "BESIDE1", "Three").has_value());
});

CB_TEST("engine.lane_kit.proof", [] {
    // (slow: asked for by name)
    const std::optional<std::string> out = cb::testing::opt_in("CB_LANE_KIT_PROOF", "the file the proof writes");
    const std::optional<std::string> modules = cb::testing::opt_in("CB_LANE_KIT_MODULES", "the modules to prove");
    const config::Config config = cb::testing::config_of_this_tree();
    LaneKit kit(config);
    // CB_LANE_KIT_WORKERS: the functions are judged in worker processes (cb_lane_worker.exe, beside the tests)
    if (const auto workers = env::get("CB_LANE_KIT_WORKERS"); workers && !workers->empty() && *workers != "0")
        kit.set_worker_launcher(jobs::WorkerLauncher(jobs::WorkerLauncher::for_this_program().exe().parent_path() / "cb_lane_worker.exe"));
    verify::reconstruct::Kinds kinds;
    kit.add_lanes(kinds);
    store::FunctionStore store(config.state("functions.sqlite"), config.state("db"));
    verify::reconstruct::Services services = kit.reconstruct_services(kinds, store);
    services.log = [](std::string_view line) { std::cout << line << "\n"; };
    const verify::reconstruct::Reconstructor reconstructor(std::move(services));
    fs::make_dirs(fs::from_text(*out));
    for (const std::string_view name : text::split(*modules, ';')) {
        if (name.empty()) continue;
        const stdfs::path path = kit.corpus().resolve(name);
        const auto started = std::chrono::steady_clock::now();
        const verify::reconstruct::Outcome done = reconstructor.run(path);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        nlohmann::ordered_json doc;
        doc["module"] = fs::to_text(path.filename());
        doc["seconds"] = seconds;
        nlohmann::ordered_json functions = nlohmann::ordered_json::object();
        for (const auto& [addr, best] : store.judged(done.sha, done.profile, verify::reconstruct::kSource)) {
            nlohmann::ordered_json row;
            row["name"] = best.name.value_or("");
            row["verdict"] = best.verdict.value_or("");
            row["reason"] = best.reason;
            row["limits"] = best.limits;
            row["detail"] = best.detail;
            functions[addr] = std::move(row);
        }
        doc["functions"] = std::move(functions);
        fs::write_text(fs::from_text(*out) / (fs::to_text(path.filename()) + ".json"), doc.dump(1));
        std::cout << done.line() << "\n";
        // against the recorded document of the same module (testdata/lane_kit/<module>.python.json): the same verdict, reason and limits of every function.
        // Not compared: the coverage figure (the two draw their guessed inputs differently), and for a driver the number of paths (the recorded run wrote the driver back
        // with another writer, so it explored other instructions).
        const stdfs::path golden = testing::data_path("engine/testdata/lane_kit/" + fs::to_text(path.filename()) + ".python.json");
        if (!stdfs::exists(golden)) continue;
        const nlohmann::ordered_json want = json::load(golden);
        const bool driver = path.extension() == ".vxd";
        const auto normal = [&](std::string limits) {
            std::vector<std::string> kept;
            for (const std::string_view limit : text::split(limits, ',')) {
                if (limit.starts_with("coverage=") || limit.empty() || (driver && limit.starts_with("paths="))) continue;
                kept.emplace_back(limit);
            }
            std::ranges::sort(kept);
            return text::join(kept, ",");
        };
        std::size_t same = 0;
        for (const auto& [addr, row] : want.at("functions").items()) {
            const auto got = doc.at("functions").find(addr);
            const bool alike = got != doc.at("functions").end() && (*got)["verdict"] == row["verdict"] && (*got)["reason"].get<std::string>() == row["reason"].get<std::string>() &&
                               normal((*got)["limits"].get<std::string>()) == normal(row["limits"].is_null() ? std::string() : row["limits"].get<std::string>());
            if (alike) ++same;
            else std::cout << "  differs from the recorded: " << addr << " " << row["name"].get<std::string>() << "\n";
        }
        std::cout << "  " << same << " of " << want.at("functions").size() << " functions as recorded\n";
        CB_CHECK_EQ(same, want.at("functions").size());
    }
});

// The module builder over the kit's services: `engine.lane_kit.module_build` with CB_LANE_KIT_BUILD naming the modules (';' separated) builds each whole
// and prints its report -- the product check of the builder's wiring (slow, so off unless asked for; CB_STATE should name a folder of its own).
CB_TEST("engine.lane_kit.module_build", [] {
    const std::optional<std::string> modules = cb::testing::opt_in("CB_LANE_KIT_BUILD", "the modules to build, separated by ';'");
    const config::Config config = cb::testing::config_of_this_tree();
    LaneKit kit(config);
    const build::module::ModuleBuilder builder(kit.module_services());
    for (const std::string_view name : text::split(*modules, ';')) {
        if (name.empty()) continue;
        build::module::BuildOptions options;
        options.outdir = config.state("lane_kit_build") / std::string(name);
        const auto started = std::chrono::steady_clock::now();
        const build::module::Built b = builder.build(name, options);
        std::cout << b.report() << "\n(" << std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() << "s)\n";
        CB_CHECK(b.linked());
    }
});

CB_TEST("engine.lane_kit.the_host_hook_lets_a_program_be_the_host_of_the_workers", [] {
    // a program not started as a worker goes on (-1) and is a host from then on; one started as a worker answers with its own exit code (an unknown kind: 2)
    char program[] = "codebreaker", flag[] = "--cb-worker", kind[] = "no-such-kind";
    char* plain[] = {program};
    CB_CHECK(!hosting_workers());
    CB_CHECK_EQ(host_main_hook(1, plain), -1);
    CB_CHECK(hosting_workers());
    char* worker[] = {program, flag, kind};
    CB_CHECK_EQ(host_main_hook(3, worker), jobs::kWorkerUnknownKind);
});

// ---- what the machine lanes share (engine/lane_kit_shared.hpp) ----

CB_TEST("engine.lane_kit.shared.fill_byte_seeds_small_numbers_on_odd_seeds", [] {
    // the formula every machine lane had its own copy of: odd seeds give nibbles, even ones whole bytes
    CB_CHECK_EQ(int(lane_kit::fill_byte(0, 1)), 13 & 0x0F);
    CB_CHECK_EQ(int(lane_kit::fill_byte(5, 1)), ((5 * 7 + 13) ^ (5 >> 3)) & 0x0F);
    CB_CHECK_EQ(int(lane_kit::fill_byte(100, 2)), ((100 * 7 + 26) ^ (100 >> 3)) & 0xFF);
    for (std::uint64_t i = 0; i < 64; ++i) CB_CHECK(lane_kit::fill_byte(i, 3) <= 0x0F);
});

CB_TEST("engine.lane_kit.shared.at_reads_a_state_and_gives_zero_for_what_it_lacks", [] {
    const verify::lanes::State state = {{"a", 7}, {"fill", -2}};
    CB_CHECK_EQ(lane_kit::at(state, "a"), 7);
    CB_CHECK_EQ(lane_kit::at(state, "fill"), -2);
    CB_CHECK_EQ(lane_kit::at(state, "x"), 0);
    CB_CHECK_EQ(lane_kit::at(state, std::string("a") + "") , 7);
});

CB_TEST("engine.lane_kit.shared.load_cache_is_bounded_and_keyed_by_stamp", [] {
    lane_kit::LoadCache<int> cache(3);
    CB_CHECK(!cache.find("a"));
    cache.put("a", std::make_shared<const int>(1), "s1");
    CB_CHECK(cache.find("a", "s1"));
    CB_CHECK_EQ(*cache.find("a", "s1"), 1);
    CB_CHECK(!cache.find("a", "s2"));   // the file changed: not that program
    cache.put("a", std::make_shared<const int>(2), "s2");   // replaced, not added
    CB_CHECK_EQ(cache.size(), std::size_t(1));
    CB_CHECK_EQ(*cache.find("a", "s2"), 2);
    // a long sweep of different files keeps no more than the bound
    for (int i = 0; i < 100; ++i) cache.put("file" + std::to_string(i), std::make_shared<const int>(i));
    CB_CHECK_EQ(cache.size(), std::size_t(3));
    CB_CHECK_EQ(*cache.find("file99"), 99);
    // a program that was dropped is simply loaded again by the caller
    CB_CHECK(!cache.find("file0"));
});

CB_TEST("engine.lane_kit.shared.a_log_past_the_cap_ends_with_its_marker", [] {
    std::vector<std::string> log;
    for (std::size_t i = 0; i < verify::lanes::kLogCap; ++i) CB_CHECK(lane_kit::add_line(log, "line"));
    CB_CHECK_EQ(log.size(), verify::lanes::kLogCap);
    CB_CHECK(lane_kit::has_room(log));   // exactly the cap: nothing was dropped
    CB_CHECK(!lane_kit::add_line(log, "one more"));
    CB_CHECK_EQ(log.size(), verify::lanes::kLogCap + 1);
    CB_CHECK_EQ(log.back(), std::string(verify::lanes::kCallsCappedLine));
    CB_CHECK(!lane_kit::has_room(log));
    CB_CHECK(!lane_kit::add_line(log, "and another"));
    CB_CHECK_EQ(log.size(), verify::lanes::kLogCap + 1);   // the marker is there once
    std::vector<std::string> changes(verify::lanes::kLogCap, "x");
    CB_CHECK(!lane_kit::add_change(changes, "y"));
    CB_CHECK_EQ(changes.back(), std::string(verify::lanes::kWritesCappedLine));
});

CB_TEST("engine.lane_kit.shared.the_changes_of_a_run_are_every_byte_that_differs", [] {
    // against the plain way, a byte at a time, on memories with changes at the ends, at block edges and at random
    std::uint32_t random = 12345;
    const auto line = [](std::size_t i, std::uint8_t v) { return std::format("{:x}={:02x}", i, v); };
    for (const std::size_t size : {std::size_t(0), std::size_t(1), std::size_t(4095), std::size_t(4096), std::size_t(4097), std::size_t(20000)})
        for (const std::size_t count : {std::size_t(0), std::size_t(1), std::size_t(7), std::size_t(300), std::size_t(20000)}) {
            Bytes before(size), after;
            for (std::size_t i = 0; i < size; ++i) before[i] = static_cast<std::uint8_t>(i * 31);
            after = before;
            if (size != 0 && count != 0) {
                after.front() ^= 1;
                after.back() ^= 2;
                if (size > 4096) after[4095] ^= 4, after[4096] ^= 8;
                for (std::size_t k = 0; k < count; ++k) after[(random = random * 1664525 + 1013904223) % size] ^= static_cast<std::uint8_t>(random >> 24);
            }
            std::vector<std::string> plain, quick;
            for (std::size_t i = 0; i < size && lane_kit::has_room(plain); ++i)
                if (before[i] != after[i]) lane_kit::add_change(plain, line(i, after[i]));
            lane_kit::add_changes(quick, before, after, line);
            CB_CHECK(plain == quick);
        }
});

CB_TEST("engine.lane_kit.shared.detect_parts_are_the_inputs_of_a_detector", [] {
    const Bytes file = {1, 2, 3, 4, 5, 6};
    formats::detect::DetectInput in;
    in.file = file;
    in.head = ByteView(file).first(3);
    in.size = file.size();
    in.name = "x.rom";
    const auto [f, head, h4, size, name] = lane_kit::detect_parts(in);
    CB_CHECK_EQ(f.size(), std::size_t(6));
    CB_CHECK_EQ(head.size(), std::size_t(3));
    CB_CHECK_EQ(h4.size(), std::size_t(3));   // the first four bytes of a head of three
    CB_CHECK_EQ(size, std::uint64_t(6));
    CB_CHECK_EQ(std::string(name), std::string("x.rom"));
});

namespace {

// A lane whose runs show `lines` lines of hardware accesses (and as many of memory changes), the same on both sides.
verify::lanes::ImageLane capped_lane(std::size_t accesses, std::size_t changes) {
    verify::lanes::ImageLaneSpec spec;
    spec.kind = "toy";
    spec.states = {{{"a", 1}}};
    spec.effects = [accesses, changes](const stdfs::path&, std::uint32_t, const verify::lanes::State&) {
        std::vector<std::string> io, changed;
        for (std::size_t i = 0; i < accesses; ++i) lane_kit::add_line(io, "r 1 2");
        for (std::size_t i = 0; i < changes; ++i) lane_kit::add_change(changed, "0001=02");
        return verify::lanes::Effects{verify::lanes::Effect(std::move(changed)), verify::lanes::Effect(std::move(io))};
    };
    spec.what = {"memory changes", "hardware accesses"};
    spec.start = [](const verify::lanes::State&) { return std::string("from a=1"); };
    spec.writer = [](const stdfs::path&, const stdfs::path&) { return verify::lanes::Written{}; };
    return verify::lanes::ImageLane(std::move(spec));
}

}  // namespace

CB_TEST("engine.lane_kit.shared.a_match_that_hit_the_log_cap_is_weak_not_verified", [] {
    using store::Class;
    const verify::lanes::ImageLane under = capped_lane(verify::lanes::kLogCap, verify::lanes::kLogCap);
    const store::Judgement fits = under.judge_function(false, "a", "b", 0);
    CB_CHECK(fits.verdict == store::Verdict::Equivalent);
    CB_CHECK(fits.limits.empty());   // exactly the cap is not past it
    CB_CHECK(fits.classify().cls == Class::Verified);

    const verify::lanes::ImageLane calls = capped_lane(verify::lanes::kLogCap + 1, 0);
    const store::Judgement past_calls = calls.judge_function(false, "a", "b", 0);
    CB_CHECK(past_calls.verdict == store::Verdict::Equivalent);
    CB_CHECK_EQ(past_calls.limits_joined(), std::string("calls-capped"));
    CB_CHECK(past_calls.classify().cls == Class::Weak);
    CB_CHECK(past_calls.classify().reasons.contains(store::WeakLimit::CallsCapped));

    const verify::lanes::ImageLane writes = capped_lane(0, verify::lanes::kLogCap + 5);
    const store::Judgement past_writes = writes.judge_function(false, "a", "b", 0);
    CB_CHECK_EQ(past_writes.limits_joined(), std::string("writes-capped"));
    CB_CHECK(past_writes.classify().cls == Class::Weak);

    // the program that is the original byte for byte is not run at all: still verified
    CB_CHECK(under.judge_function(true, "a", "b", 0).classify().cls == Class::Verified);
});
