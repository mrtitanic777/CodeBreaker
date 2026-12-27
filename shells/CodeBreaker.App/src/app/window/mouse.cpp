// app/window/mouse.cpp -- the mouse: its moves (what is hot, what is dragged), its buttons (what a press and a release do) and the wheel.
// cb-unity: alone
#include "app/window/app.hpp"

namespace cb::app::window::ui {

void WwApp::mouse_moved(float mx, float my, bool button_down) {
    if (mouse_move_drags(mx, my, button_down)) return;
    if (model_.update.open) {
        update_mouse(mx, my, false);
        return;
    }
    if (model_.palette_open) {   // the row under the pointer is the chosen one
        mouse_move_palette(mx, my);
        return;
    }
    mouse_move_lists(mx, my);
    const PageHit h = hit_at(mx, my);
    set_hot(h.control, h.index);
    mouse_move_board(h, mx, my);
}

// Whether the mouse has moved far enough from where it was pressed to drag what is there.
bool WwApp::dragged_from(PointF start, float mx, float my) const {
    return std::abs(mx - start.x) >= host_->drag_distance() || std::abs(my - start.y) >= host_->drag_distance();
}

bool WwApp::mouse_move_drags(float mx, float my, bool button_down) {
    if (board_press_card_ >= 0 && button_down) {   // a card pressed: moving it a little picks it up
        if (model_.board_drag < 0 && dragged_from(board_press_at_, mx, my)) {
            model_.board_drag = board_press_card_;
            board_hover_card(model_, -1);
        }
        if (model_.board_drag >= 0) {
            model_.board_drag_x = mx;
            model_.board_drag_y = my;
            model_.board_drop_pile = board_foundation_at(compute_board_layout(layout_, model_), model_, mx, my);
            invalidate();
            return true;
        }
    }
    if (drag_pending_) {   // the output box was pressed: moving a little with the button down drags the folder out
        if (!button_down) {
            drag_pending_ = false;
        } else if (dragged_from(drag_origin_, mx, my)) {
            begin_drag_out();
            return true;
        }
    }
    return false;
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

void WwApp::mouse_left() {
    if (model_.board_hover) {
        board_hover_card(model_, -1);
        sync_board_title();
        invalidate();
    }
    if (model_.pressed == Control::None) set_hot(Control::None);
}

void WwApp::wheel(float x, float y, int notches) {
    if (!scroll_convert(x, y, notches, host_->shift_down())) scroll_page(x, y, notches);
}

void WwApp::left_down(float mx, float my) {
    if (left_down_overlay(mx, my)) return;
    const PageHit h = hit_at(mx, my);
    if (left_down_board_panels(h, mx, my)) return;
    left_down_focus(h);
    left_down_press(h, mx, my);
    set_hot(h.control, h.index);
    invalidate();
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

void WwApp::left_down_press(const PageHit& h, float mx, float my) {
    if (h.control != Control::None) {
        model_.pressed = h.control;
        model_.pressed_index = h.index;
        host_->capture(true);
        if (h.control == Control::BoardCard) {
            board_press_card_ = h.index;
            board_press_at_ = PointF(mx, my);
        }
        if (h.control == Control::OutputBox && model_.view == View::Done) {
            drag_pending_ = true;
            drag_origin_ = PointF(mx, my);
        }
    }
}

void WwApp::left_up(float mx, float my) {
    drag_pending_ = false;
    if (model_.board_drag >= 0) {
        model_.pressed = Control::None;
        model_.pressed_index = -1;
        board_release(mx, my);   // (before the capture goes: losing it ends a drag with no drop)
        host_->capture(false);
        return;
    }
    board_press_card_ = -1;
    const Control pressed = model_.pressed;
    const int pressed_index = model_.pressed_index;
    model_.pressed = Control::None;
    model_.pressed_index = -1;
    host_->capture(false);
    const PageHit h = hit_at(mx, my);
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
}

void WwApp::capture_lost() {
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
}

// The mouse's Back button, and Alt+Left: one breadcrumb back.
bool WwApp::step_back() {
    if (model_.page != Page::Board || model_.board_view == 0) return false;
    board_step_back(model_);
    sync_board_title();
    relayout();
    invalidate();
    return true;
}

// The title bar's own buttons: they are acted on when they are released.
void WwApp::caption_down(Control button) {
    model_.pressed = button;
    host_->capture(true);
    invalidate();
}


}  // namespace cb::app::window::ui
