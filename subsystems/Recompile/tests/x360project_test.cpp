#include "recompile/x360project.hpp"

#include <chrono>
#include <map>

#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

using namespace cb;
using namespace cb::recompile::x360project;
namespace stdfs = std::filesystem;

namespace {

bool has(std::string_view haystack, std::string_view needle) { return haystack.find(needle) != std::string_view::npos; }

// The one recompiler stood in for in-process: it writes the module's program into the folder it is given (two functions, one code
// file) and says two instructions are unimplemented. What it does is plain data a test changes.
struct Fake {
    fs::ScopedTempDir dir{"cbx360"};
    Recompiler rc;
    std::vector<std::string> suffixes;                  // the suffix of each module it wrote
    std::map<std::string, std::string> files = {        // what it writes
        {"ppc_func_mapping.cpp", "{ 0x82000000, a },\r\n{ 0x82000010, b },\r\n"},
        {"ppc_recomp.0.cpp", "// code\r\n"}};
    std::string printed = "unimplemented bctr\r\nunimplemented sc\r\n";
    int exit_code = 0;                                  // not 0: it fails, saying what it printed
    std::string refuse;                                 // a module of this file name is refused

    Fake() {
        rc.write_program = [this](const stdfs::path& basic, const stdfs::path& tables, const stdfs::path& out, const std::string& suffix) {
            suffixes.push_back(suffix);
            if (!stdfs::exists(tables)) throw IoError(tables, 2, "no switch tables");
            if (!refuse.empty() && basic.filename() == refuse) throw ToolError("recompile", 4, "", "the instruction translator declines a word");
            if (exit_code != 0) throw ToolError("recompile", static_cast<std::uint32_t>(exit_code), printed, printed);
            for (const auto& [name, text] : files) fs::write_text(out / name, text);
            return printed;
        };
        rc.visual_studio = "C:/VS/Community";
        rc.runtime = "C:/runtime";
        rc.codebreaker = "C:/cb";
        rc.write_basic = [](const stdfs::path& xex, const stdfs::path& out) { fs::write_file(out, fs::read_file(xex)); };
        rc.module_image = [](const stdfs::path& xex) {
            cb::formats::x360image::ModuleImage m;
            const std::string image = "IMAGE of " + fs::read_text(xex);
            m.image.assign(image.begin(), image.end());
            m.header = {'X', 'E', 'X', '2'};
            m.image_base = 0x82000000;
            m.image_size = static_cast<std::uint32_t>(image.size());
            m.entry_point = 0x82000100;
            m.title_id = 0x58410877;
            m.imports.push_back({"xboxkrnl.exe", 410, 0x82000200, 0x82000300});
            m.exports[1] = 0x82000400;
            return m;
        };
        rc.write_switch_tables = [](const stdfs::path& file, const stdfs::path&, const std::optional<std::string>& analysed) {
            fs::write_text(file, analysed ? "[analysed]\n" : "[finder]\n");
            return Recompiler::SwitchTables{5, analysed ? 2u : 0u};
        };
        rc.make_config = [](const stdfs::path&, std::string_view out_dir, std::string_view tables, std::string_view file_path) {
            return "out = \"" + std::string(out_dir) + "\"\ntables = \"" + std::string(tables) + "\"\nfile = \"" + std::string(file_path) + "\"\n";
        };
        rc.savegprlr_14_address = [](const stdfs::path&) { return 0x82ABCDEFu; };
    }
    stdfs::path xex() {
        const stdfs::path p = dir.path() / "Pac-Man C.E.xex";
        fs::write_text(p, "XEX2 fake");
        return p;
    }
};

}  // namespace

CB_TEST("recompile.x360project.names", [] {
    CB_CHECK_EQ(default_name("C:/games/Pac-Man C.E.xex"), "pac_man_c_e");
    CB_CHECK_EQ(default_name("default.xex"), "default");
    CB_CHECK_EQ(default_name(""), "title");
    CB_CHECK_EQ(target_name("Pac-Man C.E."), "Pac_Man_C_E");
    CB_CHECK_EQ(target_name("pac_man_c_e"), "pac_man_c_e");
    CB_CHECK_EQ(target_name("--a--b--"), "a_b");
    CB_CHECK_EQ(target_name("default"), "title");
    CB_CHECK_EQ(target_name(""), "title");
    CB_CHECK_EQ(target_name("!!!"), "title");
});

