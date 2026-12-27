// cb-unity: alone
// app/Posix/window_exchange_x11.cpp -- what goes between the CodeBreaker window and other programs on Linux (window_host_x11.hpp): the clipboard,
// and files dragged in and out by the XDND protocol (https://freedesktop.org/wiki/Specifications/XDND), which every desktop speaks.
#include "app/Posix/window_host_x11.hpp"

#include <X11/keysym.h>
#include <poll.h>

#include <algorithm>
#include <array>

namespace cb::app::window {

namespace {

constexpr long kXdndVersion = 5;

}  // namespace

void X11Host::send(::Window to, ::Window about, Atom type, long a, long b, long c, long d, long e) {
    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.window = about;
    event.xclient.message_type = type;
    event.xclient.format = 32;
    const long values[5] = {a, b, c, d, e};
    std::copy(std::begin(values), std::end(values), event.xclient.data.l);
    x_.SendEvent(display_, to, False, 0, &event);
    x_.Flush(display_);
}

// ---- the clipboard: the program that copied something keeps it, and is asked for it when another pastes

void X11Host::set_clipboard(const std::string& text) {
    clipboard_text_ = text;
    x_.SetSelectionOwner(display_, atom("CLIPBOARD"), window_, last_time_ == 0 ? CurrentTime : last_time_);
}

std::optional<std::string> X11Host::clipboard() {
    if (x_.GetSelectionOwner(display_, atom("CLIPBOARD")) == window_) return clipboard_text_;
    return take_selection(atom("CLIPBOARD"), atom("UTF8_STRING"), last_time_);
}

void X11Host::on_selection_request(const XSelectionRequestEvent& e) {
    XEvent answer{};
    answer.xselection.type = SelectionNotify;
    answer.xselection.requestor = e.requestor;
    answer.xselection.selection = e.selection;
    answer.xselection.target = e.target;
    answer.xselection.time = e.time;
    answer.xselection.property = 0;   // (refused)
    const Atom property = e.property == 0 ? e.target : e.property;
    const bool drag = e.selection == atom("XdndSelection");
    const std::vector<Atom> kinds = drag ? std::vector<Atom>{atom("text/uri-list")} : std::vector<Atom>{atom("UTF8_STRING"), atom("text/plain;charset=utf-8"), atom("text/plain"), atom("STRING"), atom("TEXT")};
    if (e.target == atom("TARGETS")) {
        std::vector<unsigned long> offered(kinds.begin(), kinds.end());
        offered.push_back(atom("TARGETS"));
        x_.ChangeProperty(display_, e.requestor, property, XA_ATOM, 32, PropModeReplace, reinterpret_cast<const unsigned char*>(offered.data()), static_cast<int>(offered.size()));
        answer.xselection.property = property;
    } else if (std::find(kinds.begin(), kinds.end(), e.target) != kinds.end()) {
        const std::string text = drag ? outgoing_.uri + "\r\n" : clipboard_text_;
        x_.ChangeProperty(display_, e.requestor, property, e.target == atom("TEXT") ? atom("UTF8_STRING") : e.target, 8, PropModeReplace, reinterpret_cast<const unsigned char*>(text.data()), static_cast<int>(text.size()));
        answer.xselection.property = property;
    }
    x_.SendEvent(display_, e.requestor, False, 0, &answer);
    x_.Flush(display_);
}

// An event of `type` for this window, within that time; the others stay in the queue.
bool X11Host::wait_event(int type, XEvent& event, int milliseconds) {
    const Clock::time_point end = Clock::now() + std::chrono::milliseconds(milliseconds);
    while (x_.CheckTypedWindowEvent(display_, window_, type, &event) == False) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - Clock::now()).count();
        if (left <= 0) return false;
        x_.Flush(display_);
        pollfd on{ConnectionNumber(display_), POLLIN, 0};
        ::poll(&on, 1, static_cast<int>(std::min<std::int64_t>(left, 20)));
    }
    return true;
}

