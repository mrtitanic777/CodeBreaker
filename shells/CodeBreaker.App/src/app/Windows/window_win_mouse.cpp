// app/Windows/window_win_mouse.cpp -- the mouse: its moves (what is hot, what is dragged), its buttons (what a press and a release do) and the wheel.
// cb-unity: alone
#include "app/Windows/window_win_app.hpp"

namespace cb::app::window::native {

LRESULT WwApp::on_mouse_move(WPARAM wp, LPARAM lp) {
    const float mx = ww_dip(GET_X_LPARAM(lp), dpi_), my = ww_dip(GET_Y_LPARAM(lp), dpi_);
    if (const std::optional<LRESULT> dragged = mouse_move_drags(wp, lp, mx, my)) return *dragged;
    if (model_.update.open) {
        update_mouse(mx, my, false);
        return 0;
    }
    if (model_.palette_open) {   // the row under the pointer is the chosen one
        mouse_move_palette(mx, my);
        return 0;
    }
    mouse_move_lists(mx, my);
    const PageHit h = hit_at(lp);
    set_hot(h.control, h.index);
    mouse_move_board(h, mx, my);
    if (!tracking_) {
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, hwnd_, 0};
        tracking_ = TrackMouseEvent(&t) != FALSE;
    }
    return 0;
}

std::optional<LRESULT> WwApp::mouse_move_drags(WPARAM wp, LPARAM lp, float mx, float my) {
    if (board_press_card_ >= 0 && (wp & MK_LBUTTON) != 0) {   // a card pressed: moving it a little picks it up
        if (model_.board_drag < 0 && (std::abs(GET_X_LPARAM(lp) - board_press_at_.x) >= system_metric(SM_CXDRAG, dpi_) ||
                                      std::abs(GET_Y_LPARAM(lp) - board_press_at_.y) >= system_metric(SM_CYDRAG, dpi_)))
        {
            model_.board_drag = board_press_card_;
            board_hover_card(model_, -1);
        }
        if (model_.board_drag >= 0) {
            model_.board_drag_x = mx;
            model_.board_drag_y = my;
            model_.board_drop_pile = board_foundation_at(compute_board_layout(layout_, model_), model_, mx, my);
            invalidate();
            return 0;
        }
    }
    if (drag_pending_) {   // the output box was pressed: moving a little with the button down drags the folder out
        if ((wp & MK_LBUTTON) == 0) {
            drag_pending_ = false;
        } else if (std::abs(GET_X_LPARAM(lp) - drag_origin_.x) >= system_metric(SM_CXDRAG, dpi_) ||
                   std::abs(GET_Y_LPARAM(lp) - drag_origin_.y) >= system_metric(SM_CYDRAG, dpi_)) {
            begin_drag_out();
            return 0;
        }
    }
    return std::nullopt;
}

void WwApp::mouse_move_palette(float mx, float my) {
    const int pick = palette_pick_at(compute_palette_layout(layout_, model_), model_, mx, my);
    if (pick >= 0 && pick != model_.palette_selected) {
        model_.palette_selected = pick;
        invalidate();
    }
}

void WwApp::mouse_move_lists(float mx, float my) {
    if (model_.cmp_picker_open && model_.page == Page::Convert) {
        const int item = picker_item_at(compute_picker_layout(layout_, model_), mx, my);
        if (item >= 0 && item != model_.cmp_picker_hot) {
            model_.cmp_picker_hot = item;
            invalidate();
        }
    }
    if (model_.language_open && model_.page == Page::Convert) {   // over the open list: the item under the pointer is the one a click chooses
        const int item = language_item_at(language_list(), mx, my);
        const int hot = item >= 0 && model_.languages[static_cast<std::size_t>(item)].supported ? item : -1;
        if (hot != model_.language_hot) {
            model_.language_hot = hot;
            invalidate();
        }
    }
    if (model_.field_popup >= 0) {
        const int item = language_item_at(field_popup_list(), mx, my);
        if (item != model_.language_hot) {
            model_.language_hot = item;
            invalidate();
        }
    }
}

