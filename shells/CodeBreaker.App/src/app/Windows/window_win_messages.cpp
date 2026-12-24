// app/Windows/window_win_messages.cpp -- the messages the system sends the window: its creation, frame (the title bar is ours), size, activation, timers and end; the mouse's and the keyboard's are in window_win_mouse.cpp and window_win_keys.cpp.
// cb-unity: alone
#include "app/Windows/window_win_app.hpp"

namespace cb::app::window::native {

LRESULT CALLBACK WwApp::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        static_cast<WwApp*>(cs->lpCreateParams)->hwnd_ = hwnd;
    }
    WwApp* app = ww_app(hwnd);
    return app != nullptr ? app->handle(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT WwApp::handle(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg != 0 && msg == taskbar_message_) {   // the taskbar button exists (it is made again when Explorer restarts): progress can be shown on it
        taskbar_.attach(hwnd_);
        return 0;
    }
    std::optional<LRESULT> result;   // (none: the system's own handling goes on)
    switch (msg) {
        case WM_CREATE: return on_create();
        case WM_NCCALCSIZE: return on_nc_calc_size(wp, lp);
        case WM_NCHITTEST: return on_nc_hit_test(wp, lp);
        case WM_NCMOUSEMOVE: return on_nc_mouse_move(wp, lp);
        case WM_NCPAINT:   // (without composition Windows would paint its frame over the window)
            if (own_frame_) return 0;
            break;
        case WM_NCACTIVATE:
            if (own_frame_) return TRUE;
            break;
        case WM_NCMOUSELEAVE: return on_nc_mouse_leave();
        case WM_NCLBUTTONDOWN: result = on_nc_left_down(wp); break;
        case WM_NCRBUTTONUP: result = on_nc_right_up(wp, lp); break;
        case WM_XBUTTONUP: result = on_x_button_up(wp); break;   // the mouse's Back button: one breadcrumb back
        case WM_SYSKEYDOWN: result = on_sys_key_down(wp); break;
        case WM_NCLBUTTONUP: result = on_nc_left_up(wp); break;
        case WM_MOUSEMOVE: return on_mouse_move(wp, lp);
        case WM_MOUSELEAVE: return on_mouse_leave();
        case WM_MOUSEWHEEL: return on_mouse_wheel(wp, lp);
        case WM_CHAR: result = on_char(wp); break;
        case WM_TIMER: result = on_timer(wp); break;
        case WM_LBUTTONDOWN: return on_left_down(lp);
        case WM_LBUTTONUP: return on_left_up(lp);
        case WM_CAPTURECHANGED: return on_capture_changed();
        case WM_KEYDOWN: result = on_key_down(wp, lp); break;
        case WM_SIZE: return on_size(wp);
        case WM_DPICHANGED: return on_dpi_changed(wp, lp);
        case WM_GETMINMAXINFO: return on_get_min_max_info(lp);
        case WM_ACTIVATE: on_activate(wp); break;
        case WM_SETTINGCHANGE: on_setting_change(lp); break;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: paint(); return 0;
        case kWmProgress: on_progress(); return 0;
        case kWmFinished: on_finished(); return 0;
        case kWmBoardProgress: on_board_progress(); return 0;
        case kWmBoardDone: on_board_done(); return 0;
        case kWmBoardLeaders: on_leaders_done(); return 0;
        case kWmUpdate: on_update_news(); return 0;
        case kWmToast: on_toast(wp); return 0;
        case kWmTray:
            if (notifier_) notifier_->on_tray(lp);
            return 0;
        case WM_CLOSE: on_close(); break;
        case WM_DESTROY: return on_destroy();
        default: break;
    }
    if (result) return *result;
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

LRESULT WwApp::on_create() {
    dpi_ = window_dpi(hwnd_);
    own_frame_ = !desktop_composed();
    // Mica: the frame extends over the whole window and the system draws the backdrop behind it (Windows 11 22H2); where that is refused the
    // window is a solid colour.
    const int corner = kWwRound;
    set_window_attribute(hwnd_, kWwWindowCornerPreference, &corner, sizeof corner);
    const int backdrop = kWwMainWindowBackdrop;
    backdrop_ = painter_.graphics().see_through() && !env::flag("CB_NO_BACKDROP") && set_window_attribute(hwnd_, kWwSystemBackdropType, &backdrop, sizeof backdrop);
    if (backdrop_) {
        extend_frame(hwnd_);
        // with "accent colour on title bars" on, the system paints its (unused) caption strip in the accent colour over the backdrop: none
        const DWORD none = kWwColorNone;
        set_window_attribute(hwnd_, kWwCaptionColor, &none, sizeof none);
    }
    apply_theme();
    notifier_ = std::make_unique<Notifier>(hwnd_, kWmToast, kWmTray);
    RegisterDragDrop(hwnd_, &drop_);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);   // (the system takes its caption away: WM_NCCALCSIZE)
    return 0;
}