CB_TEST("recompile.x360project.sync_rewrites_only_what_changed", [] {
    fs::ScopedTempDir dir{"cbsync"};
    const stdfs::path src = dir.path() / "src", dst = dir.path() / "dst";
    fs::write_text(src / "same.cpp", "same");
    fs::write_text(src / "changed.cpp", "new");
    fs::write_text(src / "added.cpp", "added");
    fs::write_text(dst / "same.cpp", "same");
    fs::write_text(dst / "changed.cpp", "old");
    fs::write_text(dst / "stale.cpp", "stale");
    const auto old_time = stdfs::file_time_type::clock::now() - std::chrono::hours(48);
    cb::fs::set_last_write_time(dst / "same.cpp", old_time);
    sync_folder(src, dst);
    CB_CHECK_EQ(fs::read_text(dst / "changed.cpp"), "new");
    CB_CHECK_EQ(fs::read_text(dst / "added.cpp"), "added");
    CB_CHECK(!stdfs::exists(dst / "stale.cpp"));
    CB_CHECK(cb::fs::last_write_time(dst / "same.cpp") == old_time);   // not rewritten: a rebuild does not recompile it
    // into a folder that is not there yet
    sync_folder(src, dir.path() / "made");
    CB_CHECK(stdfs::exists(dir.path() / "made" / "same.cpp"));
});

