// app/Posix/window_host_x11.hpp -- the frame of the CodeBreaker window on Linux: a Host (app/window/host.hpp) that is an X11 window.
//
// It works on X11 desktops and, through XWayland, on Wayland ones. As on Windows the title bar is the window's own: the window asks for no frame,
// and hands moving and resizing to the window manager. Where windows are composed it rounds its own corners and draws its own shadow, in a margin
// the window manager is told of (_GTK_FRAME_EXTENTS).
//
//     window_host_x11.cpp        the window, its loop, and what the mouse and the keyboard do
//     window_exchange_x11.cpp    what goes between programs: the clipboard, files dropped on the window, the folder dragged out
#pragma once

#include "app/Posix/desktop_libraries.hpp"
#include "app/Posix/window_canvas_cairo.hpp"
#include "app/Posix/window_shell_posix.hpp"

#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "app/window/app.hpp"

namespace cb::app::window {

class X11Host final : public Host {
public:
    X11Host(const X11Library& x11, Display* display);
    ~X11Host() override;

    ui::WwApp& app() { return app_; }
    int run();

    float width() const override { return static_cast<float>(width_) / scale_ - 2 * margin_; }
    float height() const override { return static_cast<float>(height_) / scale_ - 2 * margin_; }
    void invalidate() override { dirty_ = true; }
    void draw_now() override;
    void set_timer(int id, int milliseconds) override;
    void stop_timer(int id) override { timers_.erase(id); }
    void post(Message message) override;

    void capture(bool on) override { captured_ = on; }
    bool shift_down() const override { return shift_; }
    float drag_distance() const override { return 4; }

    void minimize() override;
    void maximize_or_restore() override;
    void close() override;
    void show_system_menu(float x, float y) override;
    void come_forward() override;
    bool minimized() const override { return minimized_; }
    bool in_front() const override { return focused_; }
    void set_title(const std::string& title) override;
    bool backdrop() const override { return false; }
    bool rounded_corners() const override { return rounded_ && !maximized_; }
    void theme_applied(bool) override {}

    void set_clipboard(const std::string& text) override;
    std::optional<std::string> clipboard() override;
    void open(const std::string& what) override { desktop::open(what); }
    void show_in_folder(const std::filesystem::path& file) override;
    std::vector<std::filesystem::path> choose_files(const std::string& title, const std::vector<FileKind>& kinds, bool several) override { return pick(title, kinds, several, false); }
    std::filesystem::path choose_folder(const std::string& title) override;
    void drag_folder(const std::filesystem::path& folder) override;

    void set_taskbar(TaskbarState state, int percent) override;
    void notify(const notify::Message& message) override;

private:
    using Clock = std::chrono::steady_clock;
    struct Timer {
        std::chrono::milliseconds every{};
        Clock::time_point next;
    };
    // A program whose output is awaited.
    struct Listener {
        desktop::Child child;
        std::string output;
        std::function<void()> on_output;                       // each time there is some
        std::function<void(const std::string&, int)> on_end;   // all of it, and the exit code
    };
    // Files over the window, or being dropped on it (the XDND protocol: this window is the target).
    struct Incoming {
        ::Window source = 0;
        bool files = false, acceptable = false;
    };
    // The folder dragged out of the window (this window is the source).
    struct Outgoing {
        std::string uri;
        ::Window target = 0;       // the window under the pointer that takes drops, and
        ::Window target_proxy = 0; // the one its messages go to
        bool active = false, accepted = false, waiting = false, dropped = false;
        int x = 0, y = 0;
        Clock::time_point give_up;
    };

    // ---- window_host_x11.cpp
    Atom atom(const char* name);
    bool create_window();
    void set_icon();
    void tell_frame();
    void read_scale();
    std::vector<unsigned long> property(::Window window, Atom name, Atom type) const;
    std::string text_property(::Window window, Atom name) const;
    bool wm_can(const char* name);
    void ask_wm(const char* type, long a, long b = 0, long c = 0, long d = 0, long e = 0);
    void step();                       // waits for something to happen, and does it
    void handle(XEvent& event);
    void run_timers();
    void deliver_messages();
    void paint();
    void listen(const std::vector<std::string>& argv, std::function<void()> on_output, std::function<void(const std::string&, int)> on_end);
    std::vector<std::filesystem::path> pick(const std::string& title, const std::vector<FileKind>& kinds, bool several, bool folder);
    void on_configure(const XConfigureEvent& e);
    void on_state();
    void on_focus(bool focused);
    void on_button(const XButtonEvent& e, bool down);
    void on_left(const XButtonEvent& e, float x, float y);
    void on_motion(const XMotionEvent& e);
    void on_key(XKeyEvent& e);
    void hover(float x, float y);
    void set_cursor(unsigned shape);
    int edge_at(int x, int y) const;   // a _NET_WM_MOVERESIZE direction, or -1
    void move_or_resize(int root_x, int root_y, int direction);
    float x_of(int x) const { return static_cast<float>(x) / scale_ - margin_; }
    float y_of(int y) const { return static_cast<float>(y) / scale_ - margin_; }

    // ---- window_exchange_x11.cpp
    void send(::Window to, ::Window about, Atom type, long a, long b = 0, long c = 0, long d = 0, long e = 0);
    void on_selection_request(const XSelectionRequestEvent& e);
    std::optional<std::string> take_selection(Atom selection, Atom target, Time time);
    bool wait_event(int type, XEvent& event, int milliseconds);
    void keep_clipboard();             // the clipboard's text, to the desktop's clipboard manager as the window goes
    void on_drag_enter(const XClientMessageEvent& e);
    void on_drag_position(const XClientMessageEvent& e);
    void on_drag_drop(const XClientMessageEvent& e);
    bool on_drag_out(XEvent& e);       // an event of the drag under way
    void find_target(int root_x, int root_y, Time time);
    void end_drag_out(bool cancelled, Time time);
    bool on_client_message(const XClientMessageEvent& e);

    const X11Library& x_;
    Display* display_;
    ::Window root_ = 0, window_ = 0;
    Visual* visual_ = nullptr;
    XIM input_method_ = nullptr;
    XIC input_ = nullptr;
    std::map<std::string, Atom> atoms_;
    std::set<unsigned long> supported_;            // what the window manager can do
    std::map<unsigned, Cursor> cursors_;
    unsigned cursor_ = 0;
    int width_ = 0, height_ = 0;                   // the window's, in pixels, its margin too
    float scale_ = 1, margin_ = 0, full_margin_ = 0;
    bool rounded_ = false, maximized_ = false, minimized_ = false, focused_ = false;
    bool dirty_ = true, resized_ = false, done_ = false, modal_ = false, captured_ = false, shift_ = false, button_down_ = false;
    std::set<unsigned> keys_down_;
    bool caption_pressed_ = false;                 // the title bar was pressed: moving the mouse moves the window
    int press_x_ = 0, press_y_ = 0;
    Time last_press_ = 0, last_time_ = 0;

    ui::WwApp app_;
    std::unique_ptr<WindowCanvas> canvas_;         // (after the app, whose painter's graphics it is drawn with)
    std::map<int, Timer> timers_;
    int wake_[2] = {-1, -1};                       // a pipe: post() from another thread wakes the loop
    std::mutex posted_lock_;
    std::deque<Message> posted_;
    bool close_asked_ = false;
    std::vector<std::unique_ptr<Listener>> listeners_;
    std::string clipboard_text_;
    Incoming incoming_;
    Outgoing outgoing_;
};

}  // namespace cb::app::window
