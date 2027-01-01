#include "recompile/x360project.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <format>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "core/ascii.hpp"

namespace cb::recompile::x360project {
namespace stdfs = std::filesystem;
namespace {

bool is_alnum(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
using cb::text::is_word;

std::string output_text(const Bytes& bytes) { return text::sanitize_utf8(as_text(bytes)); }

std::string preferred(stdfs::path p) { return p.make_preferred().string(); }

// A path as a Windows batch file writes it (backslashes, whatever system wrote the file).
std::string windows_path(const stdfs::path& p) {
    std::string s = p.generic_string();
    std::replace(s.begin(), s.end(), '/', '\\');
    return s;
}

// Copy a file, keeping its modification time (a rebuild goes by them).
void copy_keeping_time(const stdfs::path& from, const stdfs::path& to) {
    stdfs::copy_file(from, to, stdfs::copy_options::overwrite_existing);
    cb::fs::set_last_write_time(to, cb::fs::last_write_time(from));
}

void copy_tree_keeping_times(const stdfs::path& from, const stdfs::path& to) {
    fs::make_dirs(to);
    for (const auto& entry : stdfs::directory_iterator(from)) {
        const stdfs::path target = to / entry.path().filename();
        if (entry.is_directory()) copy_tree_keeping_times(entry.path(), target);
        else copy_keeping_time(entry.path(), target);
    }
}

bool same_content(const stdfs::path& a, const stdfs::path& b) {
    std::error_code ec;
    if (!stdfs::is_regular_file(b, ec) || stdfs::file_size(a) != stdfs::file_size(b, ec)) return false;
    return fs::read_file(a) == fs::read_file(b);
}

// One module's description for the runtime, with its image (`image`: write_image_source's C++). The title's carries the list of its
// extra modules (`extras`: the keys of the modules `translate_modules` made), and every extra module its file name and the path it
// is found at (relative to the title folder, '/' separated); an extra module's library is built with its own ppc_config.h and its
// fixed symbols carry `suffix`.
std::string module_info_source(std::uint32_t savegprlr_14, std::string_view file_name, std::string_view variable, std::string_view suffix,
                               std::string_view path, const std::vector<std::string>& extras, std::string_view image) {
    std::string text = R"(// @WHAT@ described to the runtime (modules.h), built with its own generated ppc_config.h.
// Written by CodeBreaker (cb/recompile/x360project.cpp).
#include "ppc_config.h"
#include "ppc_context.h"

#include "modules.h"

extern PPCFuncMapping PPCFuncMappings@SUFFIX@[];
@EXTERN@@IMAGE@
extern const modules::RecompiledModule @VARIABLE@ = {
    "@FILE@",
    uint32_t(PPC_IMAGE_BASE),
    uint32_t(PPC_IMAGE_SIZE),
    uint32_t(PPC_CODE_BASE),
    uint32_t(PPC_CODE_SIZE),
    PPCFuncMappings@SUFFIX@,
    @ADDRESS@, // __savegprlr_14@TAIL@
    &kImage,
};
)";
    std::string externs, list;
    for (const std::string& key : extras) {
        externs += std::format("extern const modules::RecompiledModule g_module_{};\n", key);
        list += std::format("&g_module_{}, ", key);
    }
    if (!extras.empty()) externs = std::format("{}static const modules::RecompiledModule* const kExtraModules[] = {{ {}nullptr }};\n", externs, list);
    text = text::replace_first(text, "@EXTERN@", externs);
    text = text::replace_first(text, "@IMAGE@", std::string("\n") + std::string(image));
    text = text::replace_first(text, "@TAIL@",
                               std::format("\n    {},\n    {},", path.empty() ? "nullptr" : std::format("\"{}\"", path), extras.empty() ? "nullptr" : "kExtraModules"));
    text = text::replace_first(text, "@WHAT@", variable == "g_titleModule" ? "The recompiled title" : "A recompiled module of the title");
    text = text::replace_first(text, "@FILE@", file_name);
    text = text::replace_first(text, "@VARIABLE@", variable);
    text = text::replace_all(text, "@SUFFIX@", suffix);
    return text::replace_first(text, "@ADDRESS@", std::format("0x{:08X}", savegprlr_14));
}

// The runtime's folder is checked again when the project is configured: it can have moved since the project was written.
std::string cmake_source(std::string_view name, const stdfs::path& runtime, const stdfs::path& codebreaker) {
    return std::format(R"(# Written by CodeBreaker (cb/recompile/x360project.cpp).
cmake_minimum_required(VERSION 3.20)
project({0} CXX)
set(X360_RUNTIME_DIR "{1}")
set(X360_CODEBREAKER "{2}")
if (NOT EXISTS "${{X360_RUNTIME_DIR}}/x360.cmake")
    message(FATAL_ERROR "This game needs the Xbox 360 runtime to build, and it is not at \"${{X360_RUNTIME_DIR}}\". Set xbox360_runtime in CodeBreaker's settings to the folder with x360.cmake, then convert the game again.")
endif()
include("${{X360_RUNTIME_DIR}}/x360.cmake")
# The runtime contract (docs/xbox360/runtime.md): a runtime states its version in x360.cmake; one that states none is version 1.
if (NOT DEFINED X360_CONTRACT)
    set(X360_CONTRACT 1)
endif()
if (NOT X360_CONTRACT EQUAL {3})
    message(FATAL_ERROR "The Xbox 360 runtime at \"${{X360_RUNTIME_DIR}}\" follows contract version ${{X360_CONTRACT}}, and this game was converted for version {3}. Set xbox360_runtime to a runtime for version {3}, or convert the game again with a CodeBreaker that matches the runtime.")
endif()
x360_title({0} "${{CMAKE_CURRENT_SOURCE_DIR}}/src/ppc" "${{CMAKE_CURRENT_SOURCE_DIR}}/src/module_info.cpp")
)",
                       name, runtime.generic_string(), codebreaker.generic_string(), kRuntimeContract);
}

// Both scripts are for a double click too: they say what they do and how it ended, and wait for a key before the window closes (not with NOPAUSE set).
std::string build_script(std::string_view name, const stdfs::path& visual_studio) {
    const std::string vs = windows_path(visual_studio);
    std::string out;
    const auto line = [&](const std::string& s) { out += s + "\r\n"; };
    line("@echo off");
    line(std::format("rem Builds {0} with clang-cl and Ninja (written by CodeBreaker). Run: build\\{0}.exe assets", name));
    line("setlocal");
    line("cd /d \"%~dp0\"");
    line(std::format("echo Building {}. The first time takes a while.", name));
    line("rem (it ends with 0: built; 2: what it needs is not on this computer; 1: the compiler stopped)");
    line("set \"CODE=2\"");
    line(std::format("set \"VS={}\"", vs));
    line("if exist \"%VS%\\VC\\Auxiliary\\Build\\vcvars64.bat\" goto found");
    line("rem (another computer than the one it was converted on: the newest Visual Studio here)");
    line("set \"WHERE=%ProgramFiles(x86)%\\Microsoft Visual Studio\\Installer\\vswhere.exe\"");
    line("if exist \"%WHERE%\" for /f \"usebackq delims=\" %%i in (`\"%WHERE%\" -latest -products * -property installationPath`) do set \"VS=%%i\"");
    line("set \"WHY=Visual Studio with the C++ tools was not found on this computer.\"");
    line("if not exist \"%VS%\\VC\\Auxiliary\\Build\\vcvars64.bat\" goto failed");
    line(":found");
    line("set \"WHY=Visual Studio's C++ tools could not be set up (vcvars64.bat).\"");
    line("call \"%VS%\\VC\\Auxiliary\\Build\\vcvars64.bat\" >nul 2>&1 || goto failed");   // (what it says of itself is noise; WHY says it failed)
    line("set \"LLVM=%VS%\\VC\\Tools\\Llvm\\x64\\bin\"");
    line("set \"WHY=clang-cl was not found: add 'C++ Clang tools for Windows' in the Visual Studio Installer.\"");
    line("if not exist \"%LLVM%\\clang-cl.exe\" goto failed");
    line("set \"CODE=1\"");
    line("set \"WHY=CMake could not set up the build; its messages are above.\"");
    line("if not exist build\\CMakeCache.txt cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \"-DCMAKE_C_COMPILER=%LLVM%\\clang-cl.exe\" "
         "\"-DCMAKE_CXX_COMPILER=%LLVM%\\clang-cl.exe\" || goto failed");
    line("set \"WHY=The compiler stopped; its messages are above.\"");
    line("set \"JOBS=\"");
    line("if defined CB_BUILD_JOBS set \"JOBS=-j %CB_BUILD_JOBS%\"");
    line("cmake --build build %JOBS% || goto failed");
    line("echo.");
    line(std::format("echo Built: build\\{0}.exe. It is ready to run: start Play-{0}.bat.", name));
    line("if not defined NOPAUSE pause");
    line("exit /b 0");
    line(":failed");
    line("echo.");
    line(std::format("echo NOT BUILT: {} is not ready to run.", name));
    line("echo %WHY%");
    line("if not defined NOPAUSE pause");
    line("exit /b %CODE%");
    return out;
}

std::string play_script(std::string_view name) {
    return std::format("@echo off\r\nrem Plays {0} (written by CodeBreaker): keyboard or controller; the log is assets\\{0}.log\r\n"
                       "if exist \"%~dp0build\\{0}.exe\" goto play\r\n"
                       "echo {0} has not been built yet: run Build-{0}.bat first.\r\n"
                       "if not defined NOPAUSE pause\r\n"
                       "exit /b 1\r\n"
                       ":play\r\n"
                       "start \"\" \"%~dp0build\\{0}.exe\" \"%~dp0assets\"\r\n",
                       name);
}

std::size_t count_of(std::string_view haystack, std::string_view needle) {
    std::size_t n = 0;
    for (std::size_t at = haystack.find(needle); at != std::string_view::npos; at = haystack.find(needle, at + needle.size())) ++n;
    return n;
}

// The decimal number at `at` (digits only); nullopt when there is none.
std::optional<std::size_t> number_at(std::string_view text, std::size_t at, std::size_t* end = nullptr) {
    std::size_t j = at;
    while (j < text.size() && text[j] >= '0' && text[j] <= '9') ++j;
    if (j == at) return std::nullopt;
    if (end) *end = j;
    return text::parse_int<std::size_t>(text.substr(at, j - at));
}


struct Translated {
    std::size_t functions = 0, switches = 0, unimplemented = 0;
    std::string log;
};

// The one recompiler over `basic` (a module in basic form) inside `work` (the configuration `<name>.toml`, the switch tables, and
// the C++ synced into work/ppc). `suffix` (empty for the title) goes on the module's fixed symbols and function names, so that
// several modules link into one program. What it said goes to `log_file`. ToolError when the translator declines a word.
Translated translate(const Recompiler& rc, const stdfs::path& basic, const stdfs::path& work, const std::string& name, const std::string& suffix,
                     const stdfs::path& log_file) {
    // switch tables: the finder's (it walks back from every bctr)
    std::error_code ec;
    stdfs::remove(work / "switch_tables.analysed.toml", ec);   // (XenonAnalyse's, from before it was retired)
    const Recompiler::SwitchTables tables = rc.write_switch_tables(work / "switch_tables.toml", basic, std::nullopt);

    // the configuration `xenon-recompile` reads to write the module again (the one recompiler finds the rest in the module itself)
    std::string config = rc.make_config(basic, "ppc", "switch_tables.toml", fs::to_text(basic.filename()));
    if (!suffix.empty()) {
        const std::string head = "[main]\n";
        const std::size_t at = config.find(head);
        if (at != std::string::npos) config.insert(at + head.size(), std::format("symbol_suffix = \"{0}\"\nsuffix_function_names = true\n", suffix));
    }
    fs::write_text(work / (name + ".toml"), config);

    Translated out;
    const stdfs::path fresh = work / "ppc.new";
    stdfs::remove_all(fresh, ec);
    fs::make_dirs(fresh);
    try {
        out.log = rc.write_program(basic, work / "switch_tables.toml", fresh, suffix);
    } catch (const Error& e) {
        fs::write_text(log_file, std::string(e.what()) + "\n");   // the log says why
        throw;
    }
    fs::write_text(log_file, out.log);
    if (!stdfs::is_regular_file(fresh / "ppc_func_mapping.cpp", ec)) {
        throw ToolError("recompile", 0, out.log.size() > 3000 ? out.log.substr(out.log.size() - 3000) : out.log, "the recompiler wrote no function mapping");
    }
    // synced into work/ppc
    sync_folder(fresh, work / "ppc");
    stdfs::remove_all(fresh, ec);
    const std::string mapping = fs::read_text(work / "ppc" / "ppc_func_mapping.cpp");
    out.functions = count_of(mapping, "{ 0x");
    out.switches = tables.found + tables.added;
    out.unimplemented = count_of(out.log, "unimplemented");
    return out;
}

bool is_xex_file(const stdfs::path& file) {
    std::ifstream in(file, std::ios::binary);
    char magic[4] = {};
    return in.read(magic, 4) && std::string_view(magic, 4) == "XEX2";
}

// A name for a module's target symbols and folder: its path under the title folder as letters, digits and underscores.
std::string module_key(const std::string& relative) {
    std::string key = text::lower(relative);
    for (char& c : key) {
        if (!is_alnum(c)) c = '_';
    }
    return key;
}

}  // namespace