CB_TEST("recompile.x360project.scaffold_writes_the_project", [] {
    Fake fake;
    const stdfs::path title = fake.dir.path() / "title files";
    fs::write_text(title / "media" / "a.bin", "a");
    fs::write_text(title / "readme.txt", "hello");
    fs::write_text(title / "DEFAULT.XEX", "must not replace the basic one");
    const stdfs::path out = fake.dir.path() / "project";
    const ScaffoldInfo info = scaffold(fake.rc, fake.xex(), out, {}, title);
    CB_CHECK_EQ(info.name, "pac_man_c_e");
    CB_CHECK(info.dir == out);
    CB_CHECK_EQ(info.functions, 2u);
    CB_CHECK_EQ(info.switches, 5u);          // the finder's
    CB_CHECK_EQ(info.unimplemented, 2u);
    CB_CHECK(fake.suffixes == std::vector<std::string>{""});   // the title, with no suffix

    const stdfs::path src = out / "src";
    CB_CHECK_EQ(fs::read_text(src / "default.xex"), "XEX2 fake");
    CB_CHECK_EQ(fs::read_text(src / "switch_tables.toml"), "[finder]\n");     // the finder's alone
    // the configuration `xenon-recompile` reads to write it again
    CB_CHECK_EQ(fs::read_text(src / "pac_man_c_e.toml"), "out = \"ppc\"\ntables = \"switch_tables.toml\"\nfile = \"default.xex\"\n");
    CB_CHECK(stdfs::exists(src / "ppc" / "ppc_func_mapping.cpp"));
    CB_CHECK(stdfs::exists(src / "ppc" / "ppc_recomp.0.cpp"));
    CB_CHECK(!stdfs::exists(src / "ppc.new"));
    CB_CHECK(has(fs::read_text(out / "reports" / "recompile.log"), "unimplemented bctr"));

    const std::string info_cpp = fs::read_text(src / "module_info.cpp");
    CB_CHECK(has(info_cpp, "    0x82ABCDEF, // __savegprlr_14\n    nullptr,\n    nullptr,\n    &kImage,\n};"));
    // the image is part of the program: its bytes compiled in from beside module_info.cpp, its tables written out
    CB_CHECK_EQ(fs::read_text(src / "image.bin"), "IMAGE of XEX2 fake");
    CB_CHECK_EQ(fs::read_text(src / "header.bin"), "XEX2");
    CB_CHECK(has(info_cpp, "#embed \"image.bin\"\n"));
    CB_CHECK(has(info_cpp, "#embed \"header.bin\"\n"));
    CB_CHECK(has(info_cpp, "static const xex::ImageImport kImports[] = {\n    { \"xboxkrnl.exe\", 410, 0x82000200, 0x82000300 },\n};\n"));
    CB_CHECK(has(info_cpp, "static const xex::ImageExport kExports[] = {\n    { 1, 0x82000400 },\n};\n"));
    CB_CHECK(has(info_cpp, "    .imageBase = 0x82000000,\n    .imageSize = 0x12,\n    .entryPoint = 0x82000100,\n"));
    CB_CHECK(has(info_cpp, "    .titleId = 0x58410877,\n"));
    CB_CHECK(has(info_cpp, "    .imports = kImports,\n    .importCount = 1,\n    .exports = kExports,\n    .exportCount = 1,\n"));
    CB_CHECK(has(info_cpp, "extern const modules::RecompiledModule g_titleModule = {\n    \"default.xex\","));
    CB_CHECK_EQ(fs::read_text(out / "CMakeLists.txt"),
                "# Written by CodeBreaker (cb/recompile/x360project.cpp).\ncmake_minimum_required(VERSION 3.20)\nproject(pac_man_c_e CXX)\n"
                "set(X360_RUNTIME_DIR \"C:/runtime\")\nset(X360_CODEBREAKER \"C:/cb\")\n"
                "if (NOT EXISTS \"${X360_RUNTIME_DIR}/x360.cmake\")\n"
                "    message(FATAL_ERROR \"This game needs the Xbox 360 runtime to build, and it is not at \\\"${X360_RUNTIME_DIR}\\\". "
                "Set xbox360_runtime in CodeBreaker's settings to the folder with x360.cmake, then convert the game again.\")\n"
                "endif()\ninclude(\"${X360_RUNTIME_DIR}/x360.cmake\")\n"
                "# The runtime contract (docs/xbox360/runtime.md): a runtime states its version in x360.cmake; one that states none is version 1.\n"
                "if (NOT DEFINED X360_CONTRACT)\n    set(X360_CONTRACT 1)\nendif()\n"
                "if (NOT X360_CONTRACT EQUAL 3)\n"
                "    message(FATAL_ERROR \"The Xbox 360 runtime at \\\"${X360_RUNTIME_DIR}\\\" follows contract version ${X360_CONTRACT}, and this game "
                "was converted for version 3. Set xbox360_runtime to a runtime for version 3, or convert the game again with a CodeBreaker that "
                "matches the runtime.\")\n"
                "endif()\n"
                "x360_title(pac_man_c_e \"${CMAKE_CURRENT_SOURCE_DIR}/src/ppc\" \"${CMAKE_CURRENT_SOURCE_DIR}/src/module_info.cpp\")\n");
    const std::string build_bat = fs::read_text(out / "Build-pac_man_c_e.bat");
    CB_CHECK(has(build_bat, "rem Builds pac_man_c_e with clang-cl and Ninja (written by CodeBreaker). Run: build\\pac_man_c_e.exe assets\r\n"));
    CB_CHECK(has(build_bat, "set \"VS=C:\\VS\\Community\"\r\n"));
    CB_CHECK(has(build_bat, "call \"%VS%\\VC\\Auxiliary\\Build\\vcvars64.bat\" >nul 2>&1 || goto failed\r\n"));
    CB_CHECK(has(build_bat, "set \"LLVM=%VS%\\VC\\Tools\\Llvm\\x64\\bin\"\r\n"));
    CB_CHECK(has(build_bat, "if defined CB_BUILD_JOBS set \"JOBS=-j %CB_BUILD_JOBS%\""));
    CB_CHECK(has(build_bat, "cmake --build build %JOBS% || goto failed"));
    CB_CHECK(has(build_bat, "echo Built: build\\pac_man_c_e.exe. It is ready to run"));   // (a double click: how it ended is said, and the window waits)
    CB_CHECK(has(build_bat, "echo NOT BUILT: pac_man_c_e is not ready to run."));
    CB_CHECK(has(fs::read_text(out / "Play-pac_man_c_e.bat"), "pac_man_c_e has not been built yet: run Build-pac_man_c_e.bat first."));
    CB_CHECK(has(fs::read_text(out / "Play-pac_man_c_e.bat"), "start \"\" \"%~dp0build\\pac_man_c_e.exe\" \"%~dp0assets\"\r\n"));

    // the title folder: its files (a folder too) and no XEX, and no module image files beside the program
    CB_CHECK_EQ(fs::read_text(out / "assets" / "media" / "a.bin"), "a");
    CB_CHECK_EQ(fs::read_text(out / "assets" / "readme.txt"), "hello");
    CB_CHECK(!stdfs::exists(out / "assets" / "default.xex"));
    CB_CHECK(!stdfs::exists(out / "assets" / "DEFAULT.XEX"));
    CB_CHECK(!stdfs::exists(out / "image"));
});

