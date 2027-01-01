// app/program.cpp -- see program.hpp. It runs every command of the command table, and hosts the worker processes of the lane kit and of analyze (it launches ITSELF as the worker: host_hook.cpp).
//
//     codebreaker [--corpus NAME] <command> [arguments]
//     codebreaker                 no command: the window (app/window.hpp); `app` likewise
//
// One program, console subsystem: with arguments it is the command line (output, errors and exit codes as ever, so it pipes); with none it is
// the Windows app, which hides the console it was started with (Windows/window_host_win.cpp).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "app/program.hpp"
#include "app/crash_report.hpp"

#include "app/commands.hpp"
#include "app/native_commands.hpp"
#include "app/run_log.hpp"
#include "app/window.hpp"
#include "base/config.hpp"
#include "build/capture.hpp"
#include "build/x86cc/x86cc.hpp"
#include "formats/pklite.hpp"
#include "build/x86link/x86link.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/parts.hpp"
#include "core/sys.hpp"
#include "decompile/capstone_provider.hpp"

extern "C" int cb_host_main_hook(int argc, char** argv);

namespace {

// Where the one program puts what it converts: on the desktop, each program in a folder of its own (Logan, 2027-01-01); CodeBreaker/converted in the
// user's own folder when there is no desktop.
std::filesystem::path converted_for(const std::filesystem::path& user) {
    const std::filesystem::path desktop = cb::sys::desktop();
    return desktop.empty() ? user / "CodeBreaker" / "converted" : desktop;
}

// On a write-protected USB stick or a disc, what CodeBreaker makes goes to the user's own folders instead of beside it: its state into CodeBreaker,
// what it converts where converted_for says.
void results_off_a_locked_disk() {
    const cb::config::Config& config = cb::config::current();
    if (config.work_folder() || (config.path("state") && config.path("converted"))) return;
    std::error_code ec;
    std::filesystem::path place = config.checkout_root() / "work";
    while (!std::filesystem::is_directory(place, ec) && place.has_relative_path()) place = place.parent_path();
    const std::filesystem::path trial = place / ("trial-" + cb::fs::unique_suffix());   // (tried: a locked disk does not say so in its attributes)
    if (std::ofstream(trial, std::ios::binary).is_open()) {
        std::filesystem::remove(trial, ec);
        // (the one program's home is a folder nobody looks into: what it converts goes where the user finds it; on a stick it stays on the stick)
        if (cb::parts::home().folder.empty() || cb::parts::home().travels || config.path("converted")) return;
        if (const auto user = cb::env::path(cb::sys::kWindows ? "USERPROFILE" : "HOME")) cb::fs::set_env("CB_CONVERTED", cb::fs::to_text(converted_for(*user)));
        return;
    }
    const auto user = cb::env::path("USERPROFILE");
    if (!user) return;
    const std::filesystem::path own = *user / "CodeBreaker";
    if (!config.path("state")) cb::fs::set_env("CB_STATE", cb::fs::to_text(own / "state"));
    if (!config.path("converted")) cb::fs::set_env("CB_CONVERTED", cb::fs::to_text(converted_for(*user)));
}

// With no work folder (and no "state" setting), what a command makes of a file it is given goes beside that file:
// <folder>/<name>-codebreaker/ (Logan, 2026-11-20). The first argument that names a file decides.
void state_beside_input(const std::vector<std::string>& args) {
    const cb::config::Config& config = cb::config::current();
    if (config.work_folder() || config.path("state")) return;
    if (!args.empty() && args[0] == "update") return;   // (its files are CodeBreaker's own, a package's Core.dll: nothing is made of them)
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
    cb::log::init_from_env();   // CB_LOG, CB_LOG_TIME
    cb::build::pklite::install();    // PKLITE programs are read from their streams
    cb::build::x86link::install();   // wlink runs in this program (x86link), not as wlink.exe
    cb::decompile::install_capstone_provider();   // the Capstone API is answered by CodeBreaker's own disassembler
    cb::build::x86cc::install();     // and wcc / wcc386 (x86cc), not as wcc.exe / wcc386.exe
    cb::build::capture::install();   // CB_WLINK_CAPTURE / CB_WCC_CAPTURE: keep the cases of those tools (nothing when neither is set)
    // a process this program started writes to its log (a worker that crashes says so there); the first one settles where that is below
    if (cb::env::is_set("CB_LOG_FILE")) cb::app::open_run_log(cb::config::current());
    if (const int code = cb_host_main_hook(argc, argv); code >= 0) return code;   // a worker process: its share, then exit

    std::vector<std::string> args(argv + 1, argv + argc);
    bool has_command = false;   // a word that is not `--corpus NAME`
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--corpus") { ++i; continue; }
        has_command = true;
        break;
    }
    results_off_a_locked_disk();
    cb::app::open_run_log(cb::config::current());   // (before state_beside_input: one log, not one beside every file)
    const cb::app::RunRecord run(args);
    // no command: the window
    if (!has_command && cb::app::window::available()) return run.finish(cb::app::window::run({}, true));
    // no command, help, or a word that is no command: the table prints the catalog or the usage
    state_beside_input(args);
    return run.finish(cb::app::run_native_command(args, add_commands));
}
