// app/Windows/window_host_win.cpp -- the frame of the CodeBreaker window on Windows: a Host (app/window/host.hpp) and what Windows tells it.
//
// A top-level window with its own 48 px title bar (WM_NCCALCSIZE takes the system caption away; WM_NCHITTEST gives the system back the caption, the
// caption buttons -- so the snap layouts flyout and the system menu work -- and the resize borders), the Mica backdrop on Windows 11 (a solid colour
// elsewhere), the system theme and accent colour followed live, per-monitor DPI. What an older Windows does not have, down to XP,
// window_system_win.cpp and window_canvas_gdiplus.cpp stand in for.
// cb-unity: alone
#include <windows.h>
#include <windowsx.h>

#include <objbase.h>
#include <ole2.h>
#include <shellapi.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <optional>
#include <string>

#include "app/Windows/window_canvas_win.hpp"
#include "app/Windows/window_shell_win.hpp"
#include "app/Windows/window_system_win.hpp"
#include "app/window/app.hpp"

namespace cb::app::window {

bool system_animations() {   // "Animation effects" (Settings > Accessibility > Visual effects)
    BOOL on = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return true;
    return on != FALSE;
}

bool system_dark() {
    DWORD value = 1;
    return read_user_value(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", REG_DWORD, &value, sizeof value) != 0 && value == 0;
}

// The Windows accent palette's "dark 1" on light, "light 2" on dark: what Windows' own filled buttons use.
std::uint32_t system_accent(bool dark) {
    BYTE palette[32] = {};
    if (read_user_value(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent", L"AccentPalette", REG_BINARY, palette, sizeof palette) < sizeof palette) return 0;
    const BYTE* c = palette + (dark ? 1 : 4) * 4;   // R, G, B, A
    return (static_cast<std::uint32_t>(c[0]) << 16) | (static_cast<std::uint32_t>(c[1]) << 8) | c[2];
}

bool window_possible() { return true; }
std::optional<int> system_command(std::span<const std::string>) { return std::nullopt; }

void end_process(int code) {
    ExitProcess(static_cast<UINT>(code));
}

namespace {

using ui::WwApp;
using ui::Zone;

// DWM attributes newer than some SDKs' headers.
constexpr DWORD kUseImmersiveDarkMode = 20;
constexpr DWORD kWindowCornerPreference = 33;
constexpr DWORD kSystemBackdropType = 38;
constexpr int kRound = 2;
constexpr int kMainWindowBackdrop = 2;   // DWMSBT_MAINWINDOW: Mica
constexpr DWORD kCaptionColor = 35;      // DWMWA_CAPTION_COLOR
constexpr DWORD kColorNone = 0xFFFFFFFE; // DWMWA_COLOR_NONE: no colour, the backdrop shows

constexpr UINT kWmMessage = WM_APP + 1;   // Host::post: wParam is the Message
constexpr UINT kWmToast = WM_APP + 3;     // a button or click on the notification: wParam 1 open the folder, 2 show the window
constexpr UINT kWmTray = WM_APP + 4;      // the balloon's callbacks (where there is no toast)
constexpr wchar_t kClass[] = L"CodeBreakerWindow";

// The files of a drag, when it holds files (all of them: several files are converted one after another).
std::vector<std::filesystem::path> files_of(IDataObject* data) {
    FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    std::vector<std::filesystem::path> result;
    if (data == nullptr || FAILED(data->GetData(&fmt, &medium))) return result;
    const HDROP drop = static_cast<HDROP>(GlobalLock(medium.hGlobal));
    if (drop != nullptr) {
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            wchar_t path[MAX_PATH * 4] = {};
            if (DragQueryFileW(drop, i, path, static_cast<UINT>(std::size(path))) > 0) result.emplace_back(path);
        }
        GlobalUnlock(medium.hGlobal);
    }
    ReleaseStgMedium(&medium);
    return result;
}

class DropTarget final : public IDropTarget {
public:
    explicit DropTarget(WwApp& app) : app_(app) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropTarget) {
            *out = static_cast<IDropTarget*>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }   // (one per process: not counted)
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        acceptable_ = app_.can_take_files() && !files_of(data).empty();
        *effect = acceptable_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        app_.drag_changed(acceptable_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override {
        *effect = acceptable_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        app_.drag_changed(false);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        app_.drag_changed(false);
        *effect = DROPEFFECT_NONE;
        if (!acceptable_) return S_OK;
        const std::vector<std::filesystem::path> files = files_of(data);
        if (files.empty()) return S_OK;
        *effect = DROPEFFECT_COPY;
        app_.dropped(files);
        return S_OK;
    }

private:
    WwApp& app_;
    bool acceptable_ = false;
};

Key key_of(WPARAM vk) {
    switch (vk) {
        case VK_ESCAPE: return kKeyEscape;
        case VK_RETURN: return kKeyEnter;
        case VK_SPACE: return kKeySpace;
        case VK_TAB: return kKeyTab;
        case VK_BACK: return kKeyBack;
        case VK_DELETE: return kKeyDelete;
        case VK_LEFT: return kKeyLeft;
        case VK_RIGHT: return kKeyRight;
        case VK_UP: return kKeyUp;
        case VK_DOWN: return kKeyDown;
        case VK_HOME: return kKeyHome;
        case VK_END: return kKeyEnd;
        case VK_PRIOR: return kKeyPageUp;
        case VK_NEXT: return kKeyPageDown;
        case VK_F4: return kKeyF4;
        case VK_OEM_COMMA: return kKeyComma;
        default: return (vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z') ? static_cast<Key>(vk) : kKeyNone;
    }
}

float dip(LONG pixels, UINT dpi) { return static_cast<float>(pixels) * 96.0f / static_cast<float>(dpi); }

class WindowsHost final : public Host {
public:
    WindowsHost() : app_(*this), drop_(app_) {}

    WwApp& app() { return app_; }
    int run();

    float width() const override { return dip(client().right, dpi_); }
    float height() const override { return dip(client().bottom, dpi_); }
    void invalidate() override { InvalidateRect(hwnd_, nullptr, FALSE); }
    void draw_now() override { UpdateWindow(hwnd_); }
    void set_timer(int id, int milliseconds) override { SetTimer(hwnd_, static_cast<UINT_PTR>(id), static_cast<UINT>(milliseconds), nullptr); }
    void stop_timer(int id) override { KillTimer(hwnd_, static_cast<UINT_PTR>(id)); }
    void post(Message message) override { PostMessageW(hwnd_, kWmMessage, static_cast<WPARAM>(message), 0); }

    void capture(bool on) override {
        if (on) SetCapture(hwnd_);
        else if (GetCapture() == hwnd_) ReleaseCapture();
    }
    bool shift_down() const override { return (GetKeyState(VK_SHIFT) & 0x8000) != 0; }
    float drag_distance() const override { return dip(system_metric(SM_CXDRAG, dpi_), dpi_); }

    void minimize() override { PostMessageW(hwnd_, WM_SYSCOMMAND, SC_MINIMIZE, 0); }
    void maximize_or_restore() override { PostMessageW(hwnd_, WM_SYSCOMMAND, IsZoomed(hwnd_) ? SC_RESTORE : SC_MAXIMIZE, 0); }
    void close() override { PostMessageW(hwnd_, WM_CLOSE, 0, 0); }
    void show_system_menu(float x, float y) override {
        POINT p{static_cast<LONG>(x * scale()), static_cast<LONG>(y * scale())};
        ClientToScreen(hwnd_, &p);
        system_menu(p);
    }
    void come_forward() override {
        if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
    }
    bool minimized() const override { return IsIconic(hwnd_) != FALSE; }
    bool in_front() const override { return GetForegroundWindow() == hwnd_; }
    void set_title(const std::string& title) override { SetWindowTextW(hwnd_, widen(title).c_str()); }
    bool backdrop() const override { return backdrop_; }
    bool rounded_corners() const override { return false; }
    void theme_applied(bool dark) override {
        const BOOL on = dark ? TRUE : FALSE;
        set_window_attribute(hwnd_, kUseImmersiveDarkMode, &on, sizeof on);
    }

    void set_clipboard(const std::string& text) override;
    std::optional<std::string> clipboard() override;
    void open(const std::string& what) override { ShellExecuteW(hwnd_, L"open", widen(what).c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
    void show_in_folder(const std::filesystem::path& file) override {
        const std::wstring select = L"/select,\"" + std::filesystem::path(file).make_preferred().wstring() + L"\"";
        ShellExecuteW(hwnd_, L"open", L"explorer.exe", select.c_str(), nullptr, SW_SHOWNORMAL);
    }
    std::vector<std::filesystem::path> choose_files(const std::string& title, const std::vector<FileKind>& kinds, bool several) override { return pick_files(hwnd_, title, kinds, several); }
    std::filesystem::path choose_folder(const std::string& title) override { return pick_folder(hwnd_, title); }
    void drag_folder(const std::filesystem::path& folder) override { window::drag_folder(folder); }

    void set_taskbar(TaskbarState state, int percent) override { taskbar_.set(state, percent); }
    void notify(const notify::Message& message) override {
        if (notifier_) notifier_->show(message);
    }

private:
    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    bool create_window();
    // an std::optional answer is none where the system's own handling goes on
    LRESULT on_create();
    LRESULT on_nc_calc_size(WPARAM wp, LPARAM lp);
    LRESULT on_nc_hit_test(WPARAM wp, LPARAM lp);
    LRESULT on_nc_mouse_move(WPARAM wp, LPARAM lp);
    std::optional<LRESULT> on_nc_left_down(WPARAM wp);
    std::optional<LRESULT> on_nc_right_up(WPARAM wp, LPARAM lp);
    LRESULT on_mouse_move(WPARAM wp, LPARAM lp);
    LRESULT on_mouse_wheel(WPARAM wp, LPARAM lp);
    LRESULT on_size(WPARAM wp);
    LRESULT on_dpi_changed(WPARAM wp, LPARAM lp);
    LRESULT on_get_min_max_info(LPARAM lp);
    bool on_key(WPARAM wp, LPARAM lp, bool alt);
    void on_char(WPARAM wp);
    void paint();
    void make_canvas();
    void system_menu(POINT screen);

    RECT client() const {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        return rc;
    }
    float scale() const { return static_cast<float>(dpi_) / 96.0f; }
    float x_of(LPARAM lp) const { return dip(GET_X_LPARAM(lp), dpi_); }
    float y_of(LPARAM lp) const { return dip(GET_Y_LPARAM(lp), dpi_); }

    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    WwApp app_;
    std::unique_ptr<Canvas> canvas_;   // (after the app, whose painter's graphics it is drawn with)
    bool tracking_ = false;
    bool backdrop_ = false;
    bool own_frame_ = false;   // Windows draws no frame around the window
    wchar_t pending_high_ = 0;   // the first half of a surrogate pair typed, waiting for its second
    DropTarget drop_;
    Taskbar taskbar_;
    std::unique_ptr<Notifier> notifier_;
    UINT taskbar_message_ = 0;
};

bool WindowsHost::create_window() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &WindowsHost::proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = kClass;
    if (RegisterClassExW(&wc) == 0) return false;
    const UINT dpi = system_dpi();
    // the client area is the design's size; the window adds the system's side and bottom borders (the caption is ours)
    const int frame = system_metric(SM_CXSIZEFRAME, dpi) + system_metric(SM_CXPADDEDBORDER, dpi);
    RECT desk{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &desk, 0);
    // (no larger than the desktop: many older screens are 1024 by 768)
    const int w = std::min(static_cast<int>(desk.right - desk.left), static_cast<int>(kDefaultWidth * static_cast<float>(dpi) / 96.0f) + 2 * frame);
    const int h = std::min(static_cast<int>(desk.bottom - desk.top), static_cast<int>(kDefaultHeight * static_cast<float>(dpi) / 96.0f) + frame);
    const bool fills = w == desk.right - desk.left || h == desk.bottom - desk.top;
    // (no WS_CAPTION: the title bar is ours, so the system draws no caption and no caption buttons; the thick frame keeps the shadow, resizing and snapping)
    hwnd_ = CreateWindowExW(0, kClass, L"CodeBreaker", WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX, fills ? desk.left : CW_USEDEFAULT, fills ? desk.top : CW_USEDEFAULT, w, h, nullptr, nullptr, wc.hInstance, this);
    return hwnd_ != nullptr;
}

int WindowsHost::run() {
    if (FAILED(OleInitialize(nullptr))) return kWwExitCannotStart;
    set_app_identity();   // (this process is "CodeBreaker" to the taskbar and the notification centre)
    taskbar_message_ = RegisterWindowMessageW(L"TaskbarButtonCreated");
    use_monitor_dpi();
    if (!app_.prepare() || !create_window()) return kWwExitCannotStart;
    app_.before_shown();
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    UpdateWindow(hwnd_);
    app_.shown();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    app_.finish();
    // What holds COM objects lets go of them first: released after OleUninitialize, they call into code that has been unloaded.
    taskbar_.release();
    notifier_.reset();
    OleUninitialize();
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK WindowsHost::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        static_cast<WindowsHost*>(cs->lpCreateParams)->hwnd_ = hwnd;
    }
    auto* host = reinterpret_cast<WindowsHost*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return host != nullptr ? host->handle(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT WindowsHost::handle(UINT msg, WPARAM wp, LPARAM lp) {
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
        case WM_NCMOUSELEAVE:
            tracking_ = false;
            app_.caption_hover(Control::None);
            return 0;
        case WM_NCLBUTTONDOWN: result = on_nc_left_down(wp); break;
        case WM_NCRBUTTONUP: result = on_nc_right_up(wp, lp); break;
        case WM_NCLBUTTONUP:
            if (wp == HTCLOSE || wp == HTMAXBUTTON || wp == HTMINBUTTON) return 0;
            break;
        case WM_XBUTTONUP:   // the mouse's Back button: one breadcrumb back
            if (GET_XBUTTON_WPARAM(wp) == XBUTTON1 && app_.step_back()) return TRUE;
            break;
        case WM_SYSKEYDOWN:
            if (on_key(wp, lp, true)) return 0;
            break;
        case WM_KEYDOWN:
            if (on_key(wp, lp, false)) return 0;
            break;
        case WM_CHAR: on_char(wp); return 0;
        case WM_MOUSEMOVE: return on_mouse_move(wp, lp);
        case WM_MOUSELEAVE:
            tracking_ = false;
            app_.mouse_left();
            return 0;
        case WM_MOUSEWHEEL: return on_mouse_wheel(wp, lp);
        case WM_LBUTTONDOWN: app_.left_down(x_of(lp), y_of(lp)); return 0;
        case WM_LBUTTONUP: app_.left_up(x_of(lp), y_of(lp)); return 0;
        case WM_CAPTURECHANGED: app_.capture_lost(); return 0;
        case WM_TIMER: app_.on_timer(static_cast<int>(wp)); return 0;
        case WM_SIZE: return on_size(wp);
        case WM_DPICHANGED: return on_dpi_changed(wp, lp);
        case WM_GETMINMAXINFO: return on_get_min_max_info(lp);
        case WM_ACTIVATE: app_.activated(LOWORD(wp) != WA_INACTIVE); break;
        case WM_SETTINGCHANGE:   // the theme or the accent colour changed
            if (lp != 0 && lstrcmpW(reinterpret_cast<LPCWSTR>(lp), L"ImmersiveColorSet") == 0) app_.appearance_changed();
            break;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: paint(); return 0;
        case kWmMessage: app_.on_message(static_cast<Message>(wp)); return 0;
        case kWmToast: app_.on_notification(wp == 1); return 0;
        case kWmTray:
            if (notifier_) notifier_->on_tray(lp);
            return 0;
        case WM_CLOSE: app_.closing(); break;
        case WM_DESTROY:
            RevokeDragDrop(hwnd_);
            PostQuitMessage(0);
            return 0;
        default: break;
    }
    if (result) return *result;
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

LRESULT WindowsHost::on_create() {
    dpi_ = window_dpi(hwnd_);
    own_frame_ = !desktop_composed();
    // Mica: the frame extends over the whole window and the system draws the backdrop behind it (Windows 11 22H2); where that is refused the
    // window is a solid colour.
    const int corner = kRound;
    set_window_attribute(hwnd_, kWindowCornerPreference, &corner, sizeof corner);
    const int backdrop = kMainWindowBackdrop;
    backdrop_ = app_.painter().graphics().see_through() && !env::flag("CB_NO_BACKDROP") && set_window_attribute(hwnd_, kSystemBackdropType, &backdrop, sizeof backdrop);
    if (backdrop_) {
        extend_frame(hwnd_);
        // with "accent colour on title bars" on, the system paints its (unused) caption strip in the accent colour over the backdrop: none
        const DWORD none = kColorNone;
        set_window_attribute(hwnd_, kCaptionColor, &none, sizeof none);
    }
    app_.created();
    notifier_ = std::make_unique<Notifier>(hwnd_, kWmToast, kWmTray);
    RegisterDragDrop(hwnd_, &drop_);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);   // (the system takes its caption away: WM_NCCALCSIZE)
    return 0;
}

LRESULT WindowsHost::on_nc_calc_size(WPARAM wp, LPARAM lp) {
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

LRESULT WindowsHost::on_nc_hit_test(WPARAM wp, LPARAM lp) {
    const LRESULT system = DefWindowProcW(hwnd_, WM_NCHITTEST, wp, lp);
    if (system != HTCLIENT) return system;   // the side and bottom borders
    POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    ScreenToClient(hwnd_, &p);
    const RECT rc = client();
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
    switch (app_.zone_at(dip(p.x, dpi_), dip(p.y, dpi_))) {
        case Zone::Close: return HTCLOSE;
        case Zone::Maximize: return HTMAXBUTTON;
        case Zone::Minimize: return HTMINBUTTON;
        case Zone::Icon: return HTSYSMENU;
        case Zone::Caption: return HTCAPTION;
        case Zone::Page: break;
    }
    return HTCLIENT;
}

Control button_of(WPARAM hit) {
    return hit == HTCLOSE ? Control::CaptionClose : hit == HTMAXBUTTON ? Control::CaptionMaximize : hit == HTMINBUTTON ? Control::CaptionMinimize : Control::None;
}

LRESULT WindowsHost::on_nc_mouse_move(WPARAM wp, LPARAM lp) {
    app_.caption_hover(button_of(wp));
    if (!tracking_) {
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE | TME_NONCLIENT, hwnd_, 0};
        tracking_ = TrackMouseEvent(&t) != FALSE;
    }
    return own_frame_ ? 0 : DefWindowProcW(hwnd_, WM_NCMOUSEMOVE, wp, lp);   // (without composition it would draw a caption button of its own)
}

std::optional<LRESULT> WindowsHost::on_nc_left_down(WPARAM wp) {
    if (wp == HTSYSMENU) {   // a click on the icon
        show_system_menu(8, kTitleBarHeight);
        return 0;
    }
    if (button_of(wp) == Control::None) return std::nullopt;
    app_.caption_down(button_of(wp));
    return 0;
}

std::optional<LRESULT> WindowsHost::on_nc_right_up(WPARAM wp, LPARAM lp) {
    if (wp != HTCAPTION && wp != HTSYSMENU) return std::nullopt;
    system_menu(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
    return 0;
}

LRESULT WindowsHost::on_mouse_move(WPARAM wp, LPARAM lp) {
    app_.mouse_moved(x_of(lp), y_of(lp), (wp & MK_LBUTTON) != 0);
    if (!tracking_) {
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, hwnd_, 0};
        tracking_ = TrackMouseEvent(&t) != FALSE;
    }
    return 0;
}

LRESULT WindowsHost::on_mouse_wheel(WPARAM wp, LPARAM lp) {
    POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    ScreenToClient(hwnd_, &p);
    app_.wheel(dip(p.x, dpi_), dip(p.y, dpi_), GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA);
    return 0;
}

LRESULT WindowsHost::on_size(WPARAM wp) {
    const RECT rc = client();
    if (canvas_) canvas_->resize(static_cast<UINT>(std::max<LONG>(1, rc.right)), static_cast<UINT>(std::max<LONG>(1, rc.bottom)));
    app_.resized(wp == SIZE_MAXIMIZED);
    return 0;
}

LRESULT WindowsHost::on_dpi_changed(WPARAM wp, LPARAM lp) {
    dpi_ = HIWORD(wp);
    const RECT* r = reinterpret_cast<const RECT*>(lp);
    SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
    app_.resized(IsZoomed(hwnd_) != FALSE);
    return 0;
}

LRESULT WindowsHost::on_get_min_max_info(LPARAM lp) {
    auto* info = reinterpret_cast<MINMAXINFO*>(lp);
    RECT wr{}, cr{};
    if (hwnd_ != nullptr && GetWindowRect(hwnd_, &wr) && GetClientRect(hwnd_, &cr)) {
        info->ptMinTrackSize.x = static_cast<LONG>(kMinWidth * scale()) + (wr.right - wr.left) - (cr.right - cr.left);
        info->ptMinTrackSize.y = static_cast<LONG>(kMinHeight * scale()) + (wr.bottom - wr.top) - (cr.bottom - cr.top);
    }
    return 0;
}

bool WindowsHost::on_key(WPARAM wp, LPARAM lp, bool alt) {
    return app_.key_down(key_of(wp), (GetKeyState(VK_CONTROL) & 0x8000) != 0, alt, (lp & (1 << 30)) != 0);
}

void WindowsHost::on_char(WPARAM wp) {
    if (wp < 32 || wp == 127) return;
    const wchar_t unit = static_cast<wchar_t>(wp);
    if (unit >= 0xD800 && unit <= 0xDBFF) {   // the first half of a surrogate pair waits for the second
        pending_high_ = unit;
        return;
    }
    std::wstring text(1, unit);
    if (pending_high_ != 0 && unit >= 0xDC00 && unit <= 0xDFFF) text = std::wstring{pending_high_, unit};
    pending_high_ = 0;
    app_.typed(narrow(text));
}

void WindowsHost::make_canvas() {
    const RECT rc = client();
    auto& graphics = static_cast<WindowsGraphics&>(app_.painter().graphics());   // (make_graphics of window_canvas_d2d.cpp makes no other)
    canvas_ = graphics.window_canvas(hwnd_, static_cast<UINT>(std::max<LONG>(1, rc.right)), static_cast<UINT>(std::max<LONG>(1, rc.bottom)));
}

void WindowsHost::paint() {
    PAINTSTRUCT ps;
    BeginPaint(hwnd_, &ps);
    if (!canvas_) make_canvas();
    if (canvas_) {
        canvas_->begin(scale());
        app_.paint(*canvas_);
        if (!canvas_->end()) canvas_.reset();
    }
    EndPaint(hwnd_, &ps);
}

// The system menu (Restore, Move, Size, Minimize, Maximize, Close) where a click on the icon or a right click on the title bar asks for it. The window has
// no WS_SYSMENU (that would make the system draw its caption buttons over ours), so the menu is shown by hand.
void WindowsHost::system_menu(POINT screen) {
    const HMENU menu = GetSystemMenu(hwnd_, FALSE);
    if (menu == nullptr) return;
    const bool zoomed = IsZoomed(hwnd_) != FALSE;
    EnableMenuItem(menu, SC_RESTORE, MF_BYCOMMAND | (zoomed ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(menu, SC_MAXIMIZE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
    EnableMenuItem(menu, SC_SIZE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
    EnableMenuItem(menu, SC_MOVE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
    const UINT command = static_cast<UINT>(TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, screen.x, screen.y, hwnd_, nullptr));
    if (command != 0) PostMessageW(hwnd_, WM_SYSCOMMAND, command, 0);
}

void WindowsHost::set_clipboard(const std::string& text) {
    std::string lines;
    for (const char c : text) lines += c == '\n' ? std::string("\r\n") : std::string(1, c);
    if (!OpenClipboard(hwnd_)) return;
    const std::wstring wide = widen(lines);
    EmptyClipboard();
    const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (wide.size() + 1) * sizeof(wchar_t));
    if (memory != nullptr) {
        std::memcpy(GlobalLock(memory), wide.c_str(), (wide.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(memory);
        if (SetClipboardData(CF_UNICODETEXT, memory) == nullptr) GlobalFree(memory);
    }
    CloseClipboard();
}

std::optional<std::string> WindowsHost::clipboard() {
    if (!OpenClipboard(hwnd_)) return std::nullopt;
    std::optional<std::string> text;
    if (const HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* wide = static_cast<const wchar_t*>(GlobalLock(h))) {
            text = narrow(wide);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return text;
}

}  // namespace

// A copy of this program that has no console, running the window.
bool start_window_process(const WindowStart& start) {
    wchar_t exe[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    std::wstring command = L"\"" + std::wstring(exe) + L"\" app --in-process" + (start.updated ? L" --updated" : L"") + (start.board.empty() ? std::wstring() : L" --board \"" + widen(start.board) + L"\"") +
                           (start.file.empty() ? std::wstring() : L" \"" + widen(start.file) + L"\"");
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

int open_window(const WindowStart& start) {
    // Started from Explorer or a shortcut (the only process on its console): the console goes away and the window runs here. Started from a
    // terminal: the window runs in a detached copy and the prompt comes back at once.
    DWORD ids[4] = {};
    const DWORD attached = GetConsoleProcessList(ids, static_cast<DWORD>(std::size(ids)));
    if (attached >= 2 && !start.in_process) {
        if (start_window_process(start)) return kExitOk;
    } else if (attached == 1) {
        ShowWindow(GetConsoleWindow(), SW_HIDE);
        FreeConsole();
    }
    WindowsHost host;
    if (start.updated) host.app().say_updated();
    if (!start.file.empty()) host.app().open_at_start(fs::from_text(start.file));
    if (!start.board.empty()) host.app().open_board_at_start(fs::from_text(start.board));
    return host.run();
}

}  // namespace cb::app::window