CB_TEST("recompile.x360project.without_the_runtime_the_project_is_written_and_says_what_is_missing", [] {
    Fake fake;
    fake.rc.runtime.clear();
    const stdfs::path out = fake.dir.path() / "out";
    (void)scaffold(fake.rc, fake.xex(), out);
    CB_CHECK(has(fs::read_text(out / "CMakeLists.txt"), "set(X360_RUNTIME_DIR \"\")\n"));
    CB_CHECK(stdfs::exists(out / "src" / "ppc" / "ppc_func_mapping.cpp"));

    const auto unset = cb::recompile::x360project::runtime_problem({});
    CB_CHECK(unset && has(*unset, "not set") && has(*unset, "xbox360_runtime"));
    const stdfs::path folder = fake.dir.path() / "runtime";
    const auto missing = cb::recompile::x360project::runtime_problem(folder);
    CB_CHECK(missing && has(*missing, fs::to_text(folder)) && has(*missing, "xbox360_runtime"));
    fs::write_text(folder / "x360.cmake", "set(X360_CONTRACT 3)\n");
    CB_CHECK(!cb::recompile::x360project::runtime_problem(folder));
});

CB_TEST("recompile.x360project.the_runtime_states_its_contract_version", [] {
    using cb::recompile::x360project::stated_contract;
    CB_CHECK(stated_contract("") == std::optional<int>(1));   // written before the contract: version 1
    CB_CHECK(stated_contract("# set(X360_CONTRACT 7) in a comment\nset(X360_ROOT x)\n") == std::optional<int>(1));
    CB_CHECK(stated_contract("cmake_minimum_required(VERSION 3.20)\r\n  SET ( X360_CONTRACT  2 )\r\n") == std::optional<int>(2));
    CB_CHECK(stated_contract("set(X360_CONTRACT_NOTE 5)\nset(X360_CONTRACT 1)\n") == std::optional<int>(1));
    CB_CHECK(!stated_contract("set(X360_CONTRACT one)\n"));

    Fake fake;
    const stdfs::path folder = fake.dir.path() / "runtime";
    fs::write_text(folder / "x360.cmake", "set(X360_CONTRACT 3)\n");
    CB_CHECK(!cb::recompile::x360project::runtime_problem(folder));
    fs::write_text(folder / "x360.cmake", "set(X360_CONTRACT 2)\n");   // module image files beside the program: convert again
    CB_CHECK(cb::recompile::x360project::runtime_problem(folder));
    fs::write_text(folder / "x360.cmake", "# a runtime from before the contract: version 1\n");
    const auto older = cb::recompile::x360project::runtime_problem(folder);
    CB_CHECK(older && has(*older, "contract version 1") && has(*older, "for version 3") && has(*older, fs::to_text(folder)));
    fs::write_text(folder / "x360.cmake", "set(X360_CONTRACT ${SOMETHING})\n");
    const auto odd = cb::recompile::x360project::runtime_problem(folder);
    CB_CHECK(odd && has(*odd, "not a version number"));
});