std::string default_name(const stdfs::path& xex_path) {
    std::string name = text::lower(fs::to_text(xex_path.stem()));
    for (char& c : name) {
        if (!is_alnum(c)) c = '_';
    }
    return name.empty() ? "title" : name;
}

std::string target_name(std::string_view name) {
    std::string out;
    bool pending = false;   // a separator was seen since the last kept character
    for (const char c : name) {
        if (is_alnum(c)) {
            if (pending && !out.empty()) out += '_';
            pending = false;
            out += c;
        } else {
            pending = true;
        }
    }
    return out.empty() || out == "default" ? "title" : out;
}

void sync_folder(const stdfs::path& src, const stdfs::path& dst) {
    fs::make_dirs(dst);
    std::set<std::string> have;
    for (const auto& entry : stdfs::directory_iterator(src)) {
        if (!entry.is_regular_file()) continue;
        have.insert(fs::to_text(entry.path().filename()));
        const stdfs::path target = dst / entry.path().filename();
        if (!same_content(entry.path(), target)) copy_keeping_time(entry.path(), target);
    }
    std::vector<stdfs::path> stale;
    for (const auto& entry : stdfs::directory_iterator(dst)) {
        if (!have.contains(fs::to_text(entry.path().filename()))) stale.push_back(entry.path());
    }
    for (const stdfs::path& p : stale) stdfs::remove_all(p);
}

