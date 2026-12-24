// app/Windows/window_win_input.cpp -- the command palette (Ctrl+K), and the wheel, the keys and the drag out of the Convert page.
// cb-unity: alone
#include "app/Windows/window_win_app.hpp"

namespace cb::app::window::native {

void WwApp::palette_refresh() {
    model_.palette_result = palette::search(model_.palette_items, model_.palette_query);
    model_.palette_selected = palette::move(model_.palette_result, model_.palette_selected, 0);
    invalidate();
}

void WwApp::open_palette() {
    const std::int64_t now = recent::now_seconds();
    const int offset = recent::utc_offset_seconds(now);
    std::vector<palette::RecentEntry> recents;
    for (const recent::Entry& e : recent_) {
        std::error_code ec;
        recents.push_back({e.name, "converted " + recent::when_words(now, e.when, offset), !stdfs::is_directory(fs::from_text(e.folder), ec)});
    }
    model_.palette_items = palette::make_items(tools::all(), recents, model_.developer_tools);
    model_.palette_query.clear();
    model_.palette_selected = 0;
    model_.palette_open = true;
    model_.language_open = false;
    model_.field_popup = -1;
    model_.cmp_picker_open = false;
    palette_refresh();
}

void WwApp::close_palette() {
    model_.palette_open = false;
    invalidate();
}

// Enter (or a click) on the choosable row `pick`.
void WwApp::palette_run(int pick) {
    if (pick < 0 || static_cast<std::size_t>(pick) >= model_.palette_result.picks.size()) return;
    const palette::Item item = model_.palette_items[static_cast<std::size_t>(model_.palette_result.picks[static_cast<std::size_t>(pick)])];
    close_palette();
    switch (item.kind) {
        case palette::Kind::Tool:
            set_page(Page::Tools);
            if (!model_.tool_query.empty()) {   // (the tool must be in the list shown)
                model_.tool_query.clear();
                ww_fill_tool_rows(model_);
            }
            select_tool(item.index);
            break;
        case palette::Kind::Recent:
            set_page(Page::Convert);
            open_recent(item.index);
            break;
        case palette::Kind::GoTo:
            switch (static_cast<palette::Place>(item.index)) {
                case palette::Place::Convert: set_page(Page::Convert); break;
                case palette::Place::Tools: set_page(Page::Tools); break;
                case palette::Place::Settings: set_page(Page::Settings); break;
                case palette::Place::SettingsAdvanced:
                    set_page(Page::Settings);
                    open_advanced(true);
                    break;
                case palette::Place::Update: update_look(true); break;
            }
            break;
    }
}

void WwApp::palette_key(WPARAM key) {
    switch (key) {
        case VK_ESCAPE: close_palette(); return;
        case VK_RETURN: palette_run(model_.palette_selected); return;
        case VK_DOWN: model_.palette_selected = palette::move(model_.palette_result, model_.palette_selected, 1); break;
        case VK_UP: model_.palette_selected = palette::move(model_.palette_result, model_.palette_selected, -1); break;
        case VK_HOME: model_.palette_selected = 0; break;
        case VK_END: model_.palette_selected = std::max(0, static_cast<int>(model_.palette_result.picks.size()) - 1); break;
        case VK_BACK:
            while (!model_.palette_query.empty() && (static_cast<unsigned char>(model_.palette_query.back()) & 0xC0) == 0x80) model_.palette_query.pop_back();
            if (!model_.palette_query.empty()) model_.palette_query.pop_back();
            model_.palette_selected = 0;
            palette_refresh();
            return;
        default: return;
    }
    invalidate();
}

// The wheel over a list of the Convert page: the queue, the preview's files or its code (Shift: sideways). False when the point is over neither.
bool WwApp::scroll_convert(float x, float y, int lines, bool horizontal) {
    if (model_.page != Page::Convert) return false;
    if (model_.view == View::Working && !model_.queue.empty()) {
        const QueueLayout q = compute_queue_layout(layout_, model_);
        if (!q.area.contains(x, y)) return false;
        model_.queue_scroll = std::clamp(model_.queue_scroll - 36.0f * static_cast<float>(lines), 0.0f, queue_max_scroll(q));
        invalidate();
        return true;
    }
    if (scroll_source(x, y, lines)) return true;
    if (model_.view == View::Done && !model_.preview_files.empty() && model_.source_tab == SourceTab::Files) {
        const PreviewLayout p = compute_preview_layout(layout_, model_);
        if (layout_.preview_list.contains(x, y)) {
            model_.preview_list_scroll = std::clamp(model_.preview_list_scroll - 36.0f * static_cast<float>(lines), 0.0f, preview_list_max_scroll(p));
            invalidate();
            return true;
        }
        if (layout_.preview_code.contains(x, y)) {
            if (horizontal) model_.preview_hscroll = std::clamp(model_.preview_hscroll - 4.0f * static_cast<float>(lines), 0.0f, static_cast<float>(preview_max_hscroll(model_, p)));
            else scroll_preview_to(model_.preview_scroll - 3.0f * static_cast<float>(lines));
            invalidate();
            return true;
        }
    }
    return false;
}

// Keys of the Convert page's lists: in the preview the arrows, Page Up / Down, Home and End move through the files (when the list has the keyboard) or the
// code; Left / Right scroll the code sideways; Ctrl+C copies the file shown. Delete removes the focused Recent row; Esc returns from the Source card.
bool WwApp::convert_key(WPARAM key, bool ctrl) {
    if (model_.page != Page::Convert) return false;
    if (model_.view == View::Idle) {
        if (key == VK_DELETE && (model_.focus == Control::RecentRow || model_.focus == Control::RecentRemove) && model_.focus_index >= 0) {
            remove_recent(model_.focus_index);
            return true;
        }
        return false;
    }
    if (model_.view != View::Done) return false;
    if (source_key(key)) return true;
    if (key == VK_ESCAPE) {
        back_to_program();
        return true;
    }
    if (model_.preview_files.empty() || model_.source_tab != SourceTab::Files) return false;
    const PreviewLayout p = compute_preview_layout(layout_, model_);
    const bool list = model_.focus == Control::PreviewFile;
    const int files = static_cast<int>(model_.preview_files.size());
    const float page = static_cast<float>(std::max(1, p.visible_lines - 1));
    switch (key) {
        case VK_UP:
            if (list) select_preview(std::max(0, model_.preview_selected - 1));
            else scroll_preview_to(model_.preview_scroll - 1);
            return true;
        case VK_DOWN:
            if (list) select_preview(std::min(files - 1, model_.preview_selected + 1));
            else scroll_preview_to(model_.preview_scroll + 1);
            return true;
        case VK_PRIOR: scroll_preview_to(model_.preview_scroll - page); return true;
        case VK_NEXT: scroll_preview_to(model_.preview_scroll + page); return true;
        case VK_HOME:
            if (list) select_preview(0);
            else scroll_preview_to(0);
            return true;
        case VK_END:
            if (list) select_preview(files - 1);
            else scroll_preview_to(static_cast<float>(preview_max_first_line(model_, p)));
            return true;
        case VK_LEFT:
            model_.preview_hscroll = std::max(0.0f, model_.preview_hscroll - 4.0f);
            invalidate();
            return true;
        case VK_RIGHT:
            model_.preview_hscroll = std::min(static_cast<float>(preview_max_hscroll(model_, p)), model_.preview_hscroll + 4.0f);
            invalidate();
            return true;
        default: break;
    }
    if (ctrl && key == 'C') {
        copy_preview_text();
        return true;
    }
    return false;
}

// The lines of the file shown, to the clipboard.
void WwApp::copy_preview_text() {
    if (model_.preview_lines.empty() || !OpenClipboard(hwnd_)) return;
    std::string text;
    for (const std::string& line : model_.preview_lines) text += line + "\r\n";
    const std::wstring wide = widen(text);
    EmptyClipboard();
    const HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (wide.size() + 1) * sizeof(wchar_t));
    if (mem != nullptr) {
        void* p = GlobalLock(mem);
        std::memcpy(p, wide.c_str(), (wide.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(mem);
        if (SetClipboardData(CF_UNICODETEXT, mem) == nullptr) GlobalFree(mem);
    }
    CloseClipboard();
}

// The output box was pressed and the pointer has moved: the folder is dragged out (OLE; copy or link) until it is dropped or Esc is pressed.
void WwApp::begin_drag_out() {
    drag_pending_ = false;
    if (model_.output_path.empty()) return;
    if (GetCapture() == hwnd_) ReleaseCapture();
    model_.pressed = Control::None;
    model_.pressed_index = -1;
    model_.drag_out = true;
    drag_out_active_ = true;
    invalidate();
    UpdateWindow(hwnd_);
    drag_folder(fs::from_text(model_.output_path));
    drag_out_active_ = false;
    model_.drag_out = false;
    model_.hot = Control::None;
    invalidate();
}


}  // namespace cb::app::window::native
