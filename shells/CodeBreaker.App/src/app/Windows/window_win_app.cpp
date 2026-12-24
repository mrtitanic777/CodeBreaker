// app/Windows/window_win_app.cpp -- the window: its creation and message loop, the theme, the layout, the paint, the focus, the system menu and the Language list.
// cb-unity: alone
#include "app/Windows/window_win_app.hpp"

namespace cb::app::window::native {

// Windows' "Animation effects" (Settings > Accessibility > Visual effects): when off, nothing in the window moves on its own.
bool ww_animations_on() {
    BOOL on = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return true;
    return on != FALSE;
}

bool ww_system_dark() {
    DWORD value = 1;
    return read_user_value(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", REG_DWORD, &value, sizeof value) != 0 && value == 0;
}

// The accent colour for the theme: the Windows accent palette's "dark 1" on light, "light 2" on dark (what Windows' own filled buttons use); 0 when
// the palette cannot be read (the design's default blue is used).
std::uint32_t ww_accent(bool dark) {
    BYTE palette[32] = {};
    if (read_user_value(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent", L"AccentPalette", REG_BINARY, palette, sizeof palette) < sizeof palette) return 0;
    const BYTE* c = palette + (dark ? 1 : 4) * 4;   // R, G, B, A
    return (static_cast<std::uint32_t>(c[0]) << 16) | (static_cast<std::uint32_t>(c[1]) << 8) | c[2];
}

namespace {

// The files of a drag, when it holds files (all of them: several files are converted one after another).
std::vector<stdfs::path> ww_files(IDataObject* data) {
    FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    std::vector<stdfs::path> result;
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

}  // namespace

HRESULT WwDropTarget::DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) {
    acceptable_ = app_->can_take_files() && !ww_files(data).empty();
    *effect = acceptable_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    app_->drag_changed(acceptable_);
    return S_OK;
}

HRESULT WwDropTarget::DragOver(DWORD, POINTL, DWORD* effect) {
    *effect = acceptable_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    return S_OK;
}

HRESULT WwDropTarget::DragLeave() {
    app_->drag_changed(false);
    return S_OK;
}

HRESULT WwDropTarget::Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) {
    app_->drag_changed(false);
    *effect = DROPEFFECT_NONE;
    if (!acceptable_) return S_OK;
    const std::vector<stdfs::path> files = ww_files(data);
    if (!files.empty()) {
        *effect = DROPEFFECT_COPY;
        if (!app_->drop_on_tool(files) && !app_->drop_on_board(files)) app_->add_files(files);
    }
    return S_OK;
}

// A drop while the Tools page shows a tool: the first drop box that takes it gets it (two files on a two-input tool fill both). False: not for the page.
bool WwApp::drop_on_tool(const std::vector<stdfs::path>& files) {
    if (model_.page != Page::Tools || model_.tool_selected < 0) return false;
    const tools::Tool& tool = tools::all()[static_cast<std::size_t>(model_.tool_selected)];
    std::size_t next = 0;
    bool any = false;
    for (std::size_t i = 0; i < tool.inputs.size() && next < files.size(); ++i) {
        std::error_code ec;
        const bool folder = stdfs::is_directory(files[next], ec);
        if (!tools::accepts(tool.inputs[i], folder)) continue;
        set_tool_input(static_cast<int>(i), fs::to_text(files[next]));
        ++next;
        any = true;
    }
    if (!any) model_.status_text = tool.inputs.empty() ? tool.title + " takes nothing to drop" : "That is not what " + tool.title + " takes";
    invalidate();
    return true;
}

void WwApp::drag_changed(bool over) {
    if (model_.dragging == over) return;
    model_.dragging = over;
    invalidate();
}

bool WwApp::create_window() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &WwApp::proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = kWwClass;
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
    hwnd_ = CreateWindowExW(0, kWwClass, L"CodeBreaker", WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX, fills ? desk.left : CW_USEDEFAULT, fills ? desk.top : CW_USEDEFAULT, w, h, nullptr, nullptr, wc.hInstance, this);
    return hwnd_ != nullptr;
}

int WwApp::run() {
    if (FAILED(OleInitialize(nullptr))) return kWwExitCannotStart;
    set_app_identity();   // (this process is "CodeBreaker" to the taskbar and the notification centre)
    taskbar_message_ = RegisterWindowMessageW(L"TaskbarButtonCreated");
    recent_ = recent::load(recent::store_file(convert::settings_file()));
    settings::attach_found(config::current());   // (a JDK, Visual Studio, CMake ... this computer has: config/attached_tools.json, which Advanced shows)
    use_monitor_dpi();
    if (!painter_.ok()) {
        err_text("codebreaker: this computer has neither Direct2D nor GDI+ to draw with\n");
        return kWwExitCannotStart;
    }
    theme_ = settings::remembered_theme();
    model_.developer_tools = settings::remembered_developer_tools();
    model_.platforms = convert::platform_summary();
    model_.drop_hint = convert::drop_hint();
    set_language_list(convert::targets_for({}));
    if (!create_window()) return kWwExitCannotStart;
    refresh_recent();
    update_here_ = update::this_installation();
    update_tick();
    SetTimer(hwnd_, kWwMinuteTimer, kWwMinuteMs, nullptr);
    SetTimer(hwnd_, kWwScoresTimer, kWwScoresMs, nullptr);
    if (initial_file_.empty()) start_welcome();   // (a window opened on a file goes straight to work)
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    UpdateWindow(hwnd_);
    if (std::error_code ec; !initial_board_.empty() && stdfs::is_directory(initial_board_, ec)) open_board({}, initial_board_);   // (a board already kept)
    else if (!initial_board_.empty()) open_board(initial_board_, {});
    else if (!initial_file_.empty()) add_files({initial_file_});
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    update_cancel_ = true;
    if (update_worker_.joinable()) {
        if (model_.update.open && model_.update.phase == UpdateBox::Phase::Working && model_.update.fraction >= 0) update_worker_.join();   // (files may be moving)
        else if (update_worker_busy_) ExitProcess(static_cast<UINT>(msg.wParam));   // (only a question to GitHub, which can take long to fail)
        else update_worker_.join();
    }
    leaders_cancel_ = true;
    if (leaders_worker_.joinable()) leaders_worker_.join();
    board_cancel_ = true;
    if (board_worker_.joinable()) board_worker_.join();   // (the scan stops between files; nothing is half-kept: a board is saved only when whole)
    if (running_) {   // closed with a conversion under way: ask it to stop, wait a little, then end the process (the staging folder is its own)
        cancel_ = true;
        for (int i = 0; i < 30 && running_; ++i) Sleep(100);
        if (worker_.joinable()) {
            if (running_) ExitProcess(0);
            worker_.join();
        }
    }
    // What holds COM objects lets go of them first: released after OleUninitialize, they call into code that has been unloaded.
    taskbar_.release();
    notifier_.reset();
    OleUninitialize();
    return static_cast<int>(msg.wParam);
}

void WwApp::apply_theme() {
    model_.dark = theme_ == settings::Theme::Dark || (theme_ == settings::Theme::System && ww_system_dark());
    look_.dark = model_.dark;
    look_.accent = ww_accent(model_.dark);
    look_.backdrop = backdrop_;
    const BOOL dark = model_.dark ? TRUE : FALSE;
    set_window_attribute(hwnd_, kWwUseImmersiveDarkMode, &dark, sizeof dark);
}

void WwApp::relayout() {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    layout_ = compute_layout(model_.view, ww_dip(rc.right - rc.left, dpi_), ww_dip(rc.bottom - rc.top, dpi_), kRailWidth, extras_for(model_, model_.view));
}

void WwApp::make_canvas() {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    canvas_ = painter_.graphics().window_canvas(hwnd_, static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left)), static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top)));
}