namespace {

// Every module the title ships besides default.xex (an XEX file in its folder, any depth) that is a PowerPC program, translated
// into recomp/modules/<key>/ with its own configuration and symbol suffix, its image compiled in with its module_info, and the XEX
// leaves `game`. Returns the keys; the module_info of each is written here, the title's by the caller.
std::vector<std::string> translate_modules(const Recompiler& rc, const stdfs::path& recomp, const stdfs::path& game, const stdfs::path& reports,
                                           std::string& report) {
    std::vector<std::string> keys;
    if (!rc.has_native_code) return keys;
    std::vector<stdfs::path> files;
    for (const auto& entry : stdfs::recursive_directory_iterator(game)) {
        if (!entry.is_regular_file() || !is_xex_file(entry.path())) continue;
        const std::string relative = fs::to_text(stdfs::relative(entry.path(), game).generic_string());
        if (text::iequals(relative, "default.xex")) continue;
        // The console's own update on the disc: no title loads its modules.
        if (text::lower(relative).starts_with("$systemupdate/")) continue;
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    const stdfs::path modules = recomp / "modules";
    std::error_code ec;
    stdfs::remove_all(modules, ec);   // a module the title no longer ships leaves no stale library behind
    for (const stdfs::path& file : files) {
        const std::string relative = fs::to_text(stdfs::relative(file, game).generic_string());
        const std::string key = module_key(relative);
        const stdfs::path work = modules / key;
        fs::make_dirs(work);
        const stdfs::path basic = work / "image.xex";
        try {
            rc.write_basic(file, basic);
            if (!rc.has_native_code(basic)) {
                stdfs::remove_all(work, ec);
                report += std::format("module {}: not a PowerPC program (data or managed code), left as it is\n", relative);
                continue;
            }
            const Translated t = translate(rc, basic, work, key, "_" + key, reports / ("recompile." + key + ".log"));
            const std::string image = write_image_source(rc.module_image(basic), work);
            fs::write_text(work / "module_info.cpp", module_info_source(rc.savegprlr_14_address(basic), fs::to_text(file.filename()),
                                                                        "g_module_" + key, "_" + key, relative, {}, image));
            stdfs::remove(file);
            keys.push_back(key);
            report += std::format("module {}: {} functions, {} switch tables\n", relative, t.functions, t.switches);
        } catch (const Error& e) {
            stdfs::remove_all(work, ec);
            report += std::format("module {}: not translated ({})\n", relative, std::string(e.what()).substr(0, 300));
            log::warn(std::format("module {} was not translated: {}", relative, e.what()));
        }
    }
    return keys;
}

}  // namespace

std::string write_image_source(const formats::x360image::ModuleImage& m, const stdfs::path& dir) {
    fs::make_dirs(dir);
    fs::write_file(dir / "image.bin", m.image);
    fs::write_file(dir / "header.bin", m.header);
    std::string imports, exports;
    for (const formats::x360image::Import& i : m.imports)
        imports += std::format("    {{ \"{}\", {}, 0x{:08X}, 0x{:08X} }},\n", i.library, i.ordinal, i.slot, i.thunk);
    for (const auto& [ordinal, address] : m.exports) exports += std::format("    {{ {}, 0x{:08X} }},\n", ordinal, address);
    std::string text = R"(// The module's image, compiled into the program (the runtime's xex.h): the decoded image and the XEX header the guest reads,
// from image.bin and header.bin beside this file, and its imports (library, ordinal, slot, thunk) and exports (ordinal, address).
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
alignas(16) static const uint8_t kImageBytes[] = {
#embed "image.bin"
};
static const uint8_t kHeaderBytes[] = {
#embed "header.bin"
};
#pragma clang diagnostic pop
)";
    if (!imports.empty()) text += "static const xex::ImageImport kImports[] = {\n" + imports + "};\n";
    if (!exports.empty()) text += "static const xex::ImageExport kExports[] = {\n" + exports + "};\n";
    text += std::format(R"(static const xex::Image kImage = {{
    .imageBase = 0x{:08X},
    .imageSize = 0x{:X},
    .entryPoint = 0x{:08X},
    .defaultStackSize = 0x{:X},
    .titleId = 0x{:08X},
    .tls = {{ {}, 0x{:08X}, 0x{:X}, 0x{:X} }},
    .header = kHeaderBytes,
    .headerSize = sizeof kHeaderBytes,
    .imports = {},
    .importCount = {},
    .exports = {},
    .exportCount = {},
    .bytes = kImageBytes,
}};
)",
                        m.image_base, m.image_size, m.entry_point, m.default_stack_size, m.title_id, m.tls_slots, m.tls_raw_data_address,
                        m.tls_data_size, m.tls_raw_data_size, imports.empty() ? "nullptr" : "kImports", m.imports.size(),
                        exports.empty() ? "nullptr" : "kExports", m.exports.size());
    return text;
}

