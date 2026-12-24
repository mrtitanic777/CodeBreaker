// app/Windows/window_win_keys.cpp -- the keyboard: the characters typed and the keys pressed on each page (the command palette, the lists, the text boxes).
// cb-unity: alone
#include "app/Windows/window_win_app.hpp"

namespace cb::app::window::native {

std::optional<LRESULT> WwApp::on_sys_key_down(WPARAM wp) {
    if (wp == VK_LEFT && model_.page == Page::Board && model_.board_view != 0) {   // Alt+Left: one breadcrumb back
        board_step_back(model_);
        sync_board_title();
        relayout();
        invalidate();
        return 0;
    }
    if (wp == VK_SPACE) {   // Alt+Space
        RECT rc{};
        GetWindowRect(hwnd_, &rc);
        show_system_menu(POINT{rc.left + 8, rc.top + static_cast<LONG>(kTitleBarHeight * static_cast<float>(dpi_) / 96.0f)});
        return 0;
    }
    if ((wp == VK_DOWN || wp == VK_UP) && model_.focus == Control::Language) {   // Alt+Down: drop the Language list down
        language_key(wp, true);
        return 0;
    }
    return std::nullopt;
}

std::optional<LRESULT> WwApp::on_char(WPARAM wp) {
    if (model_.update.open) return 0;
    if (model_.palette_open) {   // typing in the palette
        if (wp >= 32 && wp != 127) {
            const wchar_t unit = static_cast<wchar_t>(wp);
            if (unit >= 0xD800 && unit <= 0xDBFF) {
                pending_high_ = unit;
                return 0;
            }
            std::wstring text(1, unit);
            if (pending_high_ != 0 && unit >= 0xDC00 && unit <= 0xDFFF) text = std::wstring{pending_high_, unit};
            pending_high_ = 0;
            model_.palette_query += narrow(text);
            model_.palette_selected = 0;
            palette_refresh();
        }
        return 0;
    }
    if (wp >= 32 && wp != 127 && (model_.field_popup < 0 || popup_is_search()) && edit_target() != nullptr) {
        const wchar_t unit = static_cast<wchar_t>(wp);
        if (unit >= 0xD800 && unit <= 0xDBFF) {   // the first half of a surrogate pair waits for the second
            pending_high_ = unit;
            return 0;
        }
        std::wstring text(1, unit);
        if (pending_high_ != 0 && unit >= 0xDC00 && unit <= 0xDFFF) text = std::wstring{pending_high_, unit};
        pending_high_ = 0;
        insert_text(narrow(text));
        return 0;
    }
    return std::nullopt;
}

std::optional<LRESULT> WwApp::on_key_down(WPARAM wp, LPARAM lp) {
if (model_.welcome) {   // any key during the welcome: on to the page
    skip_welcome();
    return 0;
}
const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (key_global(wp, ctrl)) return 0;
    return model_.page != Page::Convert ? key_on_page(wp, lp, ctrl) : key_on_convert(wp, lp, ctrl);
}

bool WwApp::key_global(WPARAM wp, bool ctrl) {
if (model_.update.open) {
    update_key(wp);
    return true;
}
if (ctrl && wp == 'K') {   // Ctrl+K: the command palette, anywhere
    if (model_.palette_open) close_palette();
    else open_palette();
    return true;
}
if (model_.palette_open) {
    palette_key(wp);
    return true;
}
if (ctrl && wp == VK_OEM_COMMA) {   // Ctrl+,: Settings, Advanced
    set_page(Page::Settings);
    open_advanced(true);
    return true;
}
if (ctrl && wp == '4') {   // Ctrl+4: the Board
    set_page(Page::Board);
    return true;
}
if (ctrl && wp >= '1' && wp <= '3') {   // Ctrl+1, 2, 3: Convert, Tools, Settings
    set_page(wp == '1' ? Page::Convert : wp == '2' ? Page::Tools : Page::Settings);
    return true;
}
if (wp == VK_ESCAPE && model_.page == Page::Board && model_.board_compare) {   // back to where it was opened from
    board_close_compare(model_);
    invalidate();
    return true;
}
if ((wp == VK_LEFT || wp == VK_RIGHT) && model_.page == Page::Board && model_.board_compare) {
    board_compare_step(model_, wp == VK_LEFT ? -1 : 1);
    invalidate();
    return true;
}
if (wp == VK_ESCAPE && model_.page == Page::Board && model_.board_history_open) {
    board_close_history(model_);
    invalidate();
    return true;
}
if (wp == VK_ESCAPE && model_.page == Page::Board && model_.board_leaders_open) {
    board_close_leaders(model_);
    invalidate();
    return true;
}
if (model_.field_popup >= 0 && !(popup_is_search() && wp != VK_UP && wp != VK_DOWN && wp != VK_RETURN && wp != VK_ESCAPE)) {   // a form's open list takes the keys
    popup_key(wp);
    return true;
}
    return false;
}

std::optional<LRESULT> WwApp::key_on_page(WPARAM wp, LPARAM lp, bool ctrl) {
if (wp == VK_TAB) {
    move_focus((GetKeyState(VK_SHIFT) & 0x8000) != 0);
    return 0;
}
if (edit_key(wp, ctrl)) return 0;
    if (key_tool_row(wp)) return 0;
if (wp == VK_ESCAPE && run_ != nullptr) {
    stop_tool();
    return 0;
}
if ((wp == VK_RETURN || wp == VK_SPACE) && (lp & (1 << 30)) == 0 && model_.focus != Control::None && model_.focus != Control::ToolSearch &&
    model_.focus != Control::SettingsSearch &&
    !(model_.focus == Control::Field && edit_target() != nullptr)) {
    activate_page(model_.focus, model_.focus_index);
    return 0;
}
if (wp == VK_F4 && model_.focus == Control::Field) {
    activate_page(Control::Field, model_.focus_index);
    return 0;
}
    return std::nullopt;
}

bool WwApp::key_tool_row(WPARAM wp) {
    if (model_.focus != Control::ToolRow || (wp != VK_UP && wp != VK_DOWN)) return false;
    int at = -1;
    for (std::size_t i = 0; i < model_.tool_rows.size(); ++i)
        if (!model_.tool_rows[i].heading && model_.tool_rows[i].tool == model_.tool_selected) at = static_cast<int>(i);
    const int step = wp == VK_DOWN ? 1 : -1;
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

std::optional<LRESULT> WwApp::key_on_convert(WPARAM wp, LPARAM lp, bool ctrl) {
if (model_.language_open && wp != VK_TAB) {   // the open list takes the keys
    language_key(wp, false);
    return 0;
}
if (model_.language_open) open_language_list(false);
if (model_.focus == Control::Language && wp != VK_TAB && wp != VK_RETURN && wp != VK_SPACE && wp != VK_ESCAPE && !ctrl) {
    language_key(wp, false);
    if (wp == VK_UP || wp == VK_DOWN || wp == VK_F4) return 0;
}
if (wp != VK_TAB && convert_key(wp, ctrl)) return 0;
if (wp == VK_TAB) {
    move_focus((GetKeyState(VK_SHIFT) & 0x8000) != 0);
    return 0;
}
if (wp == VK_ESCAPE && running_) {
    cancel_conversion();
    return 0;
}
if (ctrl && wp == 'O') {
    browse();
    return 0;
}
if ((wp == VK_RETURN || wp == VK_SPACE) && (lp & (1 << 30)) == 0) {
    if (model_.focus >= Control::NavConvert) activate_page(model_.focus, model_.focus_index);
    else if (model_.focus != Control::None) activate(model_.focus);
    else if (model_.view == View::Idle && wp == VK_RETURN) browse();
    return 0;
}
    return std::nullopt;
}


}  // namespace cb::app::window::native