LRESULT WwApp::on_nc_calc_size(WPARAM wp, LPARAM lp) {
    if (wp == TRUE) {
        // the system takes its borders; the caption it would take stays ours (the client area reaches the top)
        auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
        if (own_frame_) {   // all of it is ours; maximized, Windows places it a frame's width past the screen on every side
            if (IsZoomed(hwnd_)) InflateRect(&params->rgrc[0], -system_metric(SM_CXSIZEFRAME, dpi_), -system_metric(SM_CYSIZEFRAME, dpi_));
            return 0;
        }
        const LONG top = params->rgrc[0].top;
        const LRESULT result = DefWindowProcW(hwnd_, WM_NCCALCSIZE, wp, lp);
        if (result != 0) return result;
        params->rgrc[0].top = top;
        if (IsZoomed(hwnd_)) params->rgrc[0].top += system_metric(SM_CYFRAME, dpi_) + system_metric(SM_CXPADDEDBORDER, dpi_);
        return 0;
    }
    return DefWindowProcW(hwnd_, WM_NCCALCSIZE, wp, lp);
}

LRESULT WwApp::on_nc_hit_test(WPARAM wp, LPARAM lp) {
    const LRESULT system = DefWindowProcW(hwnd_, WM_NCHITTEST, wp, lp);
    if (system != HTCLIENT) return system;   // the side and bottom borders
    POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    ScreenToClient(hwnd_, &p);
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int border = system_metric(SM_CYFRAME, dpi_) + system_metric(SM_CXPADDEDBORDER, dpi_) - 2;
    if (own_frame_ && !IsZoomed(hwnd_) && p.y >= border) {   // the sides and the bottom, which Windows' own frame has where there is one
        const bool left = p.x < border, right = p.x >= rc.right - border;
        if (p.y >= rc.bottom - border) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
        if (left) return HTLEFT;
        if (right) return HTRIGHT;
    }
    if (!IsZoomed(hwnd_) && p.y < border) {
        if (p.x < border) return HTTOPLEFT;
        if (p.x >= rc.right - border) return HTTOPRIGHT;
        return HTTOP;
    }
    const float x = ww_dip(p.x, dpi_), y = ww_dip(p.y, dpi_);
    if (layout_.caption_close.contains(x, y)) return HTCLOSE;
    if (layout_.caption_maximize.contains(x, y)) return HTMAXBUTTON;
    if (layout_.caption_minimize.contains(x, y)) return HTMINBUTTON;
    if (layout_.app_icon.contains(x, y)) return HTSYSMENU;
    if (y < kTitleBarHeight) return HTCAPTION;
    return HTCLIENT;
}

LRESULT WwApp::on_nc_mouse_move(WPARAM wp, LPARAM lp) {
    Control c = Control::None;
    if (wp == HTCLOSE) c = Control::CaptionClose;
    else if (wp == HTMAXBUTTON) c = Control::CaptionMaximize;
    else if (wp == HTMINBUTTON) c = Control::CaptionMinimize;
    set_hot(c);
    if (!tracking_) {
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE | TME_NONCLIENT, hwnd_, 0};
        tracking_ = TrackMouseEvent(&t) != FALSE;
    }
    return own_frame_ ? 0 : DefWindowProcW(hwnd_, WM_NCMOUSEMOVE, wp, lp);   // (without composition it would draw a caption button of its own)
}

LRESULT WwApp::on_nc_mouse_leave() {
    tracking_ = false;
    set_hot(Control::None);
    return 0;
}

std::optional<LRESULT> WwApp::on_nc_left_down(WPARAM wp) {
    if (wp == HTSYSMENU) {   // a click on the icon
        RECT rc{};
        GetWindowRect(hwnd_, &rc);
        show_system_menu(POINT{rc.left + 8, rc.top + static_cast<LONG>(kTitleBarHeight * static_cast<float>(dpi_) / 96.0f)});
        return 0;
    }
    if (wp == HTCLOSE || wp == HTMAXBUTTON || wp == HTMINBUTTON) {   // the caption buttons are ours: the click is acted on at the release
        model_.pressed = wp == HTCLOSE ? Control::CaptionClose : wp == HTMAXBUTTON ? Control::CaptionMaximize : Control::CaptionMinimize;
        SetCapture(hwnd_);
        invalidate();
        return 0;
    }
    return std::nullopt;
}