void WwApp::paint() {
    PAINTSTRUCT ps;
    BeginPaint(hwnd_, &ps);
    if (!canvas_) make_canvas();
    if (canvas_) {
        canvas_->begin(static_cast<float>(dpi_) / 96.0f);
        painter_.paint(canvas_.get(), model_, layout_, look_);
        if (!canvas_->end()) canvas_.reset();
    }
    EndPaint(hwnd_, &ps);
}

Control WwApp::control_at(LPARAM lp) const {
    return hit_test(layout_, model_.view, ww_dip(GET_X_LPARAM(lp), dpi_), ww_dip(GET_Y_LPARAM(lp), dpi_));
}

Control WwApp::control_at_screen(POINT screen) const {
    ScreenToClient(hwnd_, &screen);
    return hit_test(layout_, model_.view, ww_dip(screen.x, dpi_), ww_dip(screen.y, dpi_));
}

void WwApp::set_hot(Control c, int index) {
    if (model_.hot == c && model_.hot_index == index) return;
    model_.hot = c;
    model_.hot_index = index;
    invalidate();
}

void WwApp::move_focus(bool backwards) {
    std::vector<PageHit> order;
    if (model_.page == Page::Tools) {
        order = focus_order_tools(model_);
    } else if (model_.page == Page::Settings) {
        order = focus_order_settings(model_);
    } else if (model_.page == Page::Board) {
        order = focus_order_board(model_);
    } else {
        order = focus_order_convert(layout_, model_);
        for (const Control c : {Control::NavConvert, Control::NavTools, Control::NavBoard, Control::NavSettings}) order.push_back({c, -1});
    }
    if (order.empty()) return;
    std::size_t at = order.size();
    for (std::size_t i = 0; i < order.size(); ++i)
        if (order[i].control == model_.focus && (order[i].index == model_.focus_index || (model_.page == Page::Convert && order[i].index < 0))) at = i;
    std::size_t next = 0;
    if (at == order.size()) next = backwards ? order.size() - 1 : 0;
    else next = backwards ? (at + order.size() - 1) % order.size() : (at + 1) % order.size();
    set_focus(order[next].control, order[next].index);
    if (model_.page == Page::Settings && order[next].control != Control::NavConvert && order[next].index >= 0) {   // keep the field in view
        const SettingsLayout sl = compute_settings_layout(layout_, model_);
        const std::size_t f = static_cast<std::size_t>(order[next].index);
        const Control c = order[next].control;
        const std::vector<Rect>& rows = c == Control::Locate ? sl.capability_rows : c == Control::ToolTileButton || c == Control::ToolTileGet ? sl.tiles
                                        : c == Control::ToolAttach ? sl.attach_rows : sl.field_rows;
        if (c != Control::SettingsNav && f < rows.size()) {
            const Rect& r = rows[f];
            if (r.y < sl.fields_area.y) model_.setting_scroll = std::max(0.0f, model_.setting_scroll - (sl.fields_area.y - r.y) - 24);
            else if (r.bottom() > sl.fields_area.bottom()) model_.setting_scroll += r.bottom() - sl.fields_area.bottom() + 24;
        }
    }
    invalidate();
}

