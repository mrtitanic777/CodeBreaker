// app/window/entry.cpp -- `codebreaker app`: its command line, and the window (or the picture of it) it makes.
// cb-unity: alone
#include "app/window/app.hpp"

namespace cb::app::window {

using namespace ui;

// The window needs a screen, and something to draw with.
bool available() {
    static const bool there = window_possible() && make_graphics() != nullptr;
    return there;
}

// What `codebreaker app` says for --help (on stdout, exit 0) and for a mistake in its command line (on stderr, exit 2).
constexpr const char* kWwAppUsage = "usage: codebreaker app [FILE] [--screenshot OUT.png [--state welcome|idle|working|done|unsupported|failed|language|translating|tools|settings|advanced|recent|batch|preview|dragout|functions|check|compare|palette|update|update-working|board|board-expanded|board-flow|board-trace|board-library|board-library-hover|board-library-function|board-filter|board-inspect|board-hover|board-orphans|board-history|board-leaders|board-leaders-compare|board-leaders-bytes|board-leaders-search|board-compare|board-c-identical|board-c-near|board-c-nocompile|board-c-unscored|board-deck|board-empty|board-scanning] [--board FOLDER] [--theme light|dark] [--size WxH] [--scale N]] [--board IMAGE] [--board-scan IMAGE [--board-out FOLDER]] [--board-trace TRACE --board-trace-disk IMAGE --board-out FOLDER]\n";

int run(std::span<const std::string> args, bool no_command_given) {
    (void)no_command_given;
    if (const std::optional<int> done = system_command(args)) return *done;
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
    return open_window({open_file, open_board_image, in_process, updated});
}

}  // namespace cb::app::window
