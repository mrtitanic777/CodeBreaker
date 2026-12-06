// app/window_win_pages.cpp -- the rail, the Tools page and the Settings page: text entry, the tools, choosing a file or a folder for a field, and a form's drop-down.
// cb-unity: alone
#ifdef _WIN32
#include "app/window_win_app.hpp"

namespace cb::app::window::native {

PageHit WwApp::hit_at(float x, float y) const {
    if (layout_.rail.contains(x, y)) return hit_test_rail(layout_, x, y);
    switch (model_.page) {
        case Page::Tools: return hit_test_tools(compute_tools_layout(layout_, model_), model_, x, y);
        case Page::Settings: return hit_test_settings(compute_settings_layout(layout_, model_), model_, x, y);
        case Page::Board: return hit_test_board(compute_board_layout(layout_, model_), model_, x, y);
        default: return hit_test_convert(layout_, model_, x, y);
    }
}

PageHit WwApp::hit_at(LPARAM lp) const { return hit_at(ww_dip(GET_X_LPARAM(lp), dpi_), ww_dip(GET_Y_LPARAM(lp), dpi_)); }

void WwApp::set_page(Page page) {
    if (model_.page == page) return;
    blur();
    model_.field_popup = -1;
    model_.language_open = false;
    model_.page = page;
    sync_board_title();
    model_.focus = Control::None;
    model_.focus_index = -1;
    if (page == Page::Tools && model_.tool_rows.empty()) ww_fill_tool_rows(model_);
    if (page == Page::Settings) {
        model_.settings_advanced = false;
        fill_settings();
    }
    if (page == Page::Board && !model_.board && !model_.board_busy && !board_tried_last_) {   // the board open last comes back as it was, with no extraction
        board_tried_last_ = true;
        try {
            const stdfs::path last = ww_boards_root() / "last.txt";
            std::error_code ec;
            if (stdfs::is_regular_file(last, ec)) open_board({}, fs::from_text(text::trim(fs::read_text(last))));
        } catch (const std::exception&) {}
    }
    relayout();
    invalidate();
}

std::string* WwApp::edit_target() {
    if (model_.focus == Control::ToolSearch) return &model_.tool_query;
    if (model_.focus == Control::SettingsSearch) return &model_.settings_query;
    if (model_.focus == Control::BoardSearch) return &model_.board_query;
    if (model_.focus == Control::BoardLeadersSearch) return &model_.board_leaders_query;
    if (model_.focus != Control::Field || model_.focus_index < 0) return nullptr;
    std::vector<FieldItem>& fields = model_.page == Page::Settings ? model_.setting_fields : model_.tool_fields;
    if (static_cast<std::size_t>(model_.focus_index) >= fields.size()) return nullptr;
    FieldItem& f = fields[static_cast<std::size_t>(model_.focus_index)];
    return f.kind == 0 || f.kind == 1 || f.kind == 2 || f.kind == 6 ? &f.text : nullptr;
}

void WwApp::set_focus(Control c, int index) {
    if (model_.focus != c || model_.focus_index != index) blur();
    model_.focus = c;
    model_.focus_index = index;
    if (const std::string* text = edit_target()) model_.caret = static_cast<int>(text->size());
    invalidate();
}

// Something the person typed or chose in a field of the selected tool, or in the search box: the page follows.
void WwApp::edited() {
    if (model_.page == Page::Board && model_.focus == Control::BoardLeadersSearch) {
        board_search_leaders(model_);
        invalidate();
        return;
    }
    if (model_.page == Page::Board) {
        refresh_board();
        return;
    }
    if (model_.page == Page::Settings && model_.focus == Control::SettingsSearch) {   // Advanced: the right side shows what matches
        fill_settings();
        invalidate();
        return;
    }
    if (model_.page == Page::Tools) {
        if (model_.focus == Control::ToolSearch) {
            ww_fill_tool_rows(model_);
            model_.tool_scroll = 0;
        } else if (model_.tool_selected >= 0) {
            tools::Values& v = tool_values_[model_.tool_selected];
            for (std::size_t i = 0; i < model_.tool_fields.size() && i < v.inputs.size(); ++i) v.inputs[i] = model_.tool_fields[i].text;
            v.choice = model_.tool_choice;
            model_.tool_can_run = !tools::missing(tools::all()[static_cast<std::size_t>(model_.tool_selected)], v).has_value();
            // a module field: what has been typed searches the work folder's modules, and the matches drop down under it
            if (model_.focus == Control::Field && model_.focus_index >= 0 && static_cast<std::size_t>(model_.focus_index) < model_.tool_fields.size()) {
                FieldItem& f = model_.tool_fields[static_cast<std::size_t>(model_.focus_index)];
                if (f.kind == 6) {
                    f.choices = tools::filter_modules(work_modules(), f.text, 8);
                    if (f.choices.size() == 1 && text::lower(f.choices.front()) == text::lower(f.text)) f.choices.clear();   // (it is chosen)
                    model_.field_popup = f.choices.empty() ? -1 : model_.focus_index;
                    model_.language_hot = 0;
                    if (f.choices.empty() && work_modules().empty()) model_.status_text = "No modules: the work folder has none (Settings)";
                }
            }
        }
    }
    invalidate();
}

// A setting changed on the Settings page is written to settings.json when the field is left, a switch or a choice when it is changed.
void WwApp::commit_setting(int field) {
    if (model_.page != Page::Settings || field < 0 || static_cast<std::size_t>(field) >= model_.setting_fields.size()) return;
    const FieldItem& f = model_.setting_fields[static_cast<std::size_t>(field)];
    if (static_cast<std::size_t>(field) >= model_.setting_keys.size()) return;
    const std::string& key = model_.setting_keys[static_cast<std::size_t>(field)];
    if (key == kWwDeveloperKey) {   // Show developer tools: the list follows at once
        model_.developer_tools = !f.text.empty();
        settings::remember_developer_tools(model_.developer_tools);
        if (!model_.developer_tools && model_.tool_selected >= 0 && tools::all()[static_cast<std::size_t>(model_.tool_selected)].developer) {
            model_.tool_selected = -1;
            model_.tool_fields.clear();
        }
        ww_fill_tool_rows(model_);
        model_.status_text = model_.developer_tools ? "Developer tools are shown" : "Developer tools are hidden";
        return;
    }
    if (key.empty()) {   // the theme
        theme_ = f.text == "Light" ? settings::Theme::Light : f.text == "Dark" ? settings::Theme::Dark : settings::Theme::System;
        settings::remember_theme(theme_);
        apply_theme();
        return;
    }
    const std::string error = settings::write(settings_config_, key, f.text, f.kind == 4 ? settings::Kind::Toggle : f.kind == 0 ? settings::Kind::Path : settings::Kind::Text);
    model_.status_text = error.empty() ? "Saved: " + f.label : "Could not save " + f.label + ": " + error;
}

// The Settings page read again from settings.json (after Locate..., or moving between the main view and Advanced).
void WwApp::fill_settings(bool keep_scroll) {
    settings_config_ = config::Config::load(config::current().checkout_root());
    if (model_.settings_advanced) {
        settings_config_.look_on_host();   // (what a tool's value is when nothing names it: found on this computer)
        ww_fill_settings(model_, settings::rows(settings_config_), theme_, settings::tool_cards(settings_config_),
                         config::tools::catalog_of(settings_config_.checkout_root()));
    } else {
        ww_fill_settings(model_, settings::rows(settings_config_), theme_);
    }
    if (!keep_scroll) model_.setting_scroll = 0;
}

// Change... or Locate... on a tool's tile, Attach... on a row of the tools that can be attached: the person picks its folder (or its program),
// and it is attached when it is that tool.
void WwApp::attach_tool(const ToolTileItem& tile) {
    const std::string chosen = ww_choose_path(hwnd_, tile.folder);
    if (chosen.empty()) return;
    const std::string error = settings::attach(settings_config_, tile.id, chosen);
    fill_settings(true);
    model_.status_text = error.empty() ? "Attached: " + tile.name : "Not attached: " + error;
    invalidate();
}

void WwApp::open_advanced(bool open) {
    blur();
    model_.field_popup = -1;
    model_.settings_advanced = open;
    model_.settings_query.clear();
    fill_settings();
    model_.focus = open ? Control::SettingsBack : Control::SettingsAdvanced;
    model_.focus_index = -1;
    invalidate();
}

// Locate... on a row of what this computer cannot convert yet: the tool's file or folder is written to its setting, and the rows are read again.
void WwApp::locate_tool(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= model_.capabilities.size()) return;
    const CapabilityItem c = model_.capabilities[static_cast<std::size_t>(index)];
    const std::string chosen = ww_choose_path(hwnd_, c.folder);
    if (chosen.empty()) return;
    const std::string error = settings::write(settings_config_, c.key, chosen, settings::Kind::Path);
    fill_settings();
    model_.status_text = error.empty() ? "Saved: " + settings::plain_label(c.key) : "Could not save " + settings::plain_label(c.key) + ": " + error;
    invalidate();
}

