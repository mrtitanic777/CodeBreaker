// app/window/app.cpp -- the window: its creation and message loop, the theme, the layout, the paint, the focus, the system menu and the Language list.
// cb-unity: alone
#include "app/window/app.hpp"

namespace cb::app::window::ui {

// Files dropped on the window: the page takes them, or they are converted.
void WwApp::dropped(const std::vector<stdfs::path>& files) {
    drag_changed(false);
    if (files.empty() || !can_take_files()) return;
    if (!drop_on_tool(files) && !drop_on_board(files)) add_files(files);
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

// Before there is a window: what it will show. False: this computer has nothing to draw it with.
bool WwApp::prepare() {
    recent_ = recent::load(recent::store_file(convert::settings_file()));
    settings::attach_found(config::current());   // (a JDK, Visual Studio, CMake ... this computer has: config/attached_tools.json, which Advanced shows)
    if (!painter_.ok()) {
        err_text("codebreaker: this computer has nothing to draw a window with\n");
        return false;
    }
    theme_ = settings::remembered_theme();
    model_.developer_tools = settings::remembered_developer_tools();
    model_.platforms = convert::platform_summary();
    model_.drop_hint = convert::drop_hint();
    set_language_list(convert::targets_for({}));
    return true;
}

// The window exists, and is not on the screen yet.
void WwApp::created() {
    created_ = true;
    apply_theme();
}

void WwApp::before_shown() {
    refresh_recent();
    update_here_ = update::this_installation();
    update_tick();
    host_->set_timer(kWwMinuteTimer, kWwMinuteMs);
    host_->set_timer(kWwScoresTimer, kWwScoresMs);
    if (initial_file_.empty()) start_welcome();   // (a window opened on a file goes straight to work)
}

void WwApp::shown() {
    if (std::error_code ec; !initial_board_.empty() && stdfs::is_directory(initial_board_, ec)) open_board({}, initial_board_);   // (a board already kept)
    else if (!initial_board_.empty()) open_board(initial_board_, {});
    else if (!initial_file_.empty()) add_files({initial_file_});
}

// The window is gone: what still runs is stopped.
void WwApp::finish() {
    update_cancel_ = true;
    if (update_worker_.joinable()) {
        if (model_.update.open && model_.update.phase == UpdateBox::Phase::Working && model_.update.fraction >= 0) update_worker_.join();   // (files may be moving)
        else if (update_worker_busy_) end_process(kExitOk);   // (only a question to GitHub, which can take long to fail)
        else update_worker_.join();
    }
    leaders_cancel_ = true;
    if (leaders_worker_.joinable()) leaders_worker_.join();
    board_cancel_ = true;
    if (board_worker_.joinable()) board_worker_.join();   // (the scan stops between files; nothing is half-kept: a board is saved only when whole)
    if (!running_ && !worker_.joinable()) return;
    cancel_ = true;   // closed with a conversion under way: ask it to stop, wait a little, then end the process (the staging folder is its own)
    for (int i = 0; i < 30 && running_; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (running_) end_process(kExitOk);
    if (worker_.joinable()) worker_.join();
}

void WwApp::apply_theme() {
    model_.dark = theme_ == settings::Theme::Dark || (theme_ == settings::Theme::System && system_dark());
    look_.dark = model_.dark;
    look_.accent = system_accent(model_.dark);
    look_.backdrop = host_->backdrop();
    host_->theme_applied(model_.dark);
}

void WwApp::relayout() { layout_ = compute_layout(model_.view, host_->width(), host_->height(), kRailWidth, extras_for(model_, model_.view)); }

void WwApp::paint(Canvas& canvas) {
    look_.rounded_corners = host_->rounded_corners();
    painter_.paint(&canvas, model_, layout_, look_);
}

void WwApp::show_on_taskbar(TaskbarState state, int percent) {
    taskbar_ = state;
    host_->set_taskbar(state, percent);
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
        case Control::CaptionMinimize: host_->minimize(); break;
        case Control::CaptionMaximize: host_->maximize_or_restore(); break;
        case Control::CaptionClose: host_->close(); break;
        case Control::None: break;
    }
}

// The system file picker.
void WwApp::browse() {
    if (!can_take_files()) return;
    add_files(host_->choose_files("Choose a program", {{"Programs and images", convert::program_extensions()}, {"All files", {}}}, true));   // (several files are converted one after another)
}

void WwApp::open_output() {
    if (model_.output_path.empty()) return;
    host_->open(model_.output_path);
}

void WwApp::copy_output_path() {
    if (!model_.output_path.empty()) host_->set_clipboard(model_.output_path);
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
void WwApp::language_key(Key key, bool alt) {
    const auto& items = model_.languages;
    if (!model_.language_open) {
        if (key == kKeyF4 || (alt && (key == kKeyDown || key == kKeyUp))) {
            open_language_list(true);
        } else if (key == kKeyDown || key == kKeyUp) {
            if (control_enabled(Control::Language, model_.view)) choose_language(language_next_enabled(items, model_.language_selected, key == kKeyDown ? 1 : -1));
        }
        return;
    }
    switch (key) {
        case kKeyDown: model_.language_hot = language_next_enabled(items, model_.language_hot, 1); break;
        case kKeyUp: model_.language_hot = language_next_enabled(items, model_.language_hot, -1); break;
        case kKeyHome: model_.language_hot = language_next_enabled(items, -1, 1); break;
        case kKeyEnd: model_.language_hot = language_next_enabled(items, static_cast<int>(items.size()), -1); break;
        case kKeyEnter:
        case kKeySpace:
            choose_language(model_.language_hot);
            open_language_list(false);
            break;
        case kKeyEscape:
        case kKeyF4: open_language_list(false); break;
        default: break;
    }
    invalidate();
}


}  // namespace cb::app::window::ui
