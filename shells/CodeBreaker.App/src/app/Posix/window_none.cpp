// app/Posix/window_none.cpp -- the window of a CodeBreaker built without X11's, Cairo's and Pango's development files: there is none (cmake/Build.cmake).
#include <cstdlib>

#include "app/window/canvas.hpp"
#include "app/window/host.hpp"
#include "core/error.hpp"
#include "core/log.hpp"

namespace cb::app::window {

std::unique_ptr<Graphics> make_graphics() { return nullptr; }
bool system_animations() { return true; }
bool system_dark() { return false; }
std::uint32_t system_accent(bool) { return 0; }
bool window_possible() { return false; }
std::optional<int> system_command(std::span<const std::string>) { return std::nullopt; }

int open_window(const WindowStart&) {
    err_text("codebreaker: this build has no window; use `codebreaker convert FILE` on this system\n");
    return kExitUsage;
}
bool start_window_process(const WindowStart&) { return false; }
void end_process(int code) { std::_Exit(code); }

}  // namespace cb::app::window