void WwApp::blur() {
    if (model_.page == Page::Settings && model_.focus == Control::Field && model_.focus_index >= 0 &&
        static_cast<std::size_t>(model_.focus_index) < model_.setting_keys.size() && !model_.setting_keys[static_cast<std::size_t>(model_.focus_index)].empty())
        commit_setting(model_.focus_index);
}

void WwApp::insert_text(const std::string& utf8) {
    std::string* text = edit_target();
    if (text == nullptr || utf8.empty()) return;
    const std::size_t at = std::min(static_cast<std::size_t>(std::max(0, model_.caret)), text->size());
    text->insert(at, utf8);
    model_.caret = static_cast<int>(at + utf8.size());
    edited();
}

// Editing keys for the focused text box. True when the key was one.
bool WwApp::edit_key(WPARAM key, bool ctrl) {
    std::string* text = edit_target();
    if (text == nullptr) return false;
    std::size_t at = std::min(static_cast<std::size_t>(std::max(0, model_.caret)), text->size());
    switch (key) {
        case VK_BACK:
            if (at > 0) {
                const std::size_t from = ww_prev_char(*text, at);
                text->erase(from, at - from);
                model_.caret = static_cast<int>(from);
                edited();
            }
            return true;
        case VK_DELETE:
            if (at < text->size()) {
                text->erase(at, ww_next_char(*text, at) - at);
                edited();
            }
            return true;
        case VK_LEFT: model_.caret = static_cast<int>(ww_prev_char(*text, at)); invalidate(); return true;
        case VK_RIGHT: model_.caret = static_cast<int>(ww_next_char(*text, at)); invalidate(); return true;
        case VK_HOME: model_.caret = 0; invalidate(); return true;
        case VK_END: model_.caret = static_cast<int>(text->size()); invalidate(); return true;
        default: break;
    }
    if (ctrl && key == 'V' && OpenClipboard(hwnd_)) {   // paste (one line)
        if (const HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
            if (const auto* w = static_cast<const wchar_t*>(GlobalLock(h))) {
                std::string pasted = narrow(w);
                GlobalUnlock(h);
                for (char& c : pasted)
                    if (c == '\r' || c == '\n' || c == '\t') c = ' ';
                CloseClipboard();
                insert_text(pasted);
                return true;
            }
        }
        CloseClipboard();
        return true;
    }
    if (ctrl && key == 'A') {   // (no selection: select all clears the box, as a reset)
        return true;
    }
    return false;
}