ScaffoldInfo scaffold(const Recompiler& rc, const stdfs::path& xex_path, const stdfs::path& out_dir_in, const std::string& name_in,
                      const std::optional<stdfs::path>& title_files) {
    const std::string name = target_name(name_in.empty() ? default_name(xex_path) : name_in);
    const stdfs::path out_dir = stdfs::absolute(out_dir_in);   // XenonRecomp is given paths into it
    const stdfs::path recomp = out_dir / "src", game = out_dir / "assets", reports = out_dir / "reports";
    for (const stdfs::path& d : {recomp, game, reports}) fs::make_dirs(d);
    const stdfs::path basic = recomp / "default.xex";
    rc.write_basic(xex_path, basic);

    const Translated main = translate(rc, basic, recomp, name, "", reports / "recompile.log");

    fs::write_text(out_dir / "CMakeLists.txt", cmake_source(name, rc.runtime, rc.codebreaker));
    fs::write_text(out_dir / ("Build-" + name + ".bat"), build_script(name, rc.visual_studio));
    fs::write_text(out_dir / ("Play-" + name + ".bat"), play_script(name));

    // the title folder: its files, without its XEX (the program carries its image)
    if (title_files) {
        for (const auto& entry : stdfs::directory_iterator(*title_files)) {
            if (text::iequals(fs::to_text(entry.path().filename()), "default.xex")) continue;
            const stdfs::path target = game / entry.path().filename();
            if (entry.is_directory()) copy_tree_keeping_times(entry.path(), target);
            else copy_keeping_time(entry.path(), target);
        }
    }
    std::error_code ec;
    stdfs::remove_all(out_dir / "image", ec);   // (a project converted for contract version 2 had its module images there)
    stdfs::remove(game / "default.xex", ec);    // (and one for version 1 the XEX)
    const std::string image = write_image_source(rc.module_image(basic), recomp);

    // the other modules the title ships (HostLoader.dll, tier0_360.dll, ...): each one translated, linked and named
    std::string report;
    const std::vector<std::string> extras = translate_modules(rc, recomp, game, reports, report);
    if (!report.empty()) fs::write_text(reports / "modules.txt", report);
    fs::write_text(recomp / "module_info.cpp",
                   module_info_source(rc.savegprlr_14_address(basic), "default.xex", "g_titleModule", "", "", extras, image));
    return {name, out_dir, main.functions, main.switches, main.unimplemented, extras.size()};
}

