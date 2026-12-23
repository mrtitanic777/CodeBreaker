// app/program.cpp -- see program.hpp. It runs every command of the command table, and hosts the worker processes of the lane kit and of analyze (it launches ITSELF as the worker: host_hook.cpp).
//
//     codebreaker [--corpus NAME] <command> [arguments]
//     codebreaker                 no command: the window (app/window.hpp); `app` likewise
//
// One program, console subsystem: with arguments it is the command line (output, errors and exit codes as ever, so it pipes); with none it is
// the Windows app, which hides the console it was started with (window_win.cpp).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "app/program.hpp"
#include "app/crash_report.hpp"

#include "app/commands.hpp"
#include "app/native_commands.hpp"
#include "app/window.hpp"
#include "base/config.hpp"
#include "build/capture.hpp"
#include "build/x86cc/x86cc.hpp"
#include "formats/pklite.hpp"
#include "build/x86link/x86link.hpp"
#include "core/fs.hpp"
#include "decompile/capstone_provider.hpp"

extern "C" int cb_host_main_hook(int argc, char** argv);

namespace {

// With no work folder (and no "state" setting), what a command makes of a file it is given goes beside that file:
// <folder>/<name>-codebreaker/ (Logan, 2026-11-20). The first argument that names a file decides.
void state_beside_input(const std::vector<std::string>& args) {
    const cb::config::Config& config = cb::config::current();
    if (config.work_folder() || config.path("state")) return;
    for (const std::string& a : args) {
        if (a.empty() || a[0] == '-') continue;
        std::error_code ec;
        const std::filesystem::path p = cb::fs::from_text(a);
        if (!std::filesystem::is_regular_file(p, ec)) continue;
        const std::filesystem::path beside = std::filesystem::absolute(p, ec).parent_path() / (p.stem().string() + "-codebreaker");
        // a file in a folder that cannot be written (C:\Windows\System32, a disc): the checkout's work/state instead
        std::filesystem::create_directories(beside, ec);
        if (ec) return;
        cb::fs::set_env("CB_STATE", cb::fs::to_text(beside));
        return;
    }
}

}  // namespace

int cb::app::run_program(int argc, char** argv, const std::function<void(CommandTable&)>& add_commands) {
    cb::app::report_crashes();
    cb::build::pklite::install();    // PKLITE programs are read from their streams
    cb::build::x86link::install();   // wlink runs in this program (x86link), not as wlink.exe
    cb::decompile::install_capstone_provider();   // the Capstone API is answered by CodeBreaker's own disassembler
    cb::build::x86cc::install();     // and wcc / wcc386 (x86cc), not as wcc.exe / wcc386.exe
    cb::build::capture::install();   // CB_WLINK_CAPTURE / CB_WCC_CAPTURE: keep the cases of those tools (nothing when neither is set)
    if (const int code = cb_host_main_hook(argc, argv); code >= 0) return code;   // a worker process: its share, then exit

    std::vector<std::string> args(argv + 1, argv + argc);
    bool has_command = false;   // a word that is not `--corpus NAME`
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--corpus") { ++i; continue; }
        has_command = true;
        break;
    }
    // no command: the window
    if (!has_command && cb::app::window::available()) return cb::app::window::run({}, true);
    // no command, help, or a word that is no command: the table prints the catalog or the usage
    state_beside_input(args);
    return cb::app::run_native_command(args, add_commands);
}
