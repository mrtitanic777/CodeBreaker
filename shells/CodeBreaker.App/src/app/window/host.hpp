// app/window/host.hpp -- what the CodeBreaker window asks of the system it runs on, and the names of what the system tells it.
//
// WwApp (app.hpp) is the window: its pages, what a click or a key does, and the work it starts. Host is the frame it lives in: a Win32 window
// (app/Windows/window_host_win.cpp) or an X11 one (app/Posix/window_host_x11.cpp). Positions are DIPs (1/96 inch) from the window's top left.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "app/notify.hpp"

namespace cb::app::window {

// A key pressed: a letter or digit is its capital's code ('K', '4'); the others are these.
using Key = int;
inline constexpr Key kKeyNone = 0, kKeyEscape = 0x100, kKeyEnter = 0x101, kKeySpace = 0x102, kKeyTab = 0x103, kKeyBack = 0x104, kKeyDelete = 0x105,
                     kKeyLeft = 0x106, kKeyRight = 0x107, kKeyUp = 0x108, kKeyDown = 0x109, kKeyHome = 0x10A, kKeyEnd = 0x10B, kKeyPageUp = 0x10C,
                     kKeyPageDown = 0x10D, kKeyF4 = 0x10E, kKeyComma = 0x10F;

// What a worker thread tells the window.
enum class Message : std::uint8_t { Progress, Finished, BoardProgress, BoardDone, BoardLeaders, Update };

// The window's button in the taskbar: nothing, a moving bar, a bar at a percentage, or the red bar of a failure.
enum class TaskbarState : std::uint8_t { None, Indeterminate, Normal, Error };

struct FileKind {
    std::string name;                    // "Disc images"
    std::vector<std::string> endings;    // ".iso", ".img"; none: every file
};

class Host {
public:
    virtual ~Host() = default;

    virtual float width() const = 0;    // of what is drawn
    virtual float height() const = 0;
    virtual void invalidate() = 0;      // draw the window again soon
    virtual void draw_now() = 0;        // what was invalidated, before something that takes long
    virtual void set_timer(int id, int milliseconds) = 0;   // until stop_timer
    virtual void stop_timer(int id) = 0;
    virtual void post(Message message) = 0;   // from any thread

    virtual void capture(bool on) = 0;  // the mouse is this window's until its button is released
    virtual bool shift_down() const = 0;
    virtual float drag_distance() const = 0;   // how far the mouse moves before a press is a drag

    virtual void minimize() = 0;
    virtual void maximize_or_restore() = 0;
    virtual void close() = 0;
    virtual void show_system_menu(float x, float y) = 0;
    virtual void come_forward() = 0;
    virtual bool minimized() const = 0;
    virtual bool in_front() const = 0;
    virtual void set_title(const std::string& title) = 0;
    virtual bool backdrop() const = 0;  // whether the system draws one behind the window
    virtual bool rounded_corners() const = 0;   // whether the window draws its own: a system that rounds windows does it itself
    virtual void theme_applied(bool dark) = 0;

    virtual void set_clipboard(const std::string& text) = 0;
    virtual std::optional<std::string> clipboard() = 0;
    virtual void open(const std::string& what) = 0;   // a file, a folder or a web address, with the program the person has for it
    virtual void show_in_folder(const std::filesystem::path& file) = 0;
    // The system's pickers; nothing when the person cancels.
    virtual std::vector<std::filesystem::path> choose_files(const std::string& title, const std::vector<FileKind>& kinds, bool several) = 0;
    virtual std::filesystem::path choose_folder(const std::string& title) = 0;
    virtual void drag_folder(const std::filesystem::path& folder) = 0;   // out of the window; returns when the drag ends

    virtual void set_taskbar(TaskbarState state, int percent) = 0;
    virtual void notify(const notify::Message& message) = 0;   // (a click on it comes back as WwApp::on_notification)
};

// What the person has set in their system.
bool system_animations();             // off: nothing in the window moves on its own
bool system_dark();
std::uint32_t system_accent(bool dark);   // 0xRRGGBB for a filled button in that theme; 0: the design's own blue

// Whether this session has a screen to open a window on.
bool window_possible();
// Opens the window, `file` or `board` in it. `in_process`: this process is the window's own; otherwise a system may give it one and return at once.
struct WindowStart {
    std::string file, board;
    bool in_process = false, updated = false;
};
int open_window(const WindowStart& start);
// Another CodeBreaker, not tied to this process, that opens the window.
bool start_window_process(const WindowStart& start);
[[noreturn]] void end_process(int code);
// `codebreaker app` with words that only this system's window uses, to itself (Linux: `--pick`, a file picker in a process of its own): the exit
// code, or none when they are not that.
std::optional<int> system_command(std::span<const std::string> args);

}  // namespace cb::app::window