std::optional<int> stated_contract(std::string_view x360_cmake) {
    constexpr std::string_view kName = "X360_CONTRACT";
    for (std::string_view line : text::lines(x360_cmake)) {
        line = text::trim(line);
        if (line.empty() || line[0] == '#') continue;   // a comment may name it
        if (line.size() < 3 || !text::iequals(line.substr(0, 3), "set")) continue;
        line = text::trim(line.substr(3));
        if (!line.starts_with('(')) continue;
        line = text::trim(line.substr(1));
        if (!line.starts_with(kName)) continue;
        line = line.substr(kName.size());
        if (line.empty() || is_word(line[0])) continue;   // X360_CONTRACT_SOMETHING is another variable
        const std::size_t close = line.find(')');
        const std::string_view value = text::trim(line.substr(0, close));
        std::size_t end = 0;
        const std::optional<std::size_t> n = number_at(value, 0, &end);
        if (!n || end != value.size()) return std::nullopt;
        return static_cast<int>(*n);
    }
    return 1;
}

stdfs::path choose_runtime(const std::optional<stdfs::path>& setting, const stdfs::path& checkout) {
    if (setting && !setting->empty()) return *setting;
    return checkout / "subsystems" / "Xbox360" / "src" / "xbox360" / "runtime";
}