void WwApp::select_tool(int tool) {
    blur();
    model_.field_popup = -1;
    if (tool >= 0 && !tool_values_.contains(tool)) tool_values_[tool] = tools::empty_values(tools::all()[static_cast<std::size_t>(tool)]);
    ww_load_tool(model_, tool, tool >= 0 ? tool_values_[tool] : tools::Values{});
    const bool this_run = tool >= 0 && tool == last_run_tool_;   // the output, bar and note belong to the tool that ran
    model_.tool_output = this_run ? last_output_ : std::string();
    model_.tool_note = this_run ? last_note_ : std::string();
    model_.tool_done = this_run && last_done_;
    model_.tool_running = this_run && run_ != nullptr;
    model_.tool_percent = this_run ? last_percent_ : -1;
    model_.tool_result = this_run ? last_result_ : std::string();
    model_.tool_elapsed = this_run ? last_elapsed_ : std::string();
    model_.output_scroll = 0;
    model_.focus = Control::ToolRow;
    model_.focus_index = tool;
    relayout();
    invalidate();
}

void WwApp::run_tool() {
    if (run_ != nullptr || model_.tool_selected < 0) return;
    const tools::Tool& tool = tools::all()[static_cast<std::size_t>(model_.tool_selected)];
    const tools::Values& values = tool_values_[model_.tool_selected];
    if (tools::missing(tool, values)) return;
    run_ = std::make_unique<tools::Run>(tools::build_argv(tool, values));
    last_run_tool_ = model_.tool_selected;
    last_output_.clear();
    last_note_ = "Running…";
    last_done_ = false;
    last_percent_ = -1;
    last_result_.clear();
    tool_started_ = std::chrono::steady_clock::now();
    last_elapsed_ = elapsed_clock(std::chrono::seconds{0});
    model_.tool_elapsed = last_elapsed_;
    model_.tool_result.clear();
    model_.tool_running = true;
    model_.tool_output.clear();
    model_.tool_note = last_note_;
    model_.tool_done = false;
    model_.tool_percent = -1;
    model_.output_scroll = 0;
    model_.activity = true;
    model_.status_text = "Running " + tool.title;
    SetTimer(hwnd_, kWwRunTimer, 80, nullptr);
    relayout();
    invalidate();
}