void WwApp::mouse_move_board(const PageHit& h, float mx, float my) {
    if (model_.page == Page::Board && model_.board_view == 0) {   // the card under the pointer lights what it is linked to
        const int card = h.control == Control::BoardCard ? h.index : -1;
        if (card != (model_.board_hover ? static_cast<int>(model_.board_hover->card) : -1)) {
            board_hover_card(model_, card);
            sync_board_title();
            invalidate();
        }
    }
    if (model_.page == Page::Board && model_.board_view == 3 && model_.board_library) {   // an export's lines stay while the pointer travels along them to its files
        int hover = model_.board_hover_export;
        if (h.control == Control::BoardRight && model_.board_library->function_is_empty()) hover = h.index;
        else if (h.control != Control::BoardUser) {
            const LibraryLayout library = layout_library(compute_board_layout(layout_, model_).canvas, *model_.board_library, model_.board_left_scroll, model_.board_right_scroll, hover);
            if (mx < library.right_area.x || !library.right_area.contains(library.right_area.x, my)) hover = -1;
        }
        if (hover != model_.board_hover_export) {
            model_.board_hover_export = hover;
            sync_board_title();
            invalidate();
        }
    }
}

LRESULT WwApp::on_mouse_leave() {
    tracking_ = false;
    if (model_.board_hover) {
        board_hover_card(model_, -1);
        sync_board_title();
        invalidate();
    }
    if (model_.pressed == Control::None) set_hot(Control::None);
    return 0;
}

LRESULT WwApp::on_mouse_wheel(WPARAM wp, LPARAM lp) {
    POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    ScreenToClient(hwnd_, &p);
    const float wx = ww_dip(p.x, dpi_), wy = ww_dip(p.y, dpi_);
    const int notches = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
    if (!scroll_convert(wx, wy, notches, (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) != 0)) scroll_page(wx, wy, notches);
    return 0;
}

LRESULT WwApp::on_left_down(LPARAM lp) {
    const float mx = ww_dip(GET_X_LPARAM(lp), dpi_), my = ww_dip(GET_Y_LPARAM(lp), dpi_);
    if (left_down_overlay(mx, my)) return 0;
    const PageHit h = hit_at(lp);
    if (left_down_board_panels(h, mx, my)) return 0;
    left_down_focus(h);
    left_down_press(h, lp);
    set_hot(h.control, h.index);
    invalidate();
    return 0;
}

bool WwApp::left_down_overlay(float mx, float my) {
    if (model_.welcome && my >= kTitleBarHeight) {   // a click below the title bar during the welcome: on to the page (the caption buttons still work)
        skip_welcome();
        return true;
    }
    if (model_.update.open) {   // (only its buttons do anything)
        update_mouse(mx, my, true);
        return true;
    }
    if (model_.palette_open) {   // a click on a row runs it; a click outside the box closes the palette
        const PaletteLayout pl = compute_palette_layout(layout_, model_);
        const int pick = palette_pick_at(pl, model_, mx, my);
        if (pick >= 0) palette_run(pick);
        else if (!pl.box.contains(mx, my)) close_palette();
        return true;
    }
    if (model_.cmp_picker_open && model_.page == Page::Convert) {   // the function drop-down: a click chooses a function or closes it
        const int item = picker_item_at(compute_picker_layout(layout_, model_), mx, my);
        open_picker(false);
        if (item >= 0) open_compare(item);
        return true;
    }
    if (model_.field_popup >= 0) {   // a click while a form's list is open chooses an item or closes it, and does nothing else
        const int item = language_item_at(field_popup_list(), mx, my);
        choose_in_popup(item);
        return true;
    }
    if (model_.language_open && model_.page == Page::Convert) {   // a click while the list is open chooses an item or closes the list, and does nothing else
        const int item = language_item_at(language_list(), mx, my);
        open_language_list(false);
        if (item >= 0) choose_language(item);
        return true;
    }
    return false;
}