std::optional<std::string> runtime_problem(const stdfs::path& runtime) {
    constexpr std::string_view kFix = "Set xbox360_runtime in CodeBreaker's settings to the folder with x360.cmake (or leave it unset for "
                                      "CodeBreaker's own, subsystems/Xbox360/src/xbox360/runtime), then run this command again.";
    if (runtime.empty()) return std::format("The game was converted, but building it needs the Xbox 360 runtime, which is not set. {}", kFix);
    std::error_code ec;
    const stdfs::path cmake = runtime / "x360.cmake";
    if (!stdfs::is_regular_file(cmake, ec))
        return std::format("The game was converted, but building it needs the Xbox 360 runtime, and {} has no x360.cmake. {}",
                           fs::to_text(runtime), kFix);
    const std::optional<int> contract = stated_contract(fs::read_text(cmake));
    if (!contract)
        return std::format("The Xbox 360 runtime at {} sets X360_CONTRACT in its x360.cmake to something that is not a version number.",
                           fs::to_text(runtime));
    if (*contract != kRuntimeContract)
        return std::format("The Xbox 360 runtime at {} follows contract version {}, and this CodeBreaker converts games for version {}. "
                           "Set xbox360_runtime to a runtime for version {} (docs/xbox360/runtime.md).",
                           fs::to_text(runtime), *contract, kRuntimeContract, kRuntimeContract);
    return std::nullopt;
}

// A compiler's or linker's error line: "error" opening a diagnostic ("...: error: x", "...) : error C2065: x", "fatal error C1083: x",
// "error LNK2019: x"), not "0 errors", "error_codes.cpp" or "-Werror".
bool is_error_line(std::string_view line) {
    for (std::size_t at = line.find("error"); at != std::string_view::npos; at = line.find("error", at + 1)) {
        const std::string_view before = line.substr(0, at), after = line.substr(at + 5);
        if (!before.ends_with(": ") && !before.ends_with(") ") && !before.ends_with("fatal ")) continue;
        if (after.starts_with(':') || (after.size() > 1 && after[0] == ' ' && after[1] >= 'A' && after[1] <= 'Z')) return true;
    }
    return false;
}