void WwApp::stop_tool() {
    if (run_ != nullptr) run_->stop();   // (the child this window started, and only it)
}

// The timer while a tool runs: its output and percentage into the page, and the end of the run.
void WwApp::poll_tool() {
    if (run_ == nullptr) {
        KillTimer(hwnd_, kWwRunTimer);
        return;
    }
    const tools::RunState s = run_->state();
    last_output_ = s.failure.empty() ? s.output : "Could not start: " + s.failure + "\n";
    last_percent_ = s.percent;
    last_elapsed_ = elapsed_clock(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - tool_started_));
    phase_ = std::fmod(phase_ + 0.045f, 2.0f);
    if (!s.running) {
        last_done_ = true;
        last_note_ = !s.failure.empty() ? "Could not start" : s.stopped ? "Stopped" : s.exit_code == 0 ? "Finished" : "Exit code " + std::to_string(s.exit_code);
        last_result_ = s.failure.empty() && !s.stopped ? fs::to_text(tools::result_folder(s.output)) : std::string();
        run_.reset();
        KillTimer(hwnd_, kWwRunTimer);
        model_.activity = false;
        model_.status_text = last_note_ == "Finished" ? "Done" : last_note_;
    }
    if (last_run_tool_ == model_.tool_selected) {
        model_.tool_output = last_output_;
        model_.tool_percent = last_percent_;
        model_.tool_note = last_note_;
        model_.tool_done = last_done_;
        model_.tool_running = run_ != nullptr;
        model_.tool_result = last_result_;
        model_.tool_elapsed = last_elapsed_;
        model_.tool_phase = phase_ <= 1.0f ? phase_ : 2.0f - phase_;
        model_.output_scroll = 0;
    }
    invalidate();
}

void WwApp::browse_field(int index, bool folder_wanted) {
    std::vector<FieldItem>& fields = model_.page == Page::Settings ? model_.setting_fields : model_.tool_fields;
    if (index < 0 || static_cast<std::size_t>(index) >= fields.size()) return;
    FieldItem& f = fields[static_cast<std::size_t>(index)];
    bool folder = f.kind == 1 || folder_wanted || (f.kind == 5 && f.accept == 1);
    if (!folder && model_.page == Page::Settings) {   // a path setting that names a folder now is chosen as one
        std::error_code ec;
        folder = !f.text.empty() && stdfs::is_directory(fs::from_text(f.text), ec);
    }
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put())))) return;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    dialog->SetTitle(widen(folder ? "Choose a folder" : "Choose a file").c_str());
    if (FAILED(dialog->Show(hwnd_))) return;
    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(item.put()))) return;
    PWSTR path = nullptr;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path != nullptr) {
        const std::string chosen = narrow(path);
        CoTaskMemFree(path);
        if (f.kind == 5) {
            set_tool_input(index, chosen);
            return;
        }
        std::string& text = f.text;
        text = chosen;
        model_.focus = Control::Field;
        model_.focus_index = index;
        model_.caret = static_cast<int>(text.size());
        edited();
        if (model_.page == Page::Settings) commit_setting(index);
    }
}

