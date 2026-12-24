// app/Windows/window_win_entry.cpp -- `codebreaker app`: its command line, and the window (or the picture of it) it makes.
// cb-unity: alone
#include "app/Windows/window_win_app.hpp"

namespace cb::app::window {

namespace native {

// A copy of this program that has no console, running the window.
bool ww_start_detached_copy(const std::string& file, const std::string& board, bool updated) {
    wchar_t exe[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    std::wstring command = L"\"" + std::wstring(exe) + L"\" app --in-process" + (updated ? L" --updated" : L"") + (board.empty() ? std::wstring() : L" --board \"" + widen(board) + L"\"") + (file.empty() ? std::wstring() : L" \"" + widen(file) + L"\"");
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

}  // namespace native

using namespace native;

// The window needs something to draw with: Direct2D or GDI+ (every Windows from XP on).
bool available() {
    static const bool there = make_graphics() != nullptr;
    return there;
}

// What `codebreaker app` says for --help (on stdout, exit 0) and for a mistake in its command line (on stderr, exit 2).
constexpr const char* kWwAppUsage = "usage: codebreaker app [FILE] [--screenshot OUT.png [--state welcome|idle|working|done|unsupported|failed|language|translating|tools|settings|advanced|recent|batch|preview|dragout|functions|check|compare|palette|update|update-working|board|board-expanded|board-flow|board-trace|board-library|board-library-hover|board-library-function|board-filter|board-inspect|board-hover|board-orphans|board-history|board-leaders|board-leaders-compare|board-leaders-bytes|board-leaders-search|board-compare|board-c-identical|board-c-near|board-c-nocompile|board-c-unscored|board-deck|board-empty|board-scanning] [--board FOLDER] [--theme light|dark] [--size WxH] [--scale N]] [--board IMAGE] [--board-scan IMAGE [--board-out FOLDER]] [--board-trace TRACE --board-trace-disk IMAGE --board-out FOLDER]\n";

int run(std::span<const std::string> args, bool no_command_given) {
    (void)no_command_given;
    WwShot shot;
    bool screenshot = false, in_process = false, updated = false;
    std::string open_file, open_board_image, board_scan, board_out, board_trace, board_trace_disk, board_batch, board_jobs, board_one;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        const auto value = [&]() -> std::string { return i + 1 < args.size() ? args[++i] : std::string(); };
        if (a == "--screenshot") {
            screenshot = true;
            shot.path = value();
        } else if (a == "--state") {
            shot.state = value();
        } else if (a == "--theme") {
            shot.theme = value();
        } else if (a == "--size") {
            const std::string v = value();
            const std::size_t x = v.find('x');
            if (x == std::string::npos) {
                err_text("codebreaker app: --size takes WIDTHxHEIGHT\n");
                return kExitUsage;
            }
            shot.width = static_cast<float>(std::atoi(v.substr(0, x).c_str()));
            shot.height = static_cast<float>(std::atoi(v.substr(x + 1).c_str()));
        } else if (a == "--scale") {
            shot.scale = static_cast<float>(std::atof(value().c_str()));
        } else if (a == "--board") {   // the window opens on the Board page with this image; with --screenshot, the kept board in this folder
            open_board_image = value();
            shot.board_root = open_board_image;
        } else if (a == "--board-focus") {
            shot.board_focus = value();
        } else if (a == "--board-width") {
            shot.board_width = value();
        } else if (a == "--board-scan") {
            board_scan = value();
        } else if (a == "--board-out") {
            board_out = value();
        } else if (a == "--board-batch") {
            board_batch = value();
        } else if (a == "--board-jobs") {
            board_jobs = value();
        } else if (a == "--board-convert-one") {
            board_one = value();
        } else if (a == "--board-trace") {
            board_trace = value();
        } else if (a == "--board-trace-disk") {
            board_trace_disk = value();
        } else if (a == "--in-process") {
            in_process = true;
        } else if (a == "--updated") {   // (the old version starts the new one with it)
            updated = true;
        } else if (a == "--help" || a == "-h") {
            out_text(kWwAppUsage);
            return kExitOk;
        } else if (!a.starts_with("--") && open_file.empty()) {
            open_file = a;
        } else {
            err_text(kWwAppUsage);
            return kExitUsage;
        }
    }
    if (!board_one.empty()) return ww_board_convert_one(board_one, board_out);
    if (!board_batch.empty()) return ww_board_batch(static_cast<std::size_t>(std::atoi(board_batch.c_str())), board_out, board_jobs.empty() ? 4 : static_cast<std::size_t>(std::max(1, std::atoi(board_jobs.c_str()))));
    if (!board_trace.empty()) return ww_board_trace(board_trace, board_trace_disk, board_out);
    if (!board_scan.empty()) return ww_board_scan(fs::from_text(board_scan), board_out);
    if (screenshot) {
        if (shot.path.empty() || shot.width < 200 || shot.height < 200 || shot.scale < 0.5f || shot.scale > 4.0f) {
            err_text("codebreaker app: --screenshot needs a file name; --size at least 200x200; --scale between 0.5 and 4\n");
            return kExitUsage;
        }
        return ww_screenshot(shot);
    }
    {
        // Started from Explorer or a shortcut (the only process on its console): the console goes away and the window runs here. Started from a
        // terminal: the window runs in a detached copy and the prompt comes back at once.
        DWORD ids[4] = {};
        const DWORD attached = GetConsoleProcessList(ids, static_cast<DWORD>(std::size(ids)));
        if (attached >= 2 && !in_process) {
            if (ww_start_detached_copy(open_file, open_board_image)) return kExitOk;
        } else if (attached == 1) {
            ShowWindow(GetConsoleWindow(), SW_HIDE);
            FreeConsole();
        }
    }
    WwApp app;
    if (updated) app.say_updated();
    if (!open_file.empty()) app.open_at_start(fs::from_text(open_file));
    if (!open_board_image.empty()) app.open_board_at_start(fs::from_text(open_board_image));
    return app.run();
}

}  // namespace cb::app::window