std::optional<LRESULT> WwApp::on_nc_right_up(WPARAM wp, LPARAM lp) {
    if (wp == HTCAPTION || wp == HTSYSMENU) {
        show_system_menu(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        return 0;
    }
    return std::nullopt;
}

std::optional<LRESULT> WwApp::on_nc_left_up(WPARAM wp) {
    if (wp == HTCLOSE || wp == HTMAXBUTTON || wp == HTMINBUTTON) return 0;
    return std::nullopt;
}

LRESULT WwApp::on_size(WPARAM wp) {
    if (canvas_) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        canvas_->resize(static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left)), static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top)));
    }
    model_.maximized = wp == SIZE_MAXIMIZED;
    relayout();
    invalidate();
    return 0;
}

LRESULT WwApp::on_dpi_changed(WPARAM wp, LPARAM lp) {
    dpi_ = HIWORD(wp);
    const RECT* r = reinterpret_cast<const RECT*>(lp);
    SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
    relayout();
    invalidate();
    return 0;
}

LRESULT WwApp::on_get_min_max_info(LPARAM lp) {
    auto* info = reinterpret_cast<MINMAXINFO*>(lp);
    RECT wr{}, cr{};
    if (hwnd_ != nullptr && GetWindowRect(hwnd_, &wr) && GetClientRect(hwnd_, &cr)) {
        const float s = static_cast<float>(dpi_) / 96.0f;
        info->ptMinTrackSize.x = static_cast<LONG>(kMinWidth * s) + (wr.right - wr.left) - (cr.right - cr.left);
        info->ptMinTrackSize.y = static_cast<LONG>(kMinHeight * s) + (wr.bottom - wr.top) - (cr.bottom - cr.top);
    }
    return 0;
}

void WwApp::on_activate(WPARAM wp) {
    model_.window_active = LOWORD(wp) != WA_INACTIVE;
    if (model_.window_active) {   // looked at again: a failure on the taskbar button has been seen, and folders may have moved since
        if (taskbar_.state() == Taskbar::State::Error) taskbar_.set(Taskbar::State::None);
        if (!running_) refresh_recent();
    }
    if (!model_.window_active) model_.language_open = false;
    invalidate();
}

void WwApp::on_setting_change(LPARAM lp) {
    if (lp != 0 && lstrcmpW(reinterpret_cast<LPCWSTR>(lp), L"ImmersiveColorSet") == 0) {   // the theme or the accent colour changed: follow it live
        apply_theme();
        invalidate();
    }
}

void WwApp::on_close() {
    if (running_) cancel_ = true;
    board_cancel_ = true;
}

LRESULT WwApp::on_destroy() {
    RevokeDragDrop(hwnd_);
    PostQuitMessage(0);
    return 0;
}

void WwApp::tick_flow() {
    const auto now = std::chrono::steady_clock::now();
    model_.board_flow_time = std::fmod(model_.board_flow_time + std::chrono::duration<double>(now - flow_tick_).count(), 3600.0);
    flow_tick_ = now;
    if (!IsIconic(hwnd_)) invalidate();
}

void WwApp::tick_scores() {
    if (model_.page == Page::Board && !IsIconic(hwnd_) && board_refresh_scores(model_)) {
        relayout();
        invalidate();
    }
}

void WwApp::tick_clock() {
    if (model_.view != View::Working) {
        KillTimer(hwnd_, kWwClockTimer);
        return;
    }
    std::string now = elapsed_clock(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - run_started_));
    if (now != model_.elapsed) {
        model_.elapsed = std::move(now);
        if (!IsIconic(hwnd_)) invalidate();
    }
}

std::optional<LRESULT> WwApp::on_timer(WPARAM wp) {
    if (wp == kWwRunTimer) {
        poll_tool();
        return 0;
    }
    if (wp == kWwStreamTimer) {
        stream_frame();
        return 0;
    }
    if (wp == kWwFadeTimer) {
        fade_frame();
        return 0;
    }
    if (wp == kWwTaskbarTimer) {   // a failure has been on the taskbar button long enough for a window that is in front
        KillTimer(hwnd_, kWwTaskbarTimer);
        if (taskbar_.state() == Taskbar::State::Error) taskbar_.set(Taskbar::State::None);
        return 0;
    }
    if (wp == kWwFlowTimer) {
        tick_flow();
        return 0;
    }
    if (wp == kWwScoresTimer) {
        tick_scores();
        return 0;
    }
    if (wp == kWwClockTimer) {   // the run's clock moves on a second
        tick_clock();
        return 0;
    }
    if (wp == kWwMinuteTimer) {   // "2 minutes ago" moves on
        if (model_.page == Page::Convert && model_.view == View::Idle && !model_.recent.empty()) refresh_recent();
        update_tick();
        return 0;
    }
    return std::nullopt;
}


}  // namespace cb::app::window::native
