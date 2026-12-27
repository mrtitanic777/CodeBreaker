// app/window/keys.cpp -- the keyboard: the characters typed and the keys pressed on each page (the command palette, the lists, the text boxes).
// cb-unity: alone
#include "app/window/app.hpp"

namespace cb::app::window::ui {

// A key pressed; `repeated`: held down. False: nothing here uses it.
bool WwApp::key_down(Key key, bool ctrl, bool alt, bool repeated) {
    if (alt) return key_with_alt(key);
    if (model_.welcome) {   // any key during the welcome: on to the page
        skip_welcome();
        return true;
    }
    if (key_global(key, ctrl)) return true;
    return model_.page != Page::Convert ? key_on_page(key, repeated, ctrl) : key_on_convert(key, repeated, ctrl);
}

bool WwApp::key_with_alt(Key key) {
    if (key == kKeyLeft) return step_back();
    if (key == kKeySpace) {
        host_->show_system_menu(8, kTitleBarHeight);
        return true;
    }
    if ((key == kKeyDown || key == kKeyUp) && model_.focus == Control::Language) {   // Alt+Down: drop the Language list down
        language_key(key, true);
        return true;
    }
    return false;
}

// Characters typed (never control characters).
void WwApp::typed(const std::string& utf8) {
    if (model_.update.open || utf8.empty()) return;
    if (model_.palette_open) {   // typing in the palette
        model_.palette_query += utf8;
        model_.palette_selected = 0;
        palette_refresh();
        return;
    }
    if ((model_.field_popup < 0 || popup_is_search()) && edit_target() != nullptr) insert_text(utf8);
}

bool WwApp::key_global(Key key, bool ctrl) {
    if (model_.update.open) {
        update_key(key);
        return true;
    }
    if (ctrl && key == 'K') {   // Ctrl+K: the command palette, anywhere
        if (model_.palette_open) close_palette();
        else open_palette();
        return true;
    }
    if (model_.palette_open) {
        palette_key(key);
        return true;
    }
    if (ctrl && key == kKeyComma) {   // Ctrl+,: Settings, Advanced
        set_page(Page::Settings);
        open_advanced(true);
        return true;
    }
    if (ctrl && key == '4') {   // Ctrl+4: the Board
        set_page(Page::Board);
        return true;
    }
    if (ctrl && key >= '1' && key <= '3') {   // Ctrl+1, 2, 3: Convert, Tools, Settings
        set_page(key == '1' ? Page::Convert : key == '2' ? Page::Tools : Page::Settings);
        return true;
    }
    if (key == kKeyEscape && model_.page == Page::Board && model_.board_compare) {   // back to where it was opened from
        board_close_compare(model_);
        invalidate();
        return true;
    }
    if ((key == kKeyLeft || key == kKeyRight) && model_.page == Page::Board && model_.board_compare) {
        board_compare_step(model_, key == kKeyLeft ? -1 : 1);
        invalidate();
        return true;
    }
    if (key == kKeyEscape && model_.page == Page::Board && model_.board_history_open) {
        board_close_history(model_);
        invalidate();
        return true;
    }
    if (key == kKeyEscape && model_.page == Page::Board && model_.board_leaders_open) {
        board_close_leaders(model_);
        invalidate();
        return true;
    }
    if (model_.field_popup >= 0 && !(popup_is_search() && key != kKeyUp && key != kKeyDown && key != kKeyEnter && key != kKeyEscape)) {   // a form's open list takes the keys
        popup_key(key);
        return true;
    }
    return false;
}

bool WwApp::key_on_page(Key key, bool repeated, bool ctrl) {
    if (key == kKeyTab) {
        move_focus(host_->shift_down());
        return true;
    }
    if (edit_key(key, ctrl)) return true;
    if (key_tool_row(key)) return true;
    if (key == kKeyEscape && run_ != nullptr) {
        stop_tool();
        return true;
    }
    if ((key == kKeyEnter || key == kKeySpace) && !repeated && model_.focus != Control::None && model_.focus != Control::ToolSearch &&
        model_.focus != Control::SettingsSearch &&
        !(model_.focus == Control::Field && edit_target() != nullptr)) {
        activate_page(model_.focus, model_.focus_index);
        return true;
    }
    if (key == kKeyF4 && model_.focus == Control::Field) {
        activate_page(Control::Field, model_.focus_index);
        return true;
    }
    return false;
}

bool WwApp::key_tool_row(Key key) {
    if (model_.focus != Control::ToolRow || (key != kKeyUp && key != kKeyDown)) return false;
    int at = -1;
    for (std::size_t i = 0; i < model_.tool_rows.size(); ++i)
        if (!model_.tool_rows[i].heading && model_.tool_rows[i].tool == model_.tool_selected) at = static_cast<int>(i);
    const int step = key == kKeyDown ? 1 : -1;
    for (int i = at + step; i >= 0 && i < static_cast<int>(model_.tool_rows.size()); i += step) {
        if (model_.tool_rows[static_cast<std::size_t>(i)].heading) continue;
        select_tool(model_.tool_rows[static_cast<std::size_t>(i)].tool);
        const ToolsLayout t = compute_tools_layout(layout_, model_);   // keep the chosen row in view
        const Rect& r = t.rows[static_cast<std::size_t>(i)];
        if (r.y < t.list_area.y) model_.tool_scroll = std::max(0.0f, model_.tool_scroll - (t.list_area.y - r.y));
        else if (r.bottom() > t.list_area.bottom()) model_.tool_scroll += r.bottom() - t.list_area.bottom();
        break;
    }
    return true;
}

bool WwApp::key_on_convert(Key key, bool repeated, bool ctrl) {
    if (model_.language_open && key != kKeyTab) {   // the open list takes the keys
        language_key(key, false);
        return true;
    }
    if (model_.language_open) open_language_list(false);
    if (model_.focus == Control::Language && key != kKeyTab && key != kKeyEnter && key != kKeySpace && key != kKeyEscape && !ctrl) {
        language_key(key, false);
        if (key == kKeyUp || key == kKeyDown || key == kKeyF4) return true;
    }
    if (key != kKeyTab && convert_key(key, ctrl)) return true;
    if (key == kKeyTab) {
        move_focus(host_->shift_down());
        return true;
    }
    if (key == kKeyEscape && running_) {
        cancel_conversion();
        return true;
    }
    if (ctrl && key == 'O') {
        browse();
        return true;
    }
    if ((key == kKeyEnter || key == kKeySpace) && !repeated) {
        if (model_.focus >= Control::NavConvert) activate_page(model_.focus, model_.focus_index);
        else if (model_.focus != Control::None) activate(model_.focus);
        else if (model_.view == View::Idle && key == kKeyEnter) browse();
        return true;
    }
    return false;
}


}  // namespace cb::app::window::ui