CB_TEST("recompile.x360project.the_other_modules_of_a_title_are_translated_and_listed", [] {
    Fake fake;
    const stdfs::path title = fake.dir.path() / "title files";
    fs::write_text(title / "bin" / "Tier0_360.dll", "XEX2 program");
    fs::write_text(title / "bin" / "data.xex", "XEX2 resources");        // a module with no program in it
    fs::write_text(title / "bin" / "notes.dll", "not an xex at all");    // not an XEX
    fs::write_text(title / "DEFAULT.XEX", "must not replace the basic one");
    fake.rc.has_native_code = [](const stdfs::path& basic) { return fs::read_text(basic) == "XEX2 program"; };
    // the title's own configuration has no suffix; a module's names its symbols
    fake.rc.make_config = [](const stdfs::path&, std::string_view out_dir, std::string_view tables, std::string_view file_path) {
        return "[main]\nout = \"" + std::string(out_dir) + "\"\ntables = \"" + std::string(tables) + "\"\nfile = \"" + std::string(file_path) + "\"\n";
    };
    const stdfs::path out = fake.dir.path() / "project";
    const ScaffoldInfo info = scaffold(fake.rc, fake.xex(), out, {}, title);
    CB_CHECK_EQ(info.modules, 1u);
    CB_CHECK_EQ(info.functions, 2u);   // the title's own

    const stdfs::path module = out / "src" / "modules" / "bin_tier0_360_dll";
    CB_CHECK(stdfs::exists(module / "ppc" / "ppc_func_mapping.cpp"));
    CB_CHECK(!stdfs::exists(out / "src" / "modules" / "bin_data_xex"));
    CB_CHECK(!stdfs::exists(out / "src" / "modules" / "bin_notes_dll"));
    const std::string config = fs::read_text(module / "bin_tier0_360_dll.toml");
    CB_CHECK(has(config, "[main]\nsymbol_suffix = \"_bin_tier0_360_dll\"\nsuffix_function_names = true\n"));
    CB_CHECK(has(config, "file = \"image.xex\""));
    CB_CHECK(!has(fs::read_text(out / "src" / "pac_man_c_e.toml"), "symbol_suffix"));
    CB_CHECK(fake.suffixes == (std::vector<std::string>{"", "_bin_tier0_360_dll"}));

    const std::string module_cpp = fs::read_text(module / "module_info.cpp");
    CB_CHECK(has(module_cpp, "extern PPCFuncMapping PPCFuncMappings_bin_tier0_360_dll[];"));
    CB_CHECK(has(module_cpp, "extern const modules::RecompiledModule g_module_bin_tier0_360_dll = {\n    \"Tier0_360.dll\","));
    CB_CHECK(has(module_cpp, "    PPCFuncMappings_bin_tier0_360_dll,\n    0x82ABCDEF, // __savegprlr_14\n    \"bin/Tier0_360.dll\",\n    nullptr,\n    &kImage,\n};"));
    const std::string title_cpp = fs::read_text(out / "src" / "module_info.cpp");
    CB_CHECK(has(title_cpp, "extern const modules::RecompiledModule g_module_bin_tier0_360_dll;\n"));
    CB_CHECK(has(title_cpp, "kExtraModules[] = { &g_module_bin_tier0_360_dll, nullptr };"));
    CB_CHECK(has(title_cpp, "    0x82ABCDEF, // __savegprlr_14\n    nullptr,\n    kExtraModules,\n    &kImage,\n};"));

    // the translated module's image is compiled in with it and its XEX leaves the title folder; the others are as they were
    CB_CHECK(!stdfs::exists(out / "assets" / "bin" / "Tier0_360.dll"));
    CB_CHECK_EQ(fs::read_text(module / "image.bin"), "IMAGE of XEX2 program");
    CB_CHECK(has(module_cpp, "#embed \"image.bin\"\n"));
    CB_CHECK_EQ(fs::read_text(out / "assets" / "bin" / "data.xex"), "XEX2 resources");
    CB_CHECK(has(fs::read_text(out / "reports" / "modules.txt"), "module bin/Tier0_360.dll: 2 functions, 5 switch tables\n"));
    CB_CHECK(has(fs::read_text(out / "reports" / "modules.txt"), "module bin/data.xex: not a PowerPC program"));
});

