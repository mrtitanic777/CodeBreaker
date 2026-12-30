// app/window/preview.cpp -- Recent, the preview of the converted files, and the Source card's tabs (Functions, Check, Compare).
// cb-unity: alone
#include "app/window/app.hpp"

namespace cb::app::window::ui {

namespace {

// ---- Recent, the preview, the drag out and the notification -----------------------------------------------------------------------------------

// A game-console image or cartridge (the Recent row shows a game controller for it rather than a document).
bool ww_is_console_file(const std::string& name) {
    static const char* const kExtensions[] = {".sfc", ".smc", ".nes", ".gb", ".gbc", ".gba", ".nds", ".n64", ".z64", ".v64", ".md", ".gen", ".smd", ".sms", ".gg",
                                              ".pce", ".a26", ".a78", ".vec", ".ngp", ".ngc", ".32x", ".xex", ".xbe", ".iso", ".cue"};
    const std::size_t dot = name.find_last_of('.');
    if (dot == std::string::npos) return false;
    const std::string ext = text::lower(name.substr(dot));
    for (const char* e : kExtensions)
        if (ext == e) return true;
    return false;
}

}  // namespace

// The Program card's Recent rows from the list kept: what each became, files and when, and whether its folder is still there.
void WwApp::refresh_recent() {
    const std::int64_t now = recent::now_seconds();
    const int offset = recent::utc_offset_seconds(now);
    model_.recent.clear();
    for (const recent::Entry& e : recent_) {
        RecentItem row;
        row.name = e.name;
        row.chip = e.chip;
        std::error_code ec;
        row.missing = !stdfs::is_directory(fs::from_text(e.folder), ec);
        row.meta = row.missing ? std::string("folder moved or deleted")
                               : std::to_string(e.files) + (e.files == 1 ? " file" : " files") + " \xC2\xB7 " + recent::when_words(now, e.when, offset);
        row.glyph_console = ww_is_console_file(e.name);
        model_.recent.push_back(std::move(row));
    }
    if (created_) {
        relayout();
        invalidate();
    }
}

// A conversion that ended Done joins Recent (newest first, five at most), kept for the next time the window starts.
void WwApp::remember_item(const batch::Item& item) {
    std::string chip = run_language_name_;   // (the language it was translated to; Original: what the main source is)
    if (chip.empty()) chip = preview::chip_for_files(preview::list_files(item.output, fs::to_text(item.file.stem())));
    recent::Entry entry;
    entry.name = item.name;
    entry.chip = chip;
    entry.folder = fs::to_text(item.output);
    entry.files = item.files;
    entry.when = recent::now_seconds();
    recent::add(recent_, std::move(entry));
    recent::save(recent::store_file(convert::settings_file()), recent_);
    refresh_recent();
}

void WwApp::remove_recent(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= recent_.size()) return;
    recent::remove_at(recent_, static_cast<std::size_t>(index));
    recent::save(recent::store_file(convert::settings_file()), recent_);
    model_.focus = Control::None;
    model_.focus_index = -1;
    refresh_recent();
}

// A click on a Recent row: the Source card of that conversion (when its folder is still there; else the row says so and offers Remove).
void WwApp::open_recent(int index) {
    if (running_ || queue_.active() || index < 0 || static_cast<std::size_t>(index) >= recent_.size()) return;
    const recent::Entry entry = recent_[static_cast<std::size_t>(index)];
    std::error_code ec;
    if (!stdfs::is_directory(fs::from_text(entry.folder), ec)) {
        refresh_recent();
        return;
    }
    const View before = model_.view;
    skip_welcome();
    model_.view = View::Done;
    model_.focus = Control::None;
    model_.file_name = entry.name;
    model_.done_file_name = entry.name;
    model_.output_path = entry.folder;
    model_.done_compiled.clear();   // (the list of recent files does not keep it)
    model_.done_note = std::to_string(entry.files) + (entry.files == 1 ? " file written." : " files written.");
    model_.status_text = "Done";
    load_preview_folder(fs::from_text(entry.folder), fs::to_text(fs::from_text(entry.name).stem()));
    load_functions(fs::from_text(entry.folder), {}, {}, false);
    begin_card_fade(before);
    relayout();
    invalidate();
}

