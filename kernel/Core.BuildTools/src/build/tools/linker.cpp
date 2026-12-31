// build/tools/linker.cpp -- see tools.hpp. The host side of wlink's IDE interface (support/watcom/h/idedll.h), as
// wlink.exe's own driver is (support/watcom/c/idedrv.c with maindrv.c): init, pass the init info, run once with the command
// line, fini; messages through the same callbacks, formatted by the same IdeMsgFormat. The host is ide_host.cpp (the compilers' too).
#include <optional>
#include <system_error>

#include "build/tools.hpp"
#include "build/tools/ide_host.hpp"
namespace cb_wlink { struct Link; }
namespace cb::x86link::directives {
void end_link();       // (directives/state.cpp: its header needs wlink's own)
void abandon_link();
}
#include "build/x86link/link/run_state.hpp"
#include "build/link/linker.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"

namespace cb::build::tools {

namespace stdfs = std::filesystem;

namespace {

const owide::Tool& tool() {
    static const owide::Tool t{"x86link", "linker", &IDEInitDLL, &IDEPassInitInfo, &IDEFiniDLL, &IDERunYourSelf, &IdeMsgFormat};
    return t;
}

}  // namespace

Run link(const std::vector<std::string>& args, const stdfs::path& folder, const Environment& environment) {
    // Our own linker, build/link, unless x86link is asked for.
    if (owide::environment_value(environment, "CB_WLINK").value_or("") != "x86link") {
        const std::string said = owide::environment_value(environment, "LIB").value_or("");
        std::vector<std::string> folders;
        for (const std::string_view f : text::split(said, ';'))
            if (!f.empty()) folders.emplace_back(f);
        return linking::link(args, folder, folders);
    }
    Environment variables = environment;
    // wlink.exe reads its system definitions from wlink.lnk beside itself (found through PATH: cmdline.c, FindPath); in
    // this program that file is OpenWatcom's, <WATCOM>/binnt64/wlink.lnk, named through WLINK_LNK unless the run names one
    if (!owide::environment_value(environment, "WLINK_LNK")) {
        if (const auto watcom = owide::environment_value(environment, "WATCOM")) {
            for (const char* bin : {"binnt64", "binnt", "binl64", "binl"}) {
                const stdfs::path lnk = fs::from_text(*watcom) / bin / "wlink.lnk";
                std::error_code ec;
                if (stdfs::is_regular_file(lnk, ec)) {
                    variables["WLINK_LNK"] = fs::to_text(lnk);
                    break;
                }
            }
        }
    }
    // the command line wlink.exe would have after its own name (maindrv.c: _bgetcmd), and never empty (an empty one makes
    // wlink read the process's own command line)
    std::string command = process::command_line(args);
    if (command.empty()) command = " ";
    const auto end = [] {   // (what the link kept goes with it, on the thread that made it)
        ::cb::x86link::directives::end_link();   // (before the link it names)
        cb_wlink::RunState::end_run();
    };
    try {
        Run done = owide::run(tool(), command, folder, variables);
        end();
        return done;
    } catch (...) {   // (a crash is none of these: abandon_link)
        end();
        throw;
    }
}

void abandon_link() {
    ::cb::x86link::directives::abandon_link();
    cb_wlink::RunState::abandon_run();
}

}  // namespace cb::build::tools
