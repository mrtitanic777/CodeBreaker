// recompile/x360project.hpp -- an Xbox 360 title as a PC project on CodeBreaker's Xbox 360 runtime.
//
//     codebreaker recompile-project <default.xex> [-o <folder>] [--name N] [--title-files <dir>]
//     ScaffoldInfo info = scaffold(recompiler, xex_path, folder, name, title_files);
//     BuildResult built = build(folder, info.name, 4);
//     CheckResult run = check(folder, info.name, 60);
//
// The folder is the binary's project folder (Converted/<name>/) unless -o names another:
//
//     <folder>/
//       CMakeLists.txt        x360_title(<name> ...) from the runtime's x360.cmake (the setting xbox360_runtime)
//       src/                  the title's recompile configuration (<name>.toml, what `xenon-recompile` reads again), its switch
//                             tables (the finder's), and default.xex in basic form
//       src/ppc/              the C++ (one statement per guest instruction), regenerated: only changed files are
//                             rewritten, so a rebuild recompiles only those
//       src/module_info.cpp   the title described to the runtime (modules.h: g_titleModule), with its image: the fields, imports
//                             and exports written out, the decoded image and the XEX header the guest reads compiled in from
//                             src/image.bin and src/header.bin (#embed), so the program carries its game and reads no XEX
//       src/modules/<key>/    each other PowerPC module the title ships (HostLoader.dll, tier0_360.dll): its configuration, switch
//                             tables, ppc/, module_info.cpp, image.bin and header.bin, with symbols suffixed _<key>; linked into
//                             the program, loaded by XexLoadImage by name
//       assets/               the title folder the program runs: its files (--title-files), no XEX; it is the title's game: device
//       build/                the CMake build: build/<name>.exe
//       reports/recompile.log what the recompiler said
//       Build-<name>.bat      configures and builds with clang-cl and Ninja
//       Play-<name>.bat       runs it
//
// The program is the Xbox 360 runtime with the title linked in; run it as `build/<name>.exe assets` (or from assets/).
//
// What the recompiler's tool chain does (the program it writes, the configuration, the switch tables) is given as a `Recompiler`:
// recompile/driver, config and discover own that knowledge.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "formats/x360_module_image.hpp"
#include "core/ordered_map.hpp"

namespace cb::recompile::x360project {

struct Recompiler {
    std::filesystem::path visual_studio;    // the Visual Studio folder the Build script loads vcvars64 from
    std::filesystem::path runtime;          // the Xbox 360 runtime's folder (the setting xbox360_runtime); empty when it is not set
    std::filesystem::path codebreaker;      // CodeBreaker's folder: the runtime is built from it