// The Source card back to the Program card (Esc, or the Convert item of the rail).
void WwApp::back_to_program() {
    if (model_.view != View::Done || running_ || queue_.active()) return;
    const View before = model_.view;
    reset_to_idle("Ready");
    begin_card_fade(before);
    refresh_recent();
}

// The files the output folder holds (the main source first) and the first one's source.
void WwApp::load_preview_folder(const stdfs::path& folder, const std::string& main_stem) {
    preview_entries_ = preview::list_files(folder, main_stem);
    model_.source_tab = SourceTab::Files;   // (a conversion's Source card opens on its files; load_functions follows)
    model_.functions.clear();
    model_.can_recheck = false;
    model_.fn_filter = 0;
    model_.fn_scroll = 0;
    model_.cmp_index = -1;
    model_.cmp_picker_open = false;
    model_.preview_files.clear();
    for (const preview::FileEntry& e : preview_entries_) model_.preview_files.push_back({e.path, preview::is_script_file(e.path)});
    model_.preview_list_scroll = 0;
    select_preview(0);
}

// Show a file of the list: its first kilobytes as lines, coloured, from the top.
void WwApp::select_preview(int index) {
    model_.preview_lines.clear();
    model_.preview_spans.clear();
    model_.preview_note.clear();
    model_.preview_scroll = 0;
    model_.preview_hscroll = 0;
    if (index < 0 || static_cast<std::size_t>(index) >= preview_entries_.size()) {
        model_.preview_selected = 0;
        invalidate();
        return;
    }
    model_.preview_selected = index;
    if (model_.focus == Control::PreviewFile) model_.focus_index = index;
    const preview::FileEntry& entry = preview_entries_[static_cast<std::size_t>(index)];
    preview::Preview p = preview::read_preview(fs::from_text(model_.output_path) / fs::from_text(entry.path));
    model_.preview_spans = preview::highlight(preview::lang_for(entry.path), p.lines);
    model_.preview_lines = std::move(p.lines);
    model_.preview_note = p.note;
    relayout();
    const PreviewLayout pl = compute_preview_layout(layout_, model_);   // the row stays in view
    const float top = static_cast<float>(index) * kFileRowHeight;
    if (top < model_.preview_list_scroll) model_.preview_list_scroll = top;
    else if (top + kFileRowHeight > model_.preview_list_scroll + pl.list_area.h) model_.preview_list_scroll = top + kFileRowHeight - pl.list_area.h;
    model_.preview_list_scroll = std::clamp(model_.preview_list_scroll, 0.0f, preview_list_max_scroll(pl));
    invalidate();
}

void WwApp::scroll_preview_to(float first_line) {
    const PreviewLayout p = compute_preview_layout(layout_, model_);
    model_.preview_scroll = std::clamp(first_line, 0.0f, static_cast<float>(preview_max_first_line(model_, p)));
    invalidate();
}

// The functions of a finished conversion: what the route recorded (else what the output folder's source defines), with the verdicts the function store
// holds for the program `input` (empty for a conversion opened from Recent: the program is not known then).
void WwApp::load_functions(const stdfs::path& folder, const std::vector<convert::FunctionRecord>& recorded, const stdfs::path& input, bool can_recheck) {
    std::map<std::string, convert::FunctionVerdict> verdicts;
    if (!input.empty()) verdicts = fnsrc::stored_verdicts(input, config::current().state());
    model_.functions = fnsrc::collect(folder, recorded, verdicts);
    model_.can_recheck = can_recheck;
}

void WwApp::set_source_tab(SourceTab tab) {
    if (model_.view != View::Done || model_.preview_files.empty()) return;
    model_.source_tab = tab;
    if (tab != SourceTab::Functions) model_.cmp_index = -1;
    model_.cmp_picker_open = false;
    model_.fn_scroll = 0;
    if (model_.focus != Control::TabFiles && model_.focus != Control::TabFunctions && model_.focus != Control::TabCheck) {
        model_.focus = Control::None;
        model_.focus_index = -1;
    }
    relayout();
    invalidate();
}