// A file or folder for a drop box of the selected tool (browsed or dropped): it is shown, and Run follows.
void WwApp::set_tool_input(int field, const std::string& path) {
    if (model_.page != Page::Tools || field < 0 || static_cast<std::size_t>(field) >= model_.tool_fields.size()) return;
    FieldItem& f = model_.tool_fields[static_cast<std::size_t>(field)];
    f.text = path;
    std::error_code ec;
    f.note = stdfs::is_directory(fs::from_text(path), ec) ? "folder" : "";
    const Control keep = model_.focus;
    const int keep_index = model_.focus_index;
    model_.focus = Control::FieldBrowse;
    model_.focus_index = field;
    edited();
    if (keep == Control::FieldBrowseFolder) model_.focus = keep, model_.focus_index = keep_index;
    invalidate();
}

// Open folder: the folder a finished run left its result in, in Explorer.
void WwApp::open_result() {
    if (model_.tool_result.empty()) return;
    ShellExecuteW(hwnd_, L"open", widen(model_.tool_result).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// The work folder's modules, for a module field: the program files of the selected corpus (none when there is no work folder).
const std::vector<std::string>& WwApp::work_modules() {
    if (!modules_) {
        try {
            base::Corpus corpus(config::current().products());
            modules_ = tools::modules_in(corpus.root());
        } catch (const std::exception&) {
            modules_ = std::vector<std::string>{};
        }
    }
    return *modules_;
}

std::vector<LanguageItem> WwApp::field_popup_items() const {
    std::vector<LanguageItem> items;
    const std::vector<FieldItem>& fields = model_.page == Page::Settings ? model_.setting_fields : model_.tool_fields;
    if (model_.field_popup >= 0 && static_cast<std::size_t>(model_.field_popup) < fields.size())
        for (const std::string& c : fields[static_cast<std::size_t>(model_.field_popup)].choices) items.push_back({c, c, true, {}});
    return items;
}

LanguageList WwApp::field_popup_list() const {
    const std::vector<LanguageItem> items = field_popup_items();
    const FormLayout form = model_.page == Page::Settings ? compute_settings_layout(layout_, model_).form : compute_tools_layout(layout_, model_).form;
    if (model_.field_popup < 0 || static_cast<std::size_t>(model_.field_popup) >= form.fields.size()) return {};
    return popup_list_layout(form.fields[static_cast<std::size_t>(model_.field_popup)].input, layout_.status_bar.y - 8, kTitleBarHeight + 8, items);
}

void WwApp::open_field_popup(int index) {
    std::vector<FieldItem>& fields = model_.page == Page::Settings ? model_.setting_fields : model_.tool_fields;
    if (index < 0 || static_cast<std::size_t>(index) >= fields.size()) return;
    model_.field_popup = index;
    model_.focus = Control::Field;
    model_.focus_index = index;
    const FieldItem& f = fields[static_cast<std::size_t>(index)];
    model_.language_hot = 0;
    for (std::size_t i = 0; i < f.choices.size(); ++i)
        if (f.choices[i] == f.text) model_.language_hot = static_cast<int>(i);
    invalidate();
}

void WwApp::choose_in_popup(int item) {
    const std::vector<LanguageItem> items = field_popup_items();
    const int field = model_.field_popup;
    model_.field_popup = -1;
    if (item >= 0 && static_cast<std::size_t>(item) < items.size()) {
        std::vector<FieldItem>& fields = model_.page == Page::Settings ? model_.setting_fields : model_.tool_fields;
        fields[static_cast<std::size_t>(field)].text = items[static_cast<std::size_t>(item)].id;
        edited();
        if (model_.page == Page::Settings) commit_setting(field);
    }
    invalidate();
}

// Keys while a form's drop-down is open.
void WwApp::popup_key(WPARAM key) {
    const std::vector<LanguageItem> items = field_popup_items();
    switch (key) {
        case VK_DOWN: model_.language_hot = language_next_enabled(items, model_.language_hot, 1); break;
        case VK_UP: model_.language_hot = language_next_enabled(items, model_.language_hot, -1); break;
        case VK_HOME: model_.language_hot = language_next_enabled(items, -1, 1); break;
        case VK_END: model_.language_hot = language_next_enabled(items, static_cast<int>(items.size()), -1); break;
        case VK_RETURN:
        case VK_SPACE: choose_in_popup(model_.language_hot); break;
        case VK_ESCAPE:
        case VK_F4: model_.field_popup = -1; break;
        default: break;
    }
    invalidate();
}


}  // namespace cb::app::window::native
#endif  // _WIN32