namespace {

process::ProcessSpec build_spec(const stdfs::path& out_dir, std::string_view name, unsigned jobs) {
    // (the whole path: the script is started in out_dir, where a path relative to the folder we are in leads nowhere)
    return {.argv = {"cmd", "/c", preferred(stdfs::absolute(out_dir) / ("Build-" + std::string(name) + ".bat"))},
            .cwd = out_dir,
            .env = {{"CB_BUILD_JOBS", std::to_string(jobs)}, {"NOPAUSE", "1"}},
            .err = process::Capture::Merge};
}

// What a build that ended with `exit_code` and printed `printed` came to; its output goes to reports/build.log.
BuildResult build_result(const stdfs::path& out_dir, std::uint32_t exit_code, const Bytes& printed) {
    const std::string all = output_text(printed);
    std::vector<std::string> lines;
    for (const std::string_view line : text::lines(all)) lines.emplace_back(line);
    fs::make_dirs(out_dir / "reports");
    fs::write_text(out_dir / "reports" / "build.log", text::join(lines, "\n"));
    std::vector<std::string> errors;
    for (const std::string& line : lines) {
        if (is_error_line(line)) errors.push_back(line);
    }
    const std::vector<std::string>& shown = errors.empty() ? lines : errors;
    BuildResult out;
    out.ok = exit_code == 0;
    out.no_tools = exit_code == 2;
    if (!errors.empty()) out.first_error = errors.front();
    if (!out.ok) {   // the script's last words: "NOT BUILT: ..." and the reason
        const auto at = std::find_if(lines.begin(), lines.end(), [](const std::string& line) { return line.starts_with("NOT BUILT: "); });
        if (at != lines.end() && at + 1 != lines.end()) out.why = *(at + 1);
    }
    out.tail.assign(shown.end() - static_cast<std::ptrdiff_t>(std::min<std::size_t>(12, shown.size())), shown.end());
    return out;
}

}  // namespace

BuildResult build(const stdfs::path& out_dir, std::string_view name, unsigned jobs) {
    const process::ProcessResult r = process::run(build_spec(out_dir, name, jobs));
    BuildResult out = build_result(out_dir, r.exit_code, r.out);
    out.elapsed = r.elapsed;
    out.cpu = r.cpu;
    return out;
}

BuildResult build(const stdfs::path& out_dir, std::string_view name, unsigned jobs, const OnLine& on_line) {
    const auto started = std::chrono::steady_clock::now();
    process::ProcessSpec spec = build_spec(out_dir, name, jobs);
    // (the usual priority: below it, a computer whose processors others keep busy gave a small game 50 minutes and no end, 2026-12-29)
    process::Process child = process::start(spec);
    // a thread reads, so that a person's cancel is seen while one long compile prints nothing
    std::mutex mutex;
    std::condition_variable more;
    Bytes printed;
    bool ended = false;
    std::exception_ptr unread;
    std::thread reader([&] {
        try {
            Bytes buffer(4096);
            while (const std::size_t n = child.read(process::Process::Stream::Out, ByteSpan(buffer.data(), buffer.size()))) {
                const std::lock_guard lock(mutex);
                printed.insert(printed.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(n));
                more.notify_one();
            }
        } catch (...) {
            unread = std::current_exception();
        }
        const std::lock_guard lock(mutex);
        ended = true;
        more.notify_one();
    });
    try {
        std::string line;
        std::size_t seen = 0;
        for (bool last = false; !last;) {
            std::string fresh;
            {
                std::unique_lock lock(mutex);
                more.wait_for(lock, std::chrono::milliseconds(250), [&] { return ended || printed.size() > seen; });
                fresh = std::string(as_text(printed).substr(seen));
                seen = printed.size();
                last = ended;
            }
            if (fresh.empty() && !last) on_line({});
            for (const char c : fresh) {
                if (c == '\n') {
                    on_line(text::sanitize_utf8(line));
                    line.clear();
                } else if (c != '\r') {
                    line += c;
                }
            }
            if (last && !line.empty()) on_line(text::sanitize_utf8(line));
        }
    } catch (...) {
        child.kill();   // (its output ends with it, and so does the reader)
        reader.join();
        throw;
    }
    reader.join();
    if (unread) std::rethrow_exception(unread);
    BuildResult out = build_result(out_dir, child.wait().value_or(1), printed);
    out.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    return out;
}