// Compare: one function's assembly beside its rebuilt source.
void WwApp::open_compare(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= model_.functions.size()) return;
    const fnsrc::Pair pair = fnsrc::load_pair(fs::from_text(model_.output_path), model_.functions[static_cast<std::size_t>(index)]);
    model_.source_tab = SourceTab::Functions;
    model_.cmp_index = index;
    model_.cmp_asm = pair.asm_lines;
    model_.cmp_c = pair.c_lines;
    model_.cmp_asm_spans = preview::highlight(preview::Lang::Asm, model_.cmp_asm);
    model_.cmp_c_spans = preview::highlight(preview::Lang::C, model_.cmp_c);
    model_.cmp_links = pair.links;
    model_.cmp_asm_note = pair.asm_note;
    model_.cmp_c_note = pair.c_note;
    model_.cmp_side = -1;
    model_.cmp_line = -1;
    model_.cmp_scroll_asm = 0;
    model_.cmp_scroll_c = 0;
    model_.cmp_picker_open = false;
    model_.focus = Control::FnAll;
    model_.focus_index = -1;
    relayout();
    invalidate();
}

void WwApp::close_compare() {
    model_.cmp_index = -1;
    model_.cmp_picker_open = false;
    model_.focus = Control::None;
    model_.focus_index = -1;
    invalidate();
}

// A click on a line of Compare: it is lit with the lines that match it; the other side shows them.
void WwApp::compare_click(int side, int line) {
    model_.cmp_side = side;
    model_.cmp_line = line;
    const fnsrc::Link* link = fnsrc::link_at(model_.cmp_links, side == 0 ? fnsrc::Side::Asm : fnsrc::Side::C, line);
    if (link != nullptr) {
        const CompareLayout c = compute_compare_layout(layout_, model_);
        const int other = side == 0 ? 1 : 0;
        const int first = other == 0 ? link->asm_first : link->c_first, last = other == 0 ? link->asm_last : link->c_last;
        float& scroll = other == 0 ? model_.cmp_scroll_asm : model_.cmp_scroll_c;
        if (first < static_cast<int>(scroll) || last >= static_cast<int>(scroll) + c.visible_lines)
            scroll = static_cast<float>(std::clamp(first - 1, 0, compare_max_first_line(model_, c, other)));
    }
    invalidate();
}

void WwApp::open_picker(bool open) {
    model_.cmp_picker_open = open && model_.cmp_index >= 0;
    if (model_.cmp_picker_open) {
        model_.cmp_picker_hot = model_.cmp_index;
        model_.cmp_picker_top = std::max(0, model_.cmp_index - 4);
    }
    invalidate();
}

// Keys while the function drop-down is open.
void WwApp::picker_key(Key key) {
    const int count = static_cast<int>(model_.functions.size());
    switch (key) {
        case kKeyDown: model_.cmp_picker_hot = std::min(count - 1, model_.cmp_picker_hot + 1); break;
        case kKeyUp: model_.cmp_picker_hot = std::max(0, model_.cmp_picker_hot - 1); break;
        case kKeyHome: model_.cmp_picker_hot = 0; break;
        case kKeyEnd: model_.cmp_picker_hot = count - 1; break;
        case kKeyEnter:
        case kKeySpace: {
            const int chosen = model_.cmp_picker_hot;
            open_picker(false);
            open_compare(chosen);
            return;
        }
        case kKeyEscape:
        case kKeyF4: open_picker(false); return;
        default: break;
    }
    const int rows = static_cast<int>(kPickerRows);
    if (model_.cmp_picker_hot < model_.cmp_picker_top) model_.cmp_picker_top = model_.cmp_picker_hot;
    if (model_.cmp_picker_hot >= model_.cmp_picker_top + rows) model_.cmp_picker_top = model_.cmp_picker_hot - rows + 1;
    invalidate();
}

// Show: All, Differs, Not checked, one after the other.
void WwApp::cycle_filter() {
    model_.fn_filter = (model_.fn_filter + 1) % 3;
    model_.fn_scroll = 0;
    invalidate();
}