void WwApp::activate(Control c) {
    if (!control_enabled(c, model_.view)) return;
    switch (c) {
        case Control::Plus:
        case Control::Browse:
        case Control::TryAnother: browse(); break;
        case Control::Cancel: cancel_conversion(); break;
        case Control::OpenFolder: open_output(); break;
        case Control::CopyPath: copy_output_path(); break;
        case Control::Language: open_language_list(!model_.language_open); break;
        case Control::CaptionMinimize: PostMessageW(hwnd_, WM_SYSCOMMAND, SC_MINIMIZE, 0); break;
        case Control::CaptionMaximize: PostMessageW(hwnd_, WM_SYSCOMMAND, IsZoomed(hwnd_) ? SC_RESTORE : SC_MAXIMIZE, 0); break;
        case Control::CaptionClose: PostMessageW(hwnd_, WM_SYSCOMMAND, SC_CLOSE, 0); break;
        case Control::None: break;
    }
}

// The system file picker.
void WwApp::browse() {
    if (!can_take_files()) return;
    std::wstring programs;
    for (const std::string& e : convert::program_extensions()) programs += (programs.empty() ? L"*" : L";*") + widen(e);
    add_files(choose_files(hwnd_, L"Choose a program", {{L"Programs and images", programs}, {L"All files", L"*.*"}}, true));   // (several files are converted one after another)
}