// What another program offers as `selection`, asked for as `target`.
std::optional<std::string> X11Host::take_selection(Atom selection, Atom target, Time time) {
    constexpr int kPatience = 1500;   // milliseconds
    const Atom place = atom("CODEBREAKER_TAKEN");
    x_.DeleteProperty(display_, window_, place);
    x_.ConvertSelection(display_, selection, target, place, window_, time == 0 ? CurrentTime : time);
    XEvent event;
    if (!wait_event(SelectionNotify, event, kPatience) || event.xselection.property == 0) return std::nullopt;
    if (property(window_, place, atom("INCR")).empty()) {
        const std::string text = text_property(window_, place);
        x_.DeleteProperty(display_, window_, place);
        return text;
    }
    std::string text;   // a large one comes in pieces, each when the one before it has been taken away; an empty one is the end
    while (wait_event(PropertyNotify, event, 0)) {}
    x_.DeleteProperty(display_, window_, place);
    while (wait_event(PropertyNotify, event, kPatience)) {
        if (event.xproperty.atom != place || event.xproperty.state != PropertyNewValue) continue;
        const std::string piece = text_property(window_, place);
        x_.DeleteProperty(display_, window_, place);
        if (piece.empty()) return text;
        text += piece;
    }
    return std::nullopt;
}

void X11Host::keep_clipboard() {
    const Atom manager = atom("CLIPBOARD_MANAGER");
    if (clipboard_text_.empty() || x_.GetSelectionOwner(display_, atom("CLIPBOARD")) != window_ || x_.GetSelectionOwner(display_, manager) == 0) return;
    x_.ConvertSelection(display_, manager, atom("SAVE_TARGETS"), atom("CODEBREAKER_SAVED"), window_, last_time_ == 0 ? CurrentTime : last_time_);
    const Clock::time_point end = Clock::now() + std::chrono::milliseconds(700);
    XEvent event;
    while (Clock::now() < end) {
        if (wait_event(SelectionRequest, event, 20)) on_selection_request(event.xselectionrequest);
        if (wait_event(SelectionNotify, event, 0)) return;
    }
}

// ---- files dragged over the window and dropped on it

bool X11Host::on_client_message(const XClientMessageEvent& e) {
    if (e.message_type == atom("XdndEnter")) on_drag_enter(e);
    else if (e.message_type == atom("XdndPosition")) on_drag_position(e);
    else if (e.message_type == atom("XdndDrop")) on_drag_drop(e);
    else if (e.message_type == atom("XdndLeave")) {
        incoming_ = {};
        app_.drag_changed(false);
    } else return false;
    return true;
}

void X11Host::on_drag_enter(const XClientMessageEvent& e) {
    incoming_ = {};
    incoming_.source = static_cast<::Window>(e.data.l[0]);
    std::vector<unsigned long> types;
    if ((e.data.l[1] & 1) != 0) types = property(incoming_.source, atom("XdndTypeList"), XA_ATOM);   // (more than three kinds)
    else types.assign(&e.data.l[2], &e.data.l[5]);
    incoming_.files = std::find(types.begin(), types.end(), atom("text/uri-list")) != types.end();
}

void X11Host::on_drag_position(const XClientMessageEvent& e) {
    if (static_cast<::Window>(e.data.l[0]) != incoming_.source) return;
    incoming_.acceptable = incoming_.files && !modal_ && app_.can_take_files();
    app_.drag_changed(incoming_.acceptable);
    send(incoming_.source, incoming_.source, atom("XdndStatus"), static_cast<long>(window_), incoming_.acceptable ? 1 : 0, 0, 0, incoming_.acceptable ? static_cast<long>(atom("XdndActionCopy")) : 0);
}

void X11Host::on_drag_drop(const XClientMessageEvent& e) {
    const Incoming drop = incoming_;
    incoming_ = {};
    if (static_cast<::Window>(e.data.l[0]) != drop.source) return;
    std::vector<std::filesystem::path> files;
    if (drop.acceptable)
        if (const std::optional<std::string> list = take_selection(atom("XdndSelection"), atom("text/uri-list"), static_cast<Time>(e.data.l[2]))) files = desktop::from_uri_list(*list);
    send(drop.source, drop.source, atom("XdndFinished"), static_cast<long>(window_), files.empty() ? 0 : 1, files.empty() ? 0 : static_cast<long>(atom("XdndActionCopy")));
    app_.drag_changed(false);
    if (!files.empty()) app_.dropped(files);
}

// ---- the folder dragged out

