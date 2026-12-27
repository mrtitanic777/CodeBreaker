// app/window.hpp -- the CodeBreaker window: `codebreaker` with no command, and `codebreaker app`.
//
//     codebreaker                                      the window (drop a file, get its source code)
//     codebreaker app                                  the same
//     codebreaker app --screenshot OUT.png [--state idle|working|done|unsupported|failed|language|translating|tools|settings|recent|batch|preview|dragout|board|board-expanded|board-flow|board-trace|board-library|board-library-hover|board-library-function|board-empty|board-scanning] [--board KEPT-FOLDER] [--theme light|dark] [--size WxH]
//                                                      render the real window to a PNG instead of showing it (review, and the gate's UI test)
//     codebreaker app --board IMAGE                    the window, on the Board page, with this disc image laid out as cards (board.hpp)
//     codebreaker app --board-scan IMAGE [--board-out FOLDER]   the same board with no window: extract or reload it and print the real counts
//     codebreaker app --board-batch N --board-out FOLDER    convert the next N binaries, what really ran first, keeping each real result
//     codebreaker app --board-trace TRACE --board-trace-disk IMAGE --board-out FOLDER   keep a measured run (Win95VM's calltrace) with the board
//
// The window is the same on every system: its pages, its events and its drawing are src/app/window/ (window/app.hpp), on what a system gives it: a
// frame (window/host.hpp) and something to draw on (window/canvas.hpp). On Windows those are plain Win32 with the DWM caption and Mica backdrop, and
// Direct2D or GDI+ (src/app/Windows/); on Linux an X11 window drawn with Cairo and Pango (src/app/Posix/). It follows the system's accent colour and
// theme. It runs the conversion pipeline of convert.hpp on a worker thread, one file after another when several are
// dropped (batch_queue.hpp); the Source card previews the output folder (source_preview.hpp), the Program card lists recent conversions (recent.hpp), the
// output folder can be dragged out, and the taskbar button and a notification (notify.hpp) follow a run. A build
// without a window (Linux without the desktop libraries) says so and returns 2.
#pragma once

#include <span>
#include <string>

namespace cb::app::window {

// Whether there is a window to open here: a build that has one, and a screen.
bool available();

// The words after `app` (none: the window). The exit code. Started with no command from an Explorer shortcut (the only process on its console)
// it hides its console and runs the window; started with no command from a terminal it starts a detached copy of itself and returns at once.
int run(std::span<const std::string> args, bool no_command_given);

}  // namespace cb::app::window