// The system menu (Restore, Move, Size, Minimize, Maximize, Close) where a click on the icon or a right click on the title bar asks for it. The window has
// no WS_SYSMENU (that would make the system draw its caption buttons over ours), so the menu is shown by hand.
void WwApp::show_system_menu(POINT screen) {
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

void WwApp::open_output() {
    if (model_.output_path.empty()) return;
    ShellExecuteW(hwnd_, L"open", widen(model_.output_path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void WwApp::copy_output_path() {
    if (model_.output_path.empty() || !OpenClipboard(hwnd_)) return;
    const std::wstring text = widen(model_.output_path);
    EmptyClipboard();
    const HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
    if (mem != nullptr) {
        void* p = GlobalLock(mem);
        std::memcpy(p, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(mem);
        if (SetClipboardData(CF_UNICODETEXT, mem) == nullptr) GlobalFree(mem);
    }
    CloseClipboard();
}

// The list the translator gives for the file now chosen; the language stays the one chosen when the list still has it.
void WwApp::set_language_list(const std::vector<translate::capability::Target>& targets) {
    const std::string current = model_.languages.empty() ? convert::remembered_target() : model_.languages[static_cast<std::size_t>(model_.language_selected)].id;
    model_.languages = ww_items(targets);
    model_.language_selected = ww_index_of(model_.languages, current);
    model_.language_open = false;
    model_.language_hot = -1;
}

void WwApp::open_language_list(bool open) {
    if (open && (!control_enabled(Control::Language, model_.view) || model_.languages.empty())) return;
    model_.language_open = open;
    model_.language_hot = open ? model_.language_selected : -1;
    if (open) model_.focus = Control::Language;
    invalidate();
}

// The person chose a language: it is used from the next run and remembered for the next time the window starts.
void WwApp::choose_language(int index) {
    if (index < 0 || index >= static_cast<int>(model_.languages.size()) || !model_.languages[static_cast<std::size_t>(index)].supported) return;
    model_.language_selected = index;
    convert::remember_target(model_.languages[static_cast<std::size_t>(index)].id);
    invalidate();
}

// The keys of the Language control: Alt+Down or F4 opens it; in the list the arrows, Home and End move over the languages that can be chosen, Enter or
// Space chooses, Esc closes; closed, Up and Down change the language directly (as a ComboBox does).
void WwApp::language_key(WPARAM key, bool alt) {
    const auto& items = model_.languages;
    if (!model_.language_open) {
        if (key == VK_F4 || (alt && (key == VK_DOWN || key == VK_UP))) {
            open_language_list(true);
        } else if (key == VK_DOWN || key == VK_UP) {
            if (control_enabled(Control::Language, model_.view)) choose_language(language_next_enabled(items, model_.language_selected, key == VK_DOWN ? 1 : -1));
        }
        return;
    }
    switch (key) {
        case VK_DOWN: model_.language_hot = language_next_enabled(items, model_.language_hot, 1); break;
        case VK_UP: model_.language_hot = language_next_enabled(items, model_.language_hot, -1); break;
        case VK_HOME: model_.language_hot = language_next_enabled(items, -1, 1); break;
        case VK_END: model_.language_hot = language_next_enabled(items, static_cast<int>(items.size()), -1); break;
        case VK_RETURN:
        case VK_SPACE:
            choose_language(model_.language_hot);
            open_language_list(false);
            break;
        case VK_ESCAPE:
        case VK_F4: open_language_list(false); break;
        default: break;
    }
    invalidate();
}


}  // namespace cb::app::window::native