CB_TEST("recompile.x360project.a_module_that_fails_to_translate_is_left_out_not_fatal", [] {
    Fake fake;
    const stdfs::path title = fake.dir.path() / "title files";
    fs::write_text(title / "engine.dll", "XEX2 program");
    fake.rc.has_native_code = [](const stdfs::path&) { return true; };
    // the recompiler works for the title (default.xex) and fails for the module (image.xex)
    fake.refuse = "image.xex";
    const ScaffoldInfo info = scaffold(fake.rc, fake.xex(), fake.dir.path() / "project", {}, title);
    CB_CHECK_EQ(info.modules, 0u);
    CB_CHECK_EQ(info.functions, 2u);
    CB_CHECK(!stdfs::exists(fake.dir.path() / "project" / "src" / "modules" / "engine_dll"));
    CB_CHECK(has(fs::read_text(fake.dir.path() / "project" / "reports" / "modules.txt"), "module engine.dll: not translated"));
});

CB_TEST("recompile.x360project.a_second_scaffold_rewrites_only_the_changed_code", [] {
    Fake fake;
    const stdfs::path out = fake.dir.path() / "project";
    (void)scaffold(fake.rc, fake.xex(), out, "My Title");
    const stdfs::path kept = out / "src" / "ppc" / "ppc_recomp.0.cpp";
    const auto old_time = stdfs::file_time_type::clock::now() - std::chrono::hours(24);
    cb::fs::set_last_write_time(kept, old_time);
    // the recompiler now writes an extra file and gives the same one as before
    fake.files["ppc_recomp.1.cpp"] = "// more\r\n";
    fake.printed.clear();
    const ScaffoldInfo again = scaffold(fake.rc, fake.xex(), out, "My Title");
    CB_CHECK_EQ(again.name, "My_Title");
    CB_CHECK_EQ(again.unimplemented, 0u);
    CB_CHECK(cb::fs::last_write_time(kept) == old_time);
    CB_CHECK(stdfs::exists(out / "src" / "ppc" / "ppc_recomp.1.cpp"));
});

CB_TEST("recompile.x360project.default_is_not_a_target_name", [] {
    Fake fake;
    fs::write_text(fake.dir.path() / "default.xex", "XEX2");
    CB_CHECK_EQ(scaffold(fake.rc, fake.dir.path() / "default.xex", fake.dir.path() / "p", {}).name, "title");
});

CB_TEST("recompile.x360project.a_failed_recompile_is_a_tool_error_with_its_log", [] {
    Fake fake;
    fake.printed = "cannot read config\r\n";
    fake.exit_code = 3;
    try {
        (void)scaffold(fake.rc, fake.xex(), fake.dir.path() / "project");
        CB_CHECK(false);
    } catch (const ToolError& e) {
        CB_CHECK_EQ(e.tool_exit_code(), 3u);
        CB_CHECK(has(e.output(), "cannot read config"));
    }
    CB_CHECK(has(fs::read_text(fake.dir.path() / "project" / "reports" / "recompile.log"), "cannot read config"));
    // no failure but nothing written is a failure too
    fake.exit_code = 0;
    fake.files.clear();
    CB_CHECK_THROWS_AS(ToolError, (void)scaffold(fake.rc, fake.xex(), fake.dir.path() / "project"));
    // a stale XenonAnalyse table file from before it was retired goes
    fake.files = {{"ppc_func_mapping.cpp", "{ 0x82000000, a },\r\n"}};
    fs::write_text(fake.dir.path() / "project" / "src" / "switch_tables.analysed.toml", "old");
    (void)scaffold(fake.rc, fake.xex(), fake.dir.path() / "project");
    CB_CHECK(!stdfs::exists(fake.dir.path() / "project" / "src" / "switch_tables.analysed.toml"));
});

