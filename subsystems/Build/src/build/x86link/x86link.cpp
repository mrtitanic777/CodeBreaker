// build/x86link/x86link.cpp -- see x86link.hpp. The host side of wlink's IDE interface (support/watcom/h/idedll.h), as
// wlink.exe's own driver is (support/watcom/c/idedrv.c with maindrv.c): init, pass the init info, run once with the command
// line, fini; messages through the same callbacks, formatted by the same IdeMsgFormat. The host is build/owide/ide_host.cpp (x86cc's too).
#include "build/x86link/x86link.hpp"

#include <optional>

#ifdef _WIN32
#include "build/owide/Windows/ide_host.hpp"
#endif
#ifdef _WIN32
namespace cb_wlink { struct Link; }
namespace cb::x86link::directives { void end_link(); }
#include "build/x86link/link/run_state.hpp"
#endif
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"

namespace cb::build::x86link {

namespace stdfs = std::filesystem;

#ifdef _WIN32

namespace {

const owide::Tool& tool() {
    static const owide::Tool t{"x86link", "linker", &IDEInitDLL, &IDEPassInitInfo, &IDEFiniDLL, &IDERunYourSelf, &IdeMsgFormat};
    return t;
}

}  // namespace

bool available() { return true; }

Run link(const std::vector<std::string>& args, const stdfs::path& folder, const std::map<std::string, std::string>& environment) {
    std::map<std::string, std::string> env = environment;
    // wlink.exe reads its system definitions from wlink.lnk beside itself (found through PATH: cmdline.c, FindPath); in
    // this program that file is OpenWatcom's, <WATCOM>/binnt64/wlink.lnk, named through WLINK_LNK unless the run names one
    if (!owide::environment_value(environment, "WLINK_LNK")) {
        if (const auto watcom = owide::environment_value(environment, "WATCOM")) {
            for (const char* bin : {"binnt64", "binnt"}) {
                const stdfs::path lnk = fs::from_text(*watcom) / bin / "wlink.lnk";
                std::error_code ec;
                if (stdfs::is_regular_file(lnk, ec)) {
                    env["WLINK_LNK"] = fs::to_text(lnk);
                    break;
                }
            }
        }
    }
    // the command line wlink.exe would have after its own name (maindrv.c: _bgetcmd), and never empty (an empty one makes
    // wlink read the process's own command line)
    std::string command = process::command_line(args);
    if (command.empty()) command = " ";
    const struct End {   // (what the link kept goes with it, on the thread that made it)
        ~End() {
            ::cb::x86link::directives::end_link();   // (before the link it names)
            cb_wlink::RunState::end_run();
        }
    } end;
    return owide::run(tool(), command, folder, env);
}

void install() {
    auto run = [](const std::vector<std::string>& args, const stdfs::path& folder, const std::map<std::string, std::string>& env) {
        return link(args, folder, env);
    };
    owide::install("CB_WLINK", {{"wlink.exe", run}, {"wlink", run}});
}

#else

bool available() { return false; }

void install() {}

Run link(const std::vector<std::string>&, const stdfs::path&, const std::map<std::string, std::string>&) {
    throw Error("x86link: the in-process linker is built on Windows only");
}

#endif

}  // namespace cb::build::x86link