bool BuildProgress::read(std::string_view line) {
    if (!line.starts_with('[')) return false;
    std::size_t at = 0;
    const std::optional<std::size_t> n = number_at(line, 1, &at);
    if (!n || at >= line.size() || line[at] != '/') return false;
    const std::optional<std::size_t> of = number_at(line, at + 1, &at);
    if (!of || *of == 0 || !line.substr(at).starts_with("] ")) return false;
    if (runtime_seen_ && *of != total) {
        detail = std::format("the Xbox 360 runtime, {} of {} (once for all games)", *n, *of);
        return true;
    }
    done = *n;
    total = *of;
    detail = std::format("{} of {}", done, total);
    if (line.find("The shared Xbox 360 runtime (") != std::string_view::npos) runtime_seen_ = true;
    return true;
}

CheckResult read_log(std::string_view text) {
    CheckResult out;
    constexpr std::string_view kFrame = "GPU: frame ", kImport = "UNIMPLEMENTED IMPORT ", kFatal = "FATAL: ", kStall = "no frame presented for ";
    for (std::size_t at = text.find(kFrame); at != std::string_view::npos; at = text.find(kFrame, at + kFrame.size())) {
        if (const auto n = number_at(text, at + kFrame.size())) out.frames = std::max(out.frames, *n);
    }
    for (std::size_t at = text.find(kImport); at != std::string_view::npos; at = text.find(kImport, at + kImport.size())) {
        const std::size_t from = at + kImport.size();
        std::size_t end = from;
        while (end < text.size() && is_word(text[end])) ++end;
        if (end == from) continue;
        const std::string import(text.substr(from, end - from));
        if (std::size_t* calls = out.unimplemented.find(import)) ++*calls;
        else out.unimplemented.insert_or_assign(import, 1);
    }
    if (const std::size_t at = text.find(kFatal); at != std::string_view::npos) {
        const std::size_t from = at + kFatal.size(), eol = text.find('\n', from);
        std::string_view message = text.substr(from, eol == std::string_view::npos ? std::string_view::npos : eol - from);
        if (message.ends_with('\r')) message.remove_suffix(1);
        out.fatal = std::string(message);
    } else {
        // "no frame presented for <n> s after frame <m>"
        for (std::size_t s = text.find(kStall); s != std::string_view::npos && out.fatal.empty(); s = text.find(kStall, s + kStall.size())) {
            std::size_t end = 0;
            if (!number_at(text, s + kStall.size(), &end)) continue;
            constexpr std::string_view kAfter = " s after frame ";
            if (!text.substr(end).starts_with(kAfter)) continue;
            std::size_t last = 0;
            if (!number_at(text, end + kAfter.size(), &last)) continue;
            out.fatal = std::string(text.substr(s, last - s));
        }
    }
    return out;
}

CheckResult check(const stdfs::path& out_dir, std::string_view name, unsigned seconds) {
    const stdfs::path game = out_dir / "assets";
    const stdfs::path exe = out_dir / "build" / (std::string(name) + ".exe");
    const stdfs::path log_file = game / (std::string(name) + ".log");
    std::error_code ec;
    stdfs::remove(log_file, ec);
    const process::ProcessResult r = process::run({.argv = {fs::to_text(exe), fs::to_text(game)},
                                                   .cwd = game,
                                                   .env = {{"CB_HEADLESS", "1"}, {"CB_WATCHDOG", "20"}, {"CB_CONTINUE_UNIMPLEMENTED", "1"}},
                                                   .out = process::Capture::Discard,
                                                   .err = process::Capture::Discard,
                                                   .timeout = std::chrono::seconds(seconds)});
    const std::string text = stdfs::is_regular_file(log_file, ec) ? text::sanitize_utf8(fs::read_text(log_file)) : std::string();
    CheckResult out = read_log(text);
    if (!r.timed_out) out.exit = r.exit_code;
    out.log = log_file;
    out.cpu = r.cpu;
    return out;
}

}  // namespace cb::recompile::x360project