CB_TEST("recompile.x360project.build_reports_errors_first", [] {
    CB_WINDOWS_ONLY("its stand-in tools are .cmd/.bat files and Windows programs");
    fs::ScopedTempDir dir{"cbbuild"};
    fs::write_text(dir.path() / "Build-t.bat", "@echo off\r\necho jobs=%CB_BUILD_JOBS%\r\necho compiling\r\necho a.cpp(3): error C2065: x\r\nexit /b 1\r\n");
    const BuildResult bad = build(dir.path(), "t", 3);
    CB_CHECK(!bad.ok);
    CB_CHECK((bad.tail == std::vector<std::string>{"a.cpp(3): error C2065: x"}));
    CB_CHECK_EQ(bad.first_error, "a.cpp(3): error C2065: x");
    CB_CHECK(has(fs::read_text(dir.path() / "reports" / "build.log"), "jobs=3\ncompiling\na.cpp(3): error C2065: x"));
    std::string many = "@echo off\r\n";
    for (int i = 0; i < 20; ++i) many += "echo line " + std::to_string(i) + "\r\n";
    fs::write_text(dir.path() / "Build-u.bat", many + "exit /b 0\r\n");
    const BuildResult good = build(dir.path(), "u");
    CB_CHECK(good.ok);
    CB_CHECK_EQ(good.tail.size(), 12u);        // no errors: the last twelve lines
    CB_CHECK_EQ(good.tail.back(), "line 19");
    // a folder named from the one we are in (`convert GAME --out game\pac`)
    const stdfs::path relative = stdfs::proximate(dir.path());
    if (relative.is_relative()) CB_CHECK(build(relative, "u").ok);
});

CB_TEST("recompile.x360project.a_watched_build_gives_its_lines_and_stops_when_told", [] {
    CB_WINDOWS_ONLY("its stand-in tools are .cmd/.bat files and Windows programs");
    fs::ScopedTempDir dir{"cbbuild"};
    fs::write_text(dir.path() / "Build-t.bat", "@echo off\r\necho [1/2] a\r\necho.\r\necho NOT BUILT: t is not ready to run.\r\necho No compiler here.\r\nexit /b 2\r\n");
    std::vector<std::string> lines;
    const BuildResult none = build(dir.path(), "t", 2, [&](std::string_view line) {
        if (!line.empty()) lines.emplace_back(line);
    });
    CB_CHECK(!none.ok && none.no_tools);
    CB_CHECK_EQ(none.why, "No compiler here.");
    CB_CHECK(none.first_error.empty());
    CB_CHECK((lines == std::vector<std::string>{"[1/2] a", "NOT BUILT: t is not ready to run.", "No compiler here."}));
    // a build that prints nothing for a minute ends at once when the watcher throws
    fs::write_text(dir.path() / "Build-u.bat", "@echo off\r\nping -n 60 127.0.0.1 >nul\r\n");
    const auto began = std::chrono::steady_clock::now();
    CB_CHECK_THROWS_AS(std::runtime_error, (void)build(dir.path(), "u", 2, [](std::string_view) { throw std::runtime_error("stop"); }));
    CB_CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(20));
});

CB_TEST("recompile.x360project.the_runtimes_own_build_does_not_move_the_games_count", [] {
    BuildProgress p;
    CB_CHECK(!p.read("-- Configuring done"));
    CB_CHECK(!p.read("[ 42%] Building"));
    CB_CHECK(p.read("[0/2] Re-checking globbed directories..."));
    CB_CHECK(p.read("[1/60] The shared Xbox 360 runtime (C:/x)"));
    CB_CHECK(p.read("[140/150] Building CXX object kernel.obj"));
    CB_CHECK(p.done == 1 && p.total == 60);
    CB_CHECK_EQ(p.detail, "the Xbox 360 runtime, 140 of 150 (once for all games)");
    CB_CHECK(p.read("[30/60] Building CXX object ppc_1.obj"));
    CB_CHECK(p.done == 30 && p.total == 60);
    CB_CHECK_EQ(p.detail, "30 of 60");
});