// Keys of the Source card's tabs. False when the key is not one of theirs.
bool WwApp::source_key(Key key) {
    if (model_.source_tab == SourceTab::Files) return false;
    if (model_.cmp_picker_open) {
        picker_key(key);
        return true;
    }
    const bool on_tab = model_.focus == Control::TabFiles || model_.focus == Control::TabFunctions || model_.focus == Control::TabCheck;
    if (on_tab && (key == kKeyLeft || key == kKeyRight)) {   // the arrows move between the tabs
        const int at = model_.focus == Control::TabFiles ? 0 : model_.focus == Control::TabFunctions ? 1 : 2;
        const int to = std::clamp(at + (key == kKeyRight ? 1 : -1), 0, 2);
        set_source_tab(static_cast<SourceTab>(to));
        model_.focus = to == 0 ? Control::TabFiles : to == 1 ? Control::TabFunctions : Control::TabCheck;
        model_.focus_index = -1;
        invalidate();
        return true;
    }
    if (model_.source_tab == SourceTab::Functions && model_.cmp_index < 0) {
        const FunctionsLayout f = compute_functions_layout(layout_, model_);
        if (model_.focus == Control::FnRow && !f.shown.empty()) {
            int at = 0;
            for (std::size_t i = 0; i < f.shown.size(); ++i)
                if (f.shown[i] == model_.focus_index) at = static_cast<int>(i);
            const int page = std::max(1, static_cast<int>(f.list_area.h / kFnRowHeight) - 1);
            int to = at;
            switch (key) {
                case kKeyUp: to = at - 1; break;
                case kKeyDown: to = at + 1; break;
                case kKeyPageUp: to = at - page; break;
                case kKeyPageDown: to = at + page; break;
                case kKeyHome: to = 0; break;
                case kKeyEnd: to = static_cast<int>(f.shown.size()) - 1; break;
                default: return false;
            }
            to = std::clamp(to, 0, static_cast<int>(f.shown.size()) - 1);
            model_.focus_index = f.shown[static_cast<std::size_t>(to)];
            const float top = static_cast<float>(to) * kFnRowHeight;   // keep the row in view
            if (top < model_.fn_scroll) model_.fn_scroll = top;
            else if (top + kFnRowHeight > model_.fn_scroll + f.list_area.h) model_.fn_scroll = top + kFnRowHeight - f.list_area.h;
            model_.fn_scroll = std::clamp(model_.fn_scroll, 0.0f, functions_max_scroll(f));
            invalidate();
            return true;
        }
        return false;
    }
    if (model_.source_tab == SourceTab::Functions && model_.cmp_index >= 0) {
        const CompareLayout c = compute_compare_layout(layout_, model_);
        const float page = static_cast<float>(std::max(1, c.visible_lines - 1));
        float delta = 0;
        switch (key) {
            case kKeyUp: delta = -1; break;
            case kKeyDown: delta = 1; break;
            case kKeyPageUp: delta = -page; break;
            case kKeyPageDown: delta = page; break;
            case kKeyEscape: close_compare(); return true;
            default: return false;
        }
        model_.cmp_scroll_asm = std::clamp(model_.cmp_scroll_asm + delta, 0.0f, static_cast<float>(compare_max_first_line(model_, c, 0)));
        model_.cmp_scroll_c = std::clamp(model_.cmp_scroll_c + delta, 0.0f, static_cast<float>(compare_max_first_line(model_, c, 1)));
        invalidate();
        return true;
    }
    return false;
}

// The wheel over the Functions list, a pane of Compare or the function drop-down. False when the point is over none of them.
bool WwApp::scroll_source(float x, float y, int lines) {
    if (model_.view != View::Done || model_.preview_files.empty() || model_.source_tab != SourceTab::Functions) return false;
    if (model_.cmp_picker_open) {
        const PickerLayout p = compute_picker_layout(layout_, model_);
        if (p.outline.contains(x, y)) {
            model_.cmp_picker_top = std::clamp(model_.cmp_picker_top - lines, 0, std::max(0, static_cast<int>(model_.functions.size()) - static_cast<int>(kPickerRows)));
            invalidate();
            return true;
        }
    }
    if (model_.cmp_index < 0) {
        const FunctionsLayout f = compute_functions_layout(layout_, model_);
        if (!f.list_area.contains(x, y)) return false;
        model_.fn_scroll = std::clamp(model_.fn_scroll - 36.0f * static_cast<float>(lines), 0.0f, functions_max_scroll(f));
        invalidate();
        return true;
    }
    const CompareLayout c = compute_compare_layout(layout_, model_);
    for (int side = 0; side < 2; ++side) {
        if (!(side == 0 ? c.asm_pane : c.c_pane).contains(x, y)) continue;
        float& scroll = side == 0 ? model_.cmp_scroll_asm : model_.cmp_scroll_c;
        scroll = std::clamp(scroll - 3.0f * static_cast<float>(lines), 0.0f, static_cast<float>(compare_max_first_line(model_, c, side)));
        invalidate();
        return true;
    }
    return false;
}


}  // namespace cb::app::window::ui