bool WwApp::left_down_board_panels(const PageHit& h, float mx, float my) {
    if (model_.board_batch_armed > 0 && h.control != Control::BoardBatch) {   // a click anywhere else, on a control or not, takes the question back
        model_.board_batch_armed = 0;
        sync_board_title();
        invalidate();
    }
    if (model_.page == Page::Board && model_.board_decks_open && h.control != Control::BoardDeckRow && h.control != Control::BoardDeckRemove && h.control != Control::BoardDecks &&
        !layout_deck_panel(compute_board_layout(layout_, model_), model_).outline.contains(mx, my)) {   // a click outside the open list closes it
        model_.board_decks_open = false;
        invalidate();
        return true;
    }
    if (model_.page == Page::Board && model_.board_signal_type >= 0 && h.control != Control::BoardSignalRow && h.control != Control::BoardSignalType &&
        !layout_signal_panel(compute_board_layout(layout_, model_), model_).outline.contains(mx, my)) {   // a click outside the open list closes it
        board_open_signals(model_, -1);
        invalidate();
        return true;
    }
    return false;
}

void WwApp::left_down_focus(const PageHit& h) {
    if (model_.page == Page::Convert) {
        model_.focus = Control::None;
    } else {
        // a text box takes the keyboard at once (a switch or a drop-down acts when the click is released)
        const std::vector<FieldItem>& fields = model_.page == Page::Settings ? model_.setting_fields : model_.tool_fields;
        const bool text_field = h.control == Control::ToolSearch || h.control == Control::BoardSearch || h.control == Control::BoardLeadersSearch ||
                                h.control == Control::SettingsSearch ||
                                (h.control == Control::Field && h.index >= 0 && static_cast<std::size_t>(h.index) < fields.size() && fields[static_cast<std::size_t>(h.index)].kind <= 2);
        if (text_field) set_focus(h.control, h.index);
        else set_focus(Control::None, -1);
    }
}

void WwApp::left_down_press(const PageHit& h, LPARAM lp) {
    if (h.control != Control::None) {
        model_.pressed = h.control;
        model_.pressed_index = h.index;
        SetCapture(hwnd_);
        if (h.control == Control::BoardCard) {
            board_press_card_ = h.index;
            board_press_at_ = POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        }
        if (h.control == Control::OutputBox && model_.view == View::Done) {
            drag_pending_ = true;
            drag_origin_ = POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        }
    }
}

LRESULT WwApp::on_left_up(LPARAM lp) {
    drag_pending_ = false;
    if (model_.board_drag >= 0) {
        model_.pressed = Control::None;
        model_.pressed_index = -1;
        board_release(ww_dip(GET_X_LPARAM(lp), dpi_), ww_dip(GET_Y_LPARAM(lp), dpi_));   // (before the capture goes: losing it ends a drag with no drop)
        if (GetCapture() == hwnd_) ReleaseCapture();
        return 0;
    }
    board_press_card_ = -1;
    const Control pressed = model_.pressed;
    const int pressed_index = model_.pressed_index;
    model_.pressed = Control::None;
    model_.pressed_index = -1;
    if (GetCapture() == hwnd_) ReleaseCapture();
    const PageHit h = hit_at(lp);
    set_hot(h.control, h.index);
    invalidate();
    if (pressed != Control::None && pressed == h.control && pressed_index == h.index) {
        if (pressed >= Control::NavConvert) {
            if (pressed != Control::ToolSearch && pressed != Control::BoardSearch && pressed != Control::BoardLeadersSearch && pressed != Control::SettingsSearch)
                activate_page(pressed, pressed_index);
            sync_board_title();
        } else {
            activate(pressed);
        }
    }
    return 0;
}

LRESULT WwApp::on_capture_changed() {
    if (model_.board_drag >= 0 || board_press_card_ >= 0) {   // (the drag is over without a drop)
        model_.board_drag = -1;
        model_.board_drop_pile = -1;
        board_press_card_ = -1;
        invalidate();
    }
    if (model_.pressed != Control::None) {
        model_.pressed = Control::None;
        invalidate();
    }
    return 0;
}

std::optional<LRESULT> WwApp::on_x_button_up(WPARAM wp) {
    if (model_.page == Page::Board && model_.board_view != 0 && GET_XBUTTON_WPARAM(wp) == XBUTTON1) {
        board_step_back(model_);
        sync_board_title();
        relayout();
        invalidate();
        return TRUE;
    }
    return std::nullopt;
}


}  // namespace cb::app::window::native