void X11Host::drag_folder(const std::filesystem::path& folder) {
    if (folder.empty() || outgoing_.active) return;
    outgoing_ = {};
    outgoing_.uri = desktop::to_uri(folder);
    x_.SetSelectionOwner(display_, atom("XdndSelection"), window_, last_time_);
    const Cursor cursor = x_.CreateFontCursor(display_, XC_hand2);
    if (x_.GrabPointer(display_, window_, False, ButtonReleaseMask | PointerMotionMask, GrabModeAsync, GrabModeAsync, 0, cursor, last_time_) != GrabSuccess) return;
    x_.GrabKeyboard(display_, window_, False, GrabModeAsync, GrabModeAsync, last_time_);
    outgoing_.active = true;
    modal_ = true;
    while (outgoing_.active && !done_) {
        step();
        if (outgoing_.waiting && Clock::now() > outgoing_.give_up) outgoing_.active = false;   // (it never said it had finished)
    }
    modal_ = false;
    button_down_ = captured_ = false;
    x_.UngrabPointer(display_, CurrentTime);
    x_.UngrabKeyboard(display_, CurrentTime);
    x_.FreeCursor(display_, cursor);
}

bool X11Host::on_drag_out(XEvent& e) {
    switch (e.type) {
        case MotionNotify:
            if (!outgoing_.waiting) find_target(e.xmotion.x_root, e.xmotion.y_root, e.xmotion.time);
            return true;
        case ButtonRelease:
            if (e.xbutton.button == Button1 && !outgoing_.waiting) end_drag_out(false, e.xbutton.time);
            return true;
        case ButtonPress: return true;
        case KeyPress:
            if (x_.LookupKeysym(&e.xkey, 0) == XK_Escape) end_drag_out(true, e.xkey.time);
            return true;
        case ClientMessage:
            if (e.xclient.message_type == atom("XdndStatus") && static_cast<::Window>(e.xclient.data.l[0]) == outgoing_.target) {
                outgoing_.accepted = (e.xclient.data.l[1] & 1) != 0;
                return true;
            }
            if (e.xclient.message_type == atom("XdndFinished")) {
                outgoing_.active = false;
                return true;
            }
            return false;
        default: return false;
    }
}

// The window under the pointer that takes drops: told that the drag is over it, and the one before it that it has left.
void X11Host::find_target(int root_x, int root_y, Time time) {
    ::Window found = 0, proxy = 0;
    for (::Window at = root_; at != 0;) {
        ::Window to = at;
        if (const std::vector<unsigned long> other = property(at, atom("XdndProxy"), XA_WINDOW); !other.empty()) to = other[0];
        if (!property(to, atom("XdndAware"), XA_ATOM).empty()) {   // (the desktop itself may take drops too: look further in)
            found = at;
            proxy = to;
        }
        int x = 0, y = 0;
        ::Window child = 0;
        if (x_.TranslateCoordinates(display_, root_, at, root_x, root_y, &x, &y, &child) == False || child == at) break;
        at = child;
    }
    if (found == window_) found = proxy = 0;
    if (found != outgoing_.target) {
        if (outgoing_.target != 0) send(outgoing_.target_proxy, outgoing_.target, atom("XdndLeave"), static_cast<long>(window_));
        outgoing_.target = found;
        outgoing_.target_proxy = proxy;
        outgoing_.accepted = false;
        if (found != 0) send(proxy, found, atom("XdndEnter"), static_cast<long>(window_), kXdndVersion << 24, static_cast<long>(atom("text/uri-list")));
    }
    if (found != 0) send(proxy, found, atom("XdndPosition"), static_cast<long>(window_), 0, static_cast<long>(root_x) << 16 | root_y, static_cast<long>(time), static_cast<long>(atom("XdndActionCopy")));
}

void X11Host::end_drag_out(bool cancelled, Time time) {
    if (outgoing_.target == 0 || cancelled || !outgoing_.accepted) {
        if (outgoing_.target != 0) send(outgoing_.target_proxy, outgoing_.target, atom("XdndLeave"), static_cast<long>(window_));
        outgoing_.active = false;
        return;
    }
    send(outgoing_.target_proxy, outgoing_.target, atom("XdndDrop"), static_cast<long>(window_), 0, static_cast<long>(time));
    x_.UngrabPointer(display_, CurrentTime);
    x_.UngrabKeyboard(display_, CurrentTime);
    outgoing_.waiting = true;
    outgoing_.give_up = Clock::now() + std::chrono::seconds(3);
}

}  // namespace cb::app::window