    // `xex` as an unencrypted XEX with basic compression, the form the project keeps.
    std::function<void(const std::filesystem::path& xex, const std::filesystem::path& out)> write_basic;
    // The module image of `xex` (formats/x360_module_image.hpp): what the program carries instead of the XEX.
    std::function<formats::x360image::ModuleImage(const std::filesystem::path& xex)> module_image;
    struct SwitchTables {
        std::size_t found = 0;              // the tables the finder located by itself
        std::size_t added = 0;              // those XenonAnalyse's output added
    };
    // Writes the switch tables file (`analysed`: a table file of XenonAnalyse's form whose tables are added, none here).
    std::function<SwitchTables(const std::filesystem::path& file, const std::filesystem::path& basic, const std::optional<std::string>& analysed)>
        write_switch_tables;
    // The recompile configuration (TOML) for the image.
    std::function<std::string(const std::filesystem::path& basic, std::string_view out_dir, std::string_view switch_tables, std::string_view file_path)>
        make_config;
    // The address of __savegprlr_14 in the image, 0 when it has none.
    std::function<std::uint32_t(const std::filesystem::path& basic)> savegprlr_14_address;
    // The one recompiler (recompile/driver): the program's files of a module in basic form written into `out`, with the switch tables of
    // the file `switch_tables` and the symbol suffix (empty for the title). -> what it had to say.
    using WriteProgram = std::function<std::string(const std::filesystem::path& basic, const std::filesystem::path& switch_tables,
                                                   const std::filesystem::path& out, const std::string& suffix)>;
    WriteProgram write_program;
    // Whether a module in basic form is a PowerPC program (code sections, not managed code or data). Without it a title's
    // other modules are not translated.
    std::function<bool(const std::filesystem::path& basic)> has_native_code;
};

// The program's, target's and scripts' name from a .xex path: its stem in lower case with every character that is not a
// letter or digit an underscore; "title" if nothing is left.
std::string default_name(const std::filesystem::path& xex_path);

// A name made safe for a target and script names: letters, digits and single underscores ("Pac-Man C.E." -> Pac_Man_C_E);
// "title" for nothing, and for "default".
std::string target_name(std::string_view name);

// Make `dst` hold `src`'s files, rewriting only those whose content changed (modification times of the rest are kept) and
// removing the rest.
void sync_folder(const std::filesystem::path& src, const std::filesystem::path& dst);

struct ScaffoldInfo {
    std::string name;
    std::filesystem::path dir;
    std::size_t functions = 0;              // entries of ppc_func_mapping.cpp
    std::size_t switches = 0;               // switch tables found and added
    std::size_t unimplemented = 0;          // "unimplemented" in what XenonRecomp said
    std::size_t modules = 0;                // the title's other modules translated and linked (src/modules/<key>/)
};

// Writes the project. `name` is taken from the .xex when empty; `title_files` is copied into assets/. ToolError when
// XenonRecomp fails or leaves no function mapping (its output is in reports/recompile.log).
ScaffoldInfo scaffold(const Recompiler& recompiler, const std::filesystem::path& xex_path, const std::filesystem::path& out_dir,
                      const std::string& name = {}, const std::optional<std::filesystem::path>& title_files = std::nullopt);

// The version of the runtime contract (docs/xbox360/runtime.md, "The runtime contract") the projects written here are for. A
// runtime's x360.cmake states its own with `set(X360_CONTRACT <n>)`; one that states none was written before the contract and is
// version 1.
// 2: the program read no XEX, only module image files beside it; 3: each module's image is compiled into the program (2.5).
inline constexpr int kRuntimeContract = 3;

// A module's image as part of the program's source: image.bin and header.bin written into `dir` (compiled in with #embed) and
// the C++ that describes it, `static const xex::Image kImage` (the runtime's xex.h), for the module's module_info.cpp.
std::string write_image_source(const formats::x360image::ModuleImage& image, const std::filesystem::path& dir);

// The contract version the text of a runtime's x360.cmake states: 1 when it states none, nullopt when its value is not a number.
std::optional<int> stated_contract(std::string_view x360_cmake);

// Why a project cannot be built with the runtime in `runtime`: it is not set, the folder has no x360.cmake, or its x360.cmake
// states another contract version. Empty when it can be.
std::optional<std::string> runtime_problem(const std::filesystem::path& runtime);

// The runtime a project builds against: the setting xbox360_runtime when it is set, else the runtime in CodeBreaker's own tree
// (src/xbox360/runtime under `checkout`).
std::filesystem::path choose_runtime(const std::optional<std::filesystem::path>& setting, const std::filesystem::path& checkout);

struct BuildResult {
    bool ok = false;
    bool no_tools = false;                  // nothing was compiled: what it needs (Visual Studio, clang-cl) is not on this computer
    std::string why;                        // not ok: the script's reason, a sentence; empty when it gave none
    std::string first_error;                // the first error line of the output; empty when it has none
    std::vector<std::string> tail;          // the error lines (else the last lines) of the build's output, 12 at most
    std::chrono::milliseconds elapsed{0};   // how long the build took
    std::chrono::milliseconds cpu{0};       // the CPU time its compilers and linker took (0 where the platform does not say)
};
// Runs Build-<name>.bat with at most `jobs` compiles at once; the whole output goes to reports/build.log.
BuildResult build(const std::filesystem::path& out_dir, std::string_view name, unsigned jobs = 4);
// The same for someone who watches: `on_line` gets each line as it is printed, and an empty one a few times a second while nothing is. What it
// throws (a person cancelled) ends the build and everything it started. (`cpu` stays 0.)
using OnLine = std::function<void(std::string_view line)>;
BuildResult build(const std::filesystem::path& out_dir, std::string_view name, unsigned jobs, const OnLine& on_line);

// How far a build is, read from Ninja's "[12/345] ..." lines. The runtime's own build runs inside the title's and counts for itself: its lines
// give a detail and do not move the title's count.
class BuildProgress {
public:
    // -> whether `line` said something new
    bool read(std::string_view line);
    std::size_t done = 0, total = 0;        // of the title's build
    std::string detail;                     // what is being compiled, for a person

private:
    bool runtime_seen_ = false;             // the runtime's build has begun: another total is its own
};

struct CheckResult {
    std::size_t frames = 0;                 // the highest frame the GPU reported presenting
    OrderedMap<std::string, std::size_t> unimplemented;   // import name -> calls, in the order first met
    std::string fatal;                      // its FATAL message, else a stall report, else empty
    std::optional<std::uint32_t> exit;      // the program's exit code; empty when it had to be ended
    std::filesystem::path log;
    std::chrono::milliseconds cpu{0};       // the CPU time the program took, all its threads (0 where the platform does not say)
};

// What a title's log says (the parts of CheckResult that come from it).
CheckResult read_log(std::string_view text);

// Runs the built title headless for `seconds` (ending it then) and reads its log, assets/<name>.log.
CheckResult check(const std::filesystem::path& out_dir, std::string_view name, unsigned seconds = 60);

}  // namespace cb::recompile::x360project