CB_TEST("recompile.x360project.the_log_says_how_far_the_title_got", [] {
    const CheckResult r = read_log("start\nGPU: frame 3\nUNIMPLEMENTED IMPORT XamFoo\nGPU: frame 120\nUNIMPLEMENTED IMPORT XamBar\n"
                                   "UNIMPLEMENTED IMPORT XamFoo\nGPU: frame 7\n");
    CB_CHECK_EQ(r.frames, 120u);
    CB_CHECK_EQ(r.unimplemented.size(), 2u);
    CB_CHECK_EQ(r.unimplemented.begin()->first, "XamFoo");
    CB_CHECK_EQ(*r.unimplemented.find("XamFoo"), 2u);
    CB_CHECK_EQ(*r.unimplemented.find("XamBar"), 1u);
    CB_CHECK(r.fatal.empty());
    // a fatal message wins over a stall
    const CheckResult fatal = read_log("no frame presented for 20 s after frame 9\r\nFATAL: bad thing happened\r\nmore\r\n");
    CB_CHECK_EQ(fatal.fatal, "bad thing happened");
    const CheckResult stall = read_log("GPU: frame 9\nno frame presented for 20 s after frame 9\n");
    CB_CHECK_EQ(stall.fatal, "no frame presented for 20 s after frame 9");
    const CheckResult empty = read_log("");
    CB_CHECK(empty.frames == 0 && empty.unimplemented.empty() && empty.fatal.empty());
    CB_CHECK(read_log("no frame presented for x s after frame 9").fatal.empty());   // not that report
});

CB_TEST("recompile.x360project.check_runs_the_title_and_reads_its_log", [] {
    CB_WINDOWS_ONLY("its stand-in tools are .cmd/.bat files and Windows programs");
    fs::ScopedTempDir dir{"cbcheck"};
    fs::make_dirs(dir.path() / "assets");
    fs::make_dirs(dir.path() / "build");
    // a stale log is not mistaken for this run's
    fs::write_text(dir.path() / "assets" / "t.log", "GPU: frame 999\n");
    // the "title": a program that exits at once, writing nothing
    stdfs::copy_file(stdfs::path(env::get("SystemRoot").value_or("C:\\Windows")) / "System32" / "whoami.exe", dir.path() / "build" / "t.exe");
    const CheckResult r = check(dir.path(), "t", 30);
    CB_CHECK_EQ(r.frames, 0u);
    CB_CHECK(r.exit.has_value());
    CB_CHECK(r.log == dir.path() / "assets" / "t.log");
    // a title that is not there cannot be started
    CB_CHECK_THROWS_AS(ToolError, (void)check(dir.path(), "missing", 5));
});

namespace cb::recompile::x360project {
bool is_error_line(std::string_view line);   // (defined in x360project.cpp; not part of the public header)
}

CB_TEST("recompile.x360project.error_lines_are_diagnostics", [] {
    CB_CHECK(is_error_line("C:/src/a.cpp:12:5: error: use of undeclared identifier 'q'"));
    CB_CHECK(is_error_line("a.cpp(12): error C2065: 'q': undeclared identifier"));
    CB_CHECK(is_error_line("a.cpp(12) : fatal error C1083: cannot open include file"));
    CB_CHECK(is_error_line("main.obj : error LNK2019: unresolved external symbol"));
    CB_CHECK(is_error_line("ld: error: undefined symbol: f"));
    CB_CHECK(!is_error_line("Build finished: 0 errors, 3 warnings"));
    CB_CHECK(!is_error_line("[12/80] Building CXX object error_codes.cpp.obj"));
    CB_CHECK(!is_error_line("cl /WX -Werror a.cpp"));
    CB_CHECK(!is_error_line("0 error(s), 0 warning(s)"));
});
