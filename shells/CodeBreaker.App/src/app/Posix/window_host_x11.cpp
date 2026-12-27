// cb-unity: alone
// app/Posix/window_host_x11.cpp -- see window_host_x11.hpp.
#include "app/Posix/window_host_x11.hpp"

#include <X11/keysym.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <clocale>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"

namespace cb::app::window {

namespace {

using ui::Zone;

constexpr float kShadow = 20;        // DIPs of margin around a window that draws its own shadow
constexpr float kEdge = 6;           // how near to the window's edge the mouse resizes it
constexpr int kMove = 8;             // _NET_WM_MOVERESIZE_MOVE; 0 to 7 are the edges, from the top left clockwise
constexpr Time kDoubleClick = 400;   // milliseconds

// (a window that goes away while it is spoken to is an error here, and none to us)
int ignore_error(Display*, XErrorEvent*) { return 0; }

Key key_of(KeySym plain, KeySym shifted, KeySym effective) {
    switch (effective) {   // the number pad's, as Num Lock has it
        case XK_KP_Enter: return kKeyEnter;
        case XK_KP_Left: return kKeyLeft;
        case XK_KP_Right: return kKeyRight;
        case XK_KP_Up: return kKeyUp;
        case XK_KP_Down: return kKeyDown;
        case XK_KP_Home: return kKeyHome;
        case XK_KP_End: return kKeyEnd;
        case XK_KP_Page_Up: return kKeyPageUp;
        case XK_KP_Page_Down: return kKeyPageDown;
        case XK_KP_Delete: return kKeyDelete;
        default: break;
    }
    switch (plain) {
        case XK_Escape: return kKeyEscape;
        case XK_Return: return kKeyEnter;
        case XK_space: return kKeySpace;
        case XK_Tab: return kKeyTab;
        case XK_BackSpace: return kKeyBack;
        case XK_Delete: return kKeyDelete;
        case XK_Left: return kKeyLeft;
        case XK_Right: return kKeyRight;
        case XK_Up: return kKeyUp;
        case XK_Down: return kKeyDown;
        case XK_Home: return kKeyHome;
        case XK_End: return kKeyEnd;
        case XK_Page_Up: return kKeyPageUp;
        case XK_Page_Down: return kKeyPageDown;
        case XK_F4: return kKeyF4;
        case XK_comma: return kKeyComma;
        default: break;
    }
    if (plain >= XK_a && plain <= XK_z) return static_cast<Key>(plain - XK_a + 'A');
    if (plain >= XK_0 && plain <= XK_9) return static_cast<Key>(plain);
    if (shifted >= XK_0 && shifted <= XK_9) return static_cast<Key>(shifted);   // (a French keyboard's digits are with Shift)
    return kKeyNone;
}

unsigned cursor_of(int edge) {
    static constexpr std::array<unsigned, 8> kShapes = {XC_top_left_corner, XC_top_side, XC_top_right_corner, XC_right_side, XC_bottom_right_corner, XC_bottom_side, XC_bottom_left_corner, XC_left_side};
    return edge < 0 ? XC_left_ptr : kShapes[static_cast<std::size_t>(edge)];
}

Control button_of(Zone zone) {
    return zone == Zone::Close ? Control::CaptionClose : zone == Zone::Maximize ? Control::CaptionMaximize : zone == Zone::Minimize ? Control::CaptionMinimize : Control::None;
}

}  // namespace

X11Host::X11Host(const X11Library& x11, Display* display) : x_(x11), display_(display), root_(DefaultRootWindow(display)), app_(*this) {
    if (::pipe2(wake_, O_CLOEXEC | O_NONBLOCK) != 0) wake_[0] = wake_[1] = -1;
}

X11Host::~X11Host() {
    for (const auto& l : listeners_) desktop::stop(l->child);
    canvas_.reset();
    if (input_ != nullptr) x_.DestroyIC(input_);
    if (input_method_ != nullptr) x_.CloseIM(input_method_);
    x_.CloseDisplay(display_);
    for (const int end : wake_)
        if (end >= 0) ::close(end);
}

Atom X11Host::atom(const char* name) {
    Atom& a = atoms_[name];
    if (a == 0) a = x_.InternAtom(display_, name, False);
    return a;
}

std::vector<unsigned long> X11Host::property(::Window window, Atom name, Atom type) const {
    Atom actual = 0;
    int format = 0;
    unsigned long count = 0, left = 0;
    unsigned char* data = nullptr;
    std::vector<unsigned long> out;
    if (x_.GetWindowProperty(display_, window, name, 0, 1 << 20, False, type, &actual, &format, &count, &left, &data) == 0 && data != nullptr) {
        if (format == 32) out.assign(reinterpret_cast<unsigned long*>(data), reinterpret_cast<unsigned long*>(data) + count);   // (Xlib gives 32-bit values as longs)
        x_.Free(data);
    }
    return out;
}

std::string X11Host::text_property(::Window window, Atom name) const {
    Atom actual = 0;
    int format = 0;
    unsigned long count = 0, left = 0;
    unsigned char* data = nullptr;
    std::string out;
    if (x_.GetWindowProperty(display_, window, name, 0, 1 << 26, False, AnyPropertyType, &actual, &format, &count, &left, &data) == 0 && data != nullptr) {
        if (format == 8) out.assign(reinterpret_cast<const char*>(data), count);
        x_.Free(data);
    }
    return out;
}

bool X11Host::wm_can(const char* name) { return supported_.contains(atom(name)); }

// Asks the window manager for something about this window.
void X11Host::ask_wm(const char* type, long a, long b, long c, long d, long e) {
    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.window = window_;
    event.xclient.message_type = atom(type);
    event.xclient.format = 32;
    const long values[5] = {a, b, c, d, e};
    std::copy(std::begin(values), std::end(values), event.xclient.data.l);
    x_.SendEvent(display_, root_, False, SubstructureNotifyMask | SubstructureRedirectMask, &event);
    x_.Flush(display_);
}

// The desktop's size of things: Xft.dpi of its resources, which every desktop sets; else GDK_SCALE.
void X11Host::read_scale() {
    float scale = 1;
    const std::string resources = "\n" + text_property(root_, XA_RESOURCE_MANAGER);
    if (const std::size_t at = resources.find("\nXft.dpi:"); at != std::string::npos) scale = static_cast<float>(std::atof(resources.c_str() + at + 9)) / 96.0f;
    else if (const auto set = env::get("GDK_SCALE")) scale = static_cast<float>(std::atof(set->c_str()));
    scale_ = std::isfinite(scale) && scale > 0 ? std::clamp(scale, 0.5f, 4.0f) : 1.0f;
}

bool X11Host::create_window() {
    x_.SetErrorHandler(&ignore_error);
    for (const unsigned long a : property(root_, atom("_NET_SUPPORTED"), XA_ATOM)) supported_.insert(a);
    read_scale();
    const int screen = DefaultScreen(display_);
    int depth = DefaultDepth(display_, screen);
    visual_ = DefaultVisual(display_, screen);
    Colormap colors = DefaultColormap(display_, screen);
    // Windows are composed on the desktop (a Wayland one always does): the corners can be clear, and a shadow around the window seen through
    const std::string composer = "_NET_WM_CM_S" + std::to_string(screen);
    XVisualInfo clear{};
    if ((x_.GetSelectionOwner(display_, atom(composer.c_str())) != 0 || env::get("WAYLAND_DISPLAY")) && !env::flag("CB_NO_BACKDROP") && x_.MatchVisualInfo(display_, screen, 32, TrueColor, &clear) != 0) {
        rounded_ = true;
        visual_ = clear.visual;
        depth = clear.depth;
        colors = x_.CreateColormap(display_, root_, visual_, AllocNone);
        if (wm_can("_GTK_FRAME_EXTENTS")) full_margin_ = kShadow;
    }
    margin_ = full_margin_;

    // the design's size, no larger than the desktop
    int desk_x = 0, desk_y = 0, desk_width = DisplayWidth(display_, screen), desk_height = DisplayHeight(display_, screen);
    if (const std::vector<unsigned long> area = property(root_, atom("_NET_WORKAREA"), XA_CARDINAL); area.size() >= 4 && area[2] > 0 && area[3] > 0) {
        desk_x = static_cast<int>(area[0]);
        desk_y = static_cast<int>(area[1]);
        desk_width = static_cast<int>(area[2]);
        desk_height = static_cast<int>(area[3]);
    }
    const auto pixels = [&](float dips) { return static_cast<int>(std::lround(dips * scale_)); };
    width_ = std::min(desk_width, pixels(kDefaultWidth)) + 2 * pixels(margin_);
    height_ = std::min(desk_height, pixels(kDefaultHeight)) + 2 * pixels(margin_);
    XSetWindowAttributes looks{};
    looks.background_pixmap = 0;   // (none: the window is drawn whole, and nothing flashes before it)
    looks.border_pixel = 0;
    looks.colormap = colors;
    looks.bit_gravity = NorthWestGravity;
    looks.event_mask = KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | EnterWindowMask | LeaveWindowMask | ExposureMask | StructureNotifyMask | FocusChangeMask | PropertyChangeMask;
    window_ = x_.CreateWindow(display_, root_, desk_x + (desk_width - width_) / 2, desk_y + (desk_height - height_) / 2, static_cast<unsigned>(width_), static_cast<unsigned>(height_), 0, depth, InputOutput, visual_,
                              CWBackPixmap | CWBorderPixel | CWColormap | CWBitGravity | CWEventMask, &looks);
    if (window_ == 0) return false;
    x_.SelectInput(display_, root_, PropertyChangeMask);   // (its resources: the scale)

    char name[] = "codebreaker", kind[] = "CodeBreaker";
    XClassHint hint{name, kind};
    x_.SetClassHint(display_, window_, &hint);
    set_title("CodeBreaker");
    std::array<Atom, 2> protocols = {atom("WM_DELETE_WINDOW"), atom("_NET_WM_PING")};
    x_.SetWMProtocols(display_, window_, protocols.data(), static_cast<int>(protocols.size()));
    const auto put = [&](const char* property, Atom type, const std::vector<unsigned long>& values) {
        x_.ChangeProperty(display_, window_, atom(property), type, 32, PropModeReplace, reinterpret_cast<const unsigned char*>(values.data()), static_cast<int>(values.size()));
    };
    put("_MOTIF_WM_HINTS", atom("_MOTIF_WM_HINTS"), {2, 0, 0, 0, 0});   // no frame of the window manager's: the title bar is ours
    put("_NET_WM_WINDOW_TYPE", XA_ATOM, {atom("_NET_WM_WINDOW_TYPE_NORMAL")});
    put("_NET_WM_PID", XA_CARDINAL, {static_cast<unsigned long>(::getpid())});
    put("XdndAware", XA_ATOM, {5});
    set_icon();
    tell_frame();

    input_method_ = x_.OpenIM(display_, nullptr, nullptr, nullptr);
    if (input_method_ != nullptr)
        input_ = x_.CreateIC(input_method_, XNInputStyle, XIMPreeditNothing | XIMStatusNothing, XNClientWindow, window_, XNFocusWindow, window_, static_cast<char*>(nullptr));
    int kept = 0;
    x_.detectable_repeat(display_, True, &kept);   // (a key held down is presses without releases)
    set_cursor(XC_left_ptr);
    return true;
}

// The icon: the title bar's own, larger.
void X11Host::set_icon() {
    auto& graphics = static_cast<CairoGraphics&>(app_.painter().graphics());   // (make_graphics of window_canvas_cairo.cpp makes no other)
    std::vector<unsigned long> values;
    for (const unsigned size : {16u, 32u, 48u, 128u}) {
        const std::unique_ptr<Canvas> picture = graphics.picture_canvas(size, size);
        if (!picture) return;
        const float unit = static_cast<float>(size) / 16;
        picture->begin(unit);
        picture->clear();
        picture->set_color(ColorF(0.0f, 0.404f, 0.753f));   // 0067C0, the design's blue
        picture->fill_rectangle(EdgesF(0, 0, 16, 16), 4);
        picture->set_color(ColorF(1, 1, 1));
        picture->draw_rectangle(EdgesF(4, 4, 12, 12), 2, 2);
        if (!picture->end()) return;
        values.insert(values.end(), {size, size});
        for (const std::uint32_t p : graphics.pixels(*picture)) values.push_back(p);
    }
    x_.ChangeProperty(display_, window_, atom("_NET_WM_ICON"), XA_CARDINAL, 32, PropModeReplace, reinterpret_cast<const unsigned char*>(values.data()), static_cast<int>(values.size()));
}

// Tells the window manager how much of the window is shadow, and how small it can be.
void X11Host::tell_frame() {
    const auto pixels = [&](float dips) { return static_cast<unsigned long>(std::lround(dips * scale_)); };
    if (full_margin_ > 0) {
        const std::array<unsigned long, 4> extents = {pixels(margin_), pixels(margin_), pixels(margin_), pixels(margin_)};
        x_.ChangeProperty(display_, window_, atom("_GTK_FRAME_EXTENTS"), XA_CARDINAL, 32, PropModeReplace, reinterpret_cast<const unsigned char*>(extents.data()), 4);
    }
    XSizeHints hints{};
    hints.flags = PMinSize;
    hints.min_width = static_cast<int>(pixels(kMinWidth) + 2 * pixels(margin_));
    hints.min_height = static_cast<int>(pixels(kMinHeight) + 2 * pixels(margin_));
    x_.SetWMNormalHints(display_, window_, &hints);
}

void X11Host::set_title(const std::string& title) {
    x_.StoreName(display_, window_, title.c_str());
    x_.ChangeProperty(display_, window_, atom("_NET_WM_NAME"), atom("UTF8_STRING"), 8, PropModeReplace, reinterpret_cast<const unsigned char*>(title.data()), static_cast<int>(title.size()));
}

int X11Host::run() {
    if (!app_.prepare() || !create_window()) return kWwExitCannotStart;
    app_.created();
    app_.resized(false);
    app_.before_shown();
    x_.MapWindow(display_, window_);
    app_.shown();
    if (const std::vector<std::string> watcher = desktop::look_watcher(); !watcher.empty())   // the theme or the accent colour changes: follow it live
        listen(watcher, [this] {
            desktop::read_look();
            app_.appearance_changed();
        }, nullptr);
    while (!done_) step();
    keep_clipboard();
    canvas_.reset();
    x_.DestroyWindow(display_, window_);
    x_.Sync(display_, False);
    app_.finish();
    return kExitOk;
}

// ---- the loop

void X11Host::step() {
    while (x_.Pending(display_) > 0 && !done_) {
        XEvent event;
        x_.NextEvent(display_, &event);
        if (x_.FilterEvent(&event, 0) == False) handle(event);
    }
    deliver_messages();
    run_timers();
    if (done_) return;
    if (resized_) {
        resized_ = false;
        if (canvas_) canvas_->resize(static_cast<unsigned>(width_), static_cast<unsigned>(height_));
        app_.resized(maximized_);
    }
    if (dirty_ && !minimized_) paint();
    x_.Flush(display_);
    if (x_.Pending(display_) > 0) return;

    int wait = 60000;
    const Clock::time_point now = Clock::now();
    for (const auto& [id, timer] : timers_) wait = std::min(wait, static_cast<int>(std::max<std::int64_t>(0, std::chrono::ceil<std::chrono::milliseconds>(timer.next - now).count())));
    if (outgoing_.waiting) wait = std::min(wait, 100);
    std::vector<pollfd> on = {{ConnectionNumber(display_), POLLIN, 0}, {wake_[0], POLLIN, 0}};
    for (const auto& l : listeners_) on.push_back({l->child.output, POLLIN, 0});
    if (::poll(on.data(), on.size(), wait) <= 0) return;
    if ((on[0].revents & (POLLHUP | POLLERR)) != 0) {   // the desktop has gone
        app_.closing();
        done_ = true;
        return;
    }
    // (what a listener does may start another: look at those there were)
    std::vector<Listener*> heard;
    for (std::size_t i = 2; i < on.size(); ++i)
        if (on[i].revents != 0) heard.push_back(listeners_[i - 2].get());
    for (Listener* l : heard) {
        std::array<char, 4096> part{};
        const ssize_t n = ::read(l->child.output, part.data(), part.size());
        if (n > 0) {
            if (l->on_end) l->output.append(part.data(), static_cast<std::size_t>(n));
            if (l->on_output) l->on_output();
            continue;
        }
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        const auto at = std::find_if(listeners_.begin(), listeners_.end(), [&](const auto& kept) { return kept.get() == l; });
        const std::unique_ptr<Listener> ended = std::move(*at);
        listeners_.erase(at);
        const int code = desktop::wait_for(ended->child);
        if (ended->on_end) ended->on_end(ended->output, code);
    }
}

void X11Host::listen(const std::vector<std::string>& argv, std::function<void()> on_output, std::function<void(const std::string&, int)> on_end) {
    const desktop::Child child = desktop::start_child(argv);
    if (child) listeners_.push_back(std::make_unique<Listener>(Listener{child, {}, std::move(on_output), std::move(on_end)}));
    else if (on_end) on_end({}, 127);
}

void X11Host::set_timer(int id, int milliseconds) {
    const std::chrono::milliseconds every(milliseconds);
    timers_[id] = {every, Clock::now() + every};
}

void X11Host::run_timers() {
    const Clock::time_point now = Clock::now();
    std::vector<int> due;
    for (const auto& [id, timer] : timers_)
        if (timer.next <= now) due.push_back(id);
    for (const int id : due) {
        const auto timer = timers_.find(id);
        if (timer == timers_.end()) continue;   // (one before it stopped it)
        timer->second.next = now + timer->second.every;
        app_.on_timer(id);
    }
}

void X11Host::post(Message message) {
    {
        const std::lock_guard hold(posted_lock_);
        posted_.push_back(message);
    }
    const char one = 1;
    [[maybe_unused]] const ssize_t written = ::write(wake_[1], &one, 1);   // (a full pipe wakes it as well)
}

void X11Host::close() {
    close_asked_ = true;
    const char one = 1;
    [[maybe_unused]] const ssize_t written = ::write(wake_[1], &one, 1);
}

void X11Host::deliver_messages() {
    std::array<char, 64> drained{};
    while (::read(wake_[0], drained.data(), drained.size()) > 0) {}
    std::deque<Message> now;
    {
        const std::lock_guard hold(posted_lock_);
        now.swap(posted_);
    }
    for (const Message m : now) app_.on_message(m);
    if (close_asked_ && !modal_) {
        close_asked_ = false;
        app_.closing();
        done_ = true;
    }
}

void X11Host::paint() {
    dirty_ = false;
    if (!canvas_) {
        auto& graphics = static_cast<CairoGraphics&>(app_.painter().graphics());
        canvas_ = graphics.window_canvas(display_, window_, visual_, static_cast<unsigned>(width_), static_cast<unsigned>(height_));
        if (!canvas_) return;
    }
    canvas_->set_margin(margin_);
    canvas_->begin(scale_);
    app_.paint(*canvas_);
    if (!canvas_->end()) canvas_.reset();
}

void X11Host::draw_now() {
    if (dirty_) paint();
    x_.Sync(display_, False);
}

// ---- what X tells it

void X11Host::handle(XEvent& event) {
    if (outgoing_.active && on_drag_out(event)) return;
    switch (event.type) {
        case Expose: dirty_ = true; break;
        case ConfigureNotify: on_configure(event.xconfigure); break;
        case PropertyNotify:
            if (event.xproperty.window == window_ && (event.xproperty.atom == atom("_NET_WM_STATE") || event.xproperty.atom == atom("WM_STATE"))) on_state();
            else if (event.xproperty.window == root_ && event.xproperty.atom == XA_RESOURCE_MANAGER) {
                const float before = scale_;
                read_scale();
                if (scale_ == before) break;
                tell_frame();
                if (!maximized_) x_.ResizeWindow(display_, window_, static_cast<unsigned>(std::lround(static_cast<float>(width_) * scale_ / before)), static_cast<unsigned>(std::lround(static_cast<float>(height_) * scale_ / before)));
                resized_ = dirty_ = true;
            }
            break;
        case FocusIn:
        case FocusOut:
            if (event.xfocus.mode == NotifyGrab || event.xfocus.mode == NotifyUngrab || event.xfocus.detail == NotifyPointer) break;
            on_focus(event.type == FocusIn);
            break;
        case ButtonPress:
        case ButtonRelease: on_button(event.xbutton, event.type == ButtonPress); break;
        case MotionNotify: on_motion(event.xmotion); break;
        case EnterNotify: break;
        case LeaveNotify:
            if (event.xcrossing.mode != NotifyNormal || button_down_ || modal_) break;
            app_.mouse_left();
            app_.caption_hover(Control::None);
            break;
        case KeyPress: on_key(event.xkey); break;
        case KeyRelease:
            shift_ = (event.xkey.state & ShiftMask) != 0 && x_.LookupKeysym(&event.xkey, 0) != XK_Shift_L && x_.LookupKeysym(&event.xkey, 0) != XK_Shift_R;
            keys_down_.erase(event.xkey.keycode);
            break;
        case SelectionRequest: on_selection_request(event.xselectionrequest); break;
        case ClientMessage:
            if (on_client_message(event.xclient)) break;
            if (event.xclient.message_type != atom("WM_PROTOCOLS")) break;
            if (static_cast<Atom>(event.xclient.data.l[0]) == atom("WM_DELETE_WINDOW")) close();
            else if (static_cast<Atom>(event.xclient.data.l[0]) == atom("_NET_WM_PING")) {   // still here
                event.xclient.window = root_;
                x_.SendEvent(display_, root_, False, SubstructureNotifyMask | SubstructureRedirectMask, &event);
            }
            break;
        case DestroyNotify:
            app_.closing();
            done_ = true;
            break;
        default: break;
    }
}

void X11Host::on_configure(const XConfigureEvent& e) {
    if (e.width == width_ && e.height == height_) return;
    width_ = std::max(1, e.width);
    height_ = std::max(1, e.height);
    resized_ = dirty_ = true;
}

void X11Host::on_state() {
    bool across = false, down = false, hidden = false, full = false;
    for (const unsigned long s : property(window_, atom("_NET_WM_STATE"), XA_ATOM)) {
        across = across || s == atom("_NET_WM_STATE_MAXIMIZED_HORZ");
        down = down || s == atom("_NET_WM_STATE_MAXIMIZED_VERT");
        hidden = hidden || s == atom("_NET_WM_STATE_HIDDEN");
        full = full || s == atom("_NET_WM_STATE_FULLSCREEN");
    }
    if (const std::vector<unsigned long> state = property(window_, atom("WM_STATE"), atom("WM_STATE")); !state.empty()) hidden = hidden || state[0] == IconicState;
    if (minimized_ && !hidden) dirty_ = true;
    minimized_ = hidden;
    const bool maximized = (across && down) || full;
    if (maximized == maximized_) return;
    maximized_ = maximized;
    margin_ = maximized ? 0 : full_margin_;   // (a window that fills the desktop has no shadow)
    tell_frame();
    resized_ = dirty_ = true;
}

void X11Host::on_focus(bool focused) {
    if (focused == focused_) return;
    focused_ = focused;
    if (input_ != nullptr) (focused ? x_.SetICFocus : x_.UnsetICFocus)(input_);
    if (!focused) {
        keys_down_.clear();
        shift_ = false;
        if (captured_) {
            captured_ = button_down_ = false;
            app_.capture_lost();
        }
    }
    app_.activated(focused);
}

int X11Host::edge_at(int x, int y) const {
    if (maximized_) return -1;
    const float dx = x_of(x), dy = y_of(y);
    // (with a shadow around it the window is taken by the shadow, and a hair of the window itself)
    const float edge = margin_ > 0 ? 1.5f : kEdge, corner = edge + kEdge * 2;
    const bool top = dy < edge, bottom = dy >= height() - edge, left = dx < edge, right = dx >= width() - edge;
    if (!top && !bottom && !left && !right) return -1;
    const bool near_top = dy < corner, near_bottom = dy >= height() - corner, near_left = dx < corner, near_right = dx >= width() - corner;
    if (near_top && near_left) return 0;
    if (near_top && near_right) return 2;
    if (near_bottom && near_right) return 4;
    if (near_bottom && near_left) return 6;
    return top ? 1 : right ? 3 : bottom ? 5 : 7;
}

void X11Host::set_cursor(unsigned shape) {
    if (shape == cursor_) return;
    cursor_ = shape;
    Cursor& cursor = cursors_[shape];
    if (cursor == 0) cursor = x_.CreateFontCursor(display_, shape);
    x_.DefineCursor(display_, window_, cursor);
}

// The window manager takes the mouse from here and moves or resizes the window.
void X11Host::move_or_resize(int root_x, int root_y, int direction) {
    x_.UngrabPointer(display_, CurrentTime);
    ask_wm("_NET_WM_MOVERESIZE", root_x, root_y, direction, Button1, 1);
    button_down_ = caption_pressed_ = false;
}

void X11Host::on_button(const XButtonEvent& e, bool down) {
    last_time_ = e.time;
    shift_ = (e.state & ShiftMask) != 0;
    if (modal_) return;
    const float x = x_of(e.x), y = y_of(e.y);
    switch (e.button) {
        case Button1:
            button_down_ = down;
            if (down) on_left(e, x, y);
            else {
                caption_pressed_ = false;
                if (captured_ || app_.zone_at(x, y) == Zone::Page) app_.left_up(x, y);
                captured_ = false;
                hover(x, y);
            }
            break;
        case Button3:
            if (!down && (app_.zone_at(x, y) == Zone::Caption || app_.zone_at(x, y) == Zone::Icon)) show_system_menu(x, y);
            break;
        case Button4:
        case Button5:
            if (down) app_.wheel(x, y, e.button == Button4 ? 1 : -1);
            break;
        case 8:   // the mouse's Back button
            if (!down) app_.step_back();
            break;
        default: break;
    }
}

void X11Host::on_left(const XButtonEvent& e, float x, float y) {
    if (const int edge = edge_at(e.x, e.y); edge >= 0) {
        move_or_resize(e.x_root, e.y_root, edge);
        return;
    }
    const Zone zone = app_.zone_at(x, y);
    if (zone == Zone::Page) app_.left_down(x, y);
    else if (zone == Zone::Icon) show_system_menu(8, kTitleBarHeight);
    else if (zone != Zone::Caption) app_.caption_down(button_of(zone));
    else if (e.time - last_press_ < kDoubleClick && std::abs(e.x_root - press_x_) < 5 && std::abs(e.y_root - press_y_) < 5) {
        last_press_ = 0;
        maximize_or_restore();
    } else {
        caption_pressed_ = true;
        last_press_ = e.time;
        press_x_ = e.x_root;
        press_y_ = e.y_root;
    }
}

void X11Host::on_motion(const XMotionEvent& e) {
    last_time_ = e.time;
    shift_ = (e.state & ShiftMask) != 0;
    if (modal_) return;
    if (caption_pressed_) {
        if (std::hypot(static_cast<float>(e.x_root - press_x_), static_cast<float>(e.y_root - press_y_)) >= drag_distance() * scale_) move_or_resize(press_x_, press_y_, kMove);
        return;
    }
    if (captured_) app_.mouse_moved(x_of(e.x), y_of(e.y), (e.state & Button1Mask) != 0);
    else hover(x_of(e.x), y_of(e.y));
}

void X11Host::hover(float x, float y) {
    const int edge = edge_at(static_cast<int>((x + margin_) * scale_), static_cast<int>((y + margin_) * scale_));
    set_cursor(cursor_of(edge));
    const Zone zone = edge >= 0 ? Zone::Caption : app_.zone_at(x, y);
    if (zone == Zone::Page) app_.mouse_moved(x, y, false);
    else app_.caption_hover(button_of(zone));
}

void X11Host::on_key(XKeyEvent& e) {
    last_time_ = e.time;
    std::array<char, 64> plain{};
    KeySym effective = 0;
    x_.LookupString(&e, plain.data(), static_cast<int>(plain.size()), &effective, nullptr);
    const KeySym first = x_.LookupKeysym(&e, 0);
    shift_ = (e.state & ShiftMask) != 0 || first == XK_Shift_L || first == XK_Shift_R;
    if (modal_) return;
    const bool ctrl = (e.state & ControlMask) != 0, alt = (e.state & Mod1Mask) != 0;
    const bool repeated = !keys_down_.insert(e.keycode).second;
    const Key key = key_of(first, x_.LookupKeysym(&e, 1), effective);
    if (alt && key == kKeyF4) {   // (where the window manager leaves it to the window)
        close();
        return;
    }
    app_.key_down(key, ctrl, alt, repeated);
    if (ctrl || alt) return;
    std::string text(64, '\0');
    int size = 0;
    if (input_ != nullptr) {
        int status = 0;
        KeySym symbol = 0;
        size = x_.utf8_lookup(input_, &e, text.data(), static_cast<int>(text.size()), &symbol, &status);
        if (status == XBufferOverflow) {
            text.resize(static_cast<std::size_t>(size));
            size = x_.utf8_lookup(input_, &e, text.data(), size, &symbol, &status);
        }
        if (status != XLookupChars && status != XLookupBoth) size = 0;
    } else {   // (no input method: the keyboard's own Latin letters)
        text = narrow(widen(std::string()));
        for (const char c : plain)
            if (c != '\0') text += narrow(std::wstring(1, static_cast<wchar_t>(static_cast<unsigned char>(c))));
        size = static_cast<int>(text.size());
    }
    text.resize(static_cast<std::size_t>(std::max(0, size)));
    if (!text.empty() && static_cast<unsigned char>(text[0]) >= 32 && text[0] != 127) app_.typed(text);
}

// ---- the window and the window manager

void X11Host::minimize() { x_.IconifyWindow(display_, window_, DefaultScreen(display_)); }

void X11Host::maximize_or_restore() {
    ask_wm("_NET_WM_STATE", maximized_ ? 0 : 1, static_cast<long>(atom("_NET_WM_STATE_MAXIMIZED_HORZ")), static_cast<long>(atom("_NET_WM_STATE_MAXIMIZED_VERT")), 1);
}

// The window manager's own menu for a window, where it can be asked for (GNOME, KDE, Xfce and others).
void X11Host::show_system_menu(float x, float y) {
    if (!wm_can("_GTK_SHOW_WINDOW_MENU")) return;
    int root_x = 0, root_y = 0;
    ::Window child = 0;
    x_.TranslateCoordinates(display_, window_, root_, static_cast<int>((x + margin_) * scale_), static_cast<int>((y + margin_) * scale_), &root_x, &root_y, &child);
    x_.UngrabPointer(display_, CurrentTime);
    ask_wm("_GTK_SHOW_WINDOW_MENU", 0, root_x, root_y);
}

void X11Host::come_forward() {
    x_.MapWindow(display_, window_);
    x_.RaiseWindow(display_, window_);
    ask_wm("_NET_ACTIVE_WINDOW", 1, static_cast<long>(last_time_));
}

void X11Host::set_taskbar(TaskbarState state, int percent) {
    desktop::show_progress(state, percent);
    if (state == TaskbarState::Error && !focused_) ask_wm("_NET_WM_STATE", 1, static_cast<long>(atom("_NET_WM_STATE_DEMANDS_ATTENTION")), 0, 1);
}

void X11Host::notify(const notify::Message& message) {
    const std::vector<std::string> command = desktop::notify_command(message, true);
    if (command.empty()) return;
    listen(command, nullptr, [this, message](const std::string& output, int code) {
        if (code != 0) {   // (an older notify-send, which has no buttons)
            if (const std::vector<std::string> plain = desktop::notify_command(message, false); !plain.empty()) desktop::start_detached(plain);
        } else if (output.starts_with("open")) app_.on_notification(true);
        else if (output.starts_with("show") || output.starts_with("default")) app_.on_notification(false);
    });
}

void X11Host::show_in_folder(const std::filesystem::path& file) {
    const auto folder = [file] { desktop::open(fs::to_text(file.parent_path())); };
    const std::vector<std::string> command = desktop::show_command(file);
    if (command.empty()) folder();
    else listen(command, nullptr, [folder](const std::string&, int code) {
        if (code != 0) folder();
    });
}

// Asks for files, and goes on drawing meanwhile: the window itself takes nothing until it is answered.
std::vector<std::filesystem::path> X11Host::pick(const std::string& title, const std::vector<FileKind>& kinds, bool several, bool folder) {
    const std::vector<std::string> command = desktop::pick_command(title, kinds, several, folder);
    if (command.empty()) {
        listen(desktop::notify_command({"CodeBreaker cannot ask for a file", "Drop the file on the window, or install zenity.", false}, false), nullptr, nullptr);
        return {};
    }
    bool answered = false;
    std::vector<std::filesystem::path> files;
    modal_ = true;
    captured_ = false;
    listen(command, nullptr, [&](const std::string& output, int code) {
        answered = true;
        if (code == 0) files = desktop::picked(output);
    });
    const Listener* asking = answered ? nullptr : listeners_.back().get();
    while (!answered && !done_ && !close_asked_) step();
    modal_ = false;
    if (!answered) {   // the window is closing: the picker goes with it
        const auto at = std::find_if(listeners_.begin(), listeners_.end(), [&](const auto& l) { return l.get() == asking; });
        if (at != listeners_.end()) {
            desktop::stop((*at)->child);
            listeners_.erase(at);
        }
    }
    return files;
}

std::filesystem::path X11Host::choose_folder(const std::string& title) {
    const std::vector<std::filesystem::path> chosen = pick(title, {}, false, true);
    return chosen.empty() ? std::filesystem::path() : chosen.front();
}

// ---- opening it

bool window_possible() {
    const auto display = env::get("DISPLAY");
    return display && !display->empty() && x11_library() != nullptr;
}

int open_window(const WindowStart& start) {
    const X11Library* x11 = x11_library();
    if (x11 == nullptr || cairo_library() == nullptr || pango_library() == nullptr) {
        err_text("codebreaker: the window needs X11, Cairo and Pango, which this computer does not have; `codebreaker convert FILE` works without them\n");
        return kWwExitCannotStart;
    }
    // (typing: the person's own language and input method; the C library's number formats stay as they are)
    if (std::setlocale(LC_CTYPE, "") == nullptr || std::strcmp(std::setlocale(LC_CTYPE, nullptr), "C") == 0) std::setlocale(LC_CTYPE, "C.UTF-8");
    x11->SetLocaleModifiers("");
    Display* display = x11->OpenDisplay(nullptr);
    if (display == nullptr) {
        err_text("codebreaker: there is no desktop here to open a window on (DISPLAY is not set, or cannot be reached)\n");
        return kWwExitCannotStart;
    }
    // Started from a terminal: the window runs in a copy of its own and the prompt comes back at once.
    if (!start.in_process && (::isatty(0) != 0 || ::isatty(1) != 0 || ::isatty(2) != 0) && start_window_process(start)) {
        x11->CloseDisplay(display);
        return kExitOk;
    }
    X11Host host(*x11, display);
    if (start.updated) host.app().say_updated();
    if (!start.file.empty()) host.app().open_at_start(fs::from_text(start.file));
    if (!start.board.empty()) host.app().open_board_at_start(fs::from_text(start.board));
    return host.run();
}

}  // namespace cb::app::window
