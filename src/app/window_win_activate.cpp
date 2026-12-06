// app/window_win_activate.cpp -- what a click on a control of a page does (Tools, Settings, Board) and the wheel on a page.
// cb-unity: alone
#ifdef _WIN32
#include "app/window_win_app.hpp"

namespace cb::app::window::native {

// Activating a part of the Tools or Settings page (a click released on it, or Enter or Space on the focused one).
void WwApp::activate_page(Control c, int index) {
    switch (c) {
        case Control::NavConvert:
            if (model_.page == Page::Convert) back_to_program();   // (on the Source card: back to the Program card)
            else set_page(Page::Convert);
            break;
        case Control::RecentRow: open_recent(index); break;
        case Control::RecentRemove: remove_recent(index); break;
        case Control::PreviewFile:
            if (index >= 0 && index != model_.preview_selected) select_preview(index);
            break;
        case Control::CodeView:
        case Control::OutputBox: break;
        case Control::TabFiles: set_source_tab(SourceTab::Files); break;
        case Control::TabFunctions: set_source_tab(SourceTab::Functions); break;
        case Control::TabCheck: set_source_tab(SourceTab::Check); break;
        case Control::FnRow: open_compare(index); break;
        case Control::FnFilter: cycle_filter(); break;
        case Control::FnAll: close_compare(); break;
        case Control::FnPicker: open_picker(!model_.cmp_picker_open); break;
        case Control::FnPickItem: break;
        case Control::CheckShow:
            model_.fn_filter = 1;
            set_source_tab(SourceTab::Functions);
            break;
        case Control::CheckAgain: break;   // (disabled until a route can judge again: Outcome::can_recheck)
        case Control::CmpAsmLine: compare_click(0, index); break;
        case Control::CmpCLine: compare_click(1, index); break;
        case Control::NavTools: set_page(Page::Tools); break;
        case Control::NavBoard: set_page(Page::Board); break;
        case Control::BoardOpen: browse_board(); break;
        case Control::BoardCancel:
            board_cancel_ = true;
            model_.board_stage = "Cancelling";
            invalidate();
            break;
        case Control::BoardSearch: set_focus(Control::BoardSearch, -1); break;
        case Control::BoardLeadersSearch: set_focus(Control::BoardLeadersSearch, -1); break;
        case Control::BoardLeadersExport:
            if (model_.board && !board_leader_rows(model_).empty()) {
                try {
                    model_.status_text = "Exported the function table: " + fs::to_text(board_export_leaders(model_));
                } catch (const std::exception& e) {
                    model_.status_text = std::string("The export failed: ") + e.what();
                }
                invalidate();
            }
            break;
        case Control::BoardFoundation:   // the pile shows what is really on it, or back to what is left to do
            if (index >= 0 && index < static_cast<int>(board::kPileCount)) {
                model_.board_show_done[static_cast<std::size_t>(index)] = !model_.board_show_done[static_cast<std::size_t>(index)];
                model_.board_scroll[static_cast<std::size_t>(index)] = 0;
                invalidate();
            }
            break;
        case Control::BoardExpand:
            if (index >= 0 && index < static_cast<int>(board::kPileCount)) {
                model_.board_expanded[static_cast<std::size_t>(index)] = !model_.board_expanded[static_cast<std::size_t>(index)];
                model_.board_scroll[static_cast<std::size_t>(index)] = 0;
                invalidate();
            }
            break;
        case Control::BoardCard:   // a library opens on its imports and exports; any other card is selected
            model_.board_selected = index;
            board_hover_card(model_, -1);
            if (model_.board_index && model_.board && index >= 0 && model_.board->cards[static_cast<std::size_t>(index)].pile == board::Pile::Libraries) board_show_view(model_, 3);
            else if (model_.board_index) board_inspect_card(model_, index);
            relayout();
            invalidate();
            break;
        case Control::BoardViewTab:
            board_show_view(model_, index);
            relayout();
            invalidate();
            break;
        case Control::BoardMap:
            model_.board_selected = index;
            board_show_view(model_, 3);
            relayout();
            invalidate();
            break;
        case Control::BoardLinkChip:
            if (index >= 0 && index < 3 && model_.board_width == board::Width::Files) {   // (Links and Calls are of imports only)
                const unsigned bit = 1u << static_cast<unsigned>(index);
                if ((model_.board_links & ~bit) != 0 || (model_.board_links & bit) == 0) {   // (one kind always stays on)
                    model_.board_links ^= bit;
                    board_refresh_maps(model_);
                    relayout();
                    invalidate();
                }
            }
            break;
        case Control::BoardWidth:
            if (index >= 0 && index < 3) {
                model_.board_width = static_cast<board::Width>(index);
                board_refresh_maps(model_);
                relayout();
                invalidate();
            }
            break;
        case Control::BoardFlowBand:   // a band: on to its most linked file
            if (model_.board_flow) {
                const bool right = index >= 100;
                const auto at = static_cast<std::size_t>(right ? index - 100 : index);
                const std::vector<board::FlowBand>& bands = right ? model_.board_flow->out : model_.board_flow->in;
                if (at < bands.size()) {
                    model_.board_function.clear();
                    board_go_to(model_, static_cast<int>(bands[at].top));
                }
                relayout();
                invalidate();
            }
            break;
        case Control::BoardNode:
        case Control::BoardUser:
            board_go_to(model_, index);
            relayout();
            invalidate();
            break;
        case Control::BoardLeft:
        case Control::BoardRight:   // a channel: a module, or a function of the one in view, becomes the centre
            if (model_.board_library) {
                const std::vector<board::LibraryChannel>& side = c == Control::BoardLeft ? model_.board_library->left : model_.board_library->right;
                if (index >= 0 && static_cast<std::size_t>(index) < side.size()) {
                    const board::LibraryChannel& channel = side[static_cast<std::size_t>(index)];
                    if (channel.module >= 0) board_go_to(model_, static_cast<int>(channel.module));
                    else board_go_to(model_, model_.board_focus, std::string(channel.key));
                    relayout();
                    invalidate();
                }
            }
            break;
        case Control::BoardCView:
            board_toggle_c_view(model_, static_cast<board::CView>(index));
            relayout();
            invalidate();
            break;
        case Control::BoardOrphans:
            board_toggle_orphans(model_);
            relayout();
            invalidate();
            break;
        case Control::BoardDecks:
            model_.board_decks_open = !model_.board_decks_open;
            invalidate();
            break;
        case Control::BoardDeckRow:
            try {
                if (index < 0) board_save_deck(model_);
                else board_apply_deck(model_, index);
            } catch (const std::exception& e) {
                model_.status_text = std::string("The deck could not be saved: ") + e.what();
            }
            model_.board_decks_open = false;
            relayout();
            invalidate();
            break;
        case Control::BoardDeckRemove:
            try {
                board_remove_deck(model_, index);
            } catch (const std::exception& e) {
                model_.status_text = std::string("The deck could not be removed: ") + e.what();
            }
            relayout();
            invalidate();
            break;
        case Control::BoardExport:
            if (model_.board && model_.board_index) {
                try {
                    const stdfs::path written = board_export(model_);
                    model_.status_text = "Exported JSON, GraphML and a Maltego table: " + fs::to_text(written);
                } catch (const std::exception& e) {
                    model_.status_text = std::string("The export failed: ") + e.what();
                }
                invalidate();
            }
            break;
        case Control::BoardBatch:   // once: how many. Again: they join the convert queue, most linked first. While a run is under way: stop it.
            if (running_ || queue_.active()) {
                cancel_conversion();
                model_.board_batch_armed = 0;
            } else if (model_.board_batch_armed == 0) {
                model_.board_batch_armed = model_.board_batch.size();
            } else if (model_.board) {
                std::vector<stdfs::path> files;
                files.reserve(model_.board_batch.size());
                for (const std::uint32_t card : model_.board_batch) {
                    board::Card& queued = model_.board->cards[card];
                    queued.conv = board::Conv::Queued;
                    queued.note.clear();
                    files.push_back(model_.board->file_of(queued));
                }
                model_.board_batch_armed = 0;
                add_files(files);
                board_sync_states();
                board_rebuild_stacks(model_);
            }
            invalidate();
            break;
        case Control::BoardInspect:
            if (model_.board_inspecting) board_inspect_card(model_, -1);
            else board_inspect_card(model_, index);
            relayout();
            invalidate();
            break;
        case Control::BoardInspectClose:
            board_inspect_card(model_, -1);
            relayout();
            invalidate();
            break;
        case Control::BoardCompareClose:
            board_close_compare(model_);
            invalidate();
            break;
        case Control::BoardCompareBytes:
            board_toggle_compare_bytes(model_);
            invalidate();
            break;
        case Control::BoardComparePrev:
            board_compare_step(model_, -1);
            invalidate();
            break;
        case Control::BoardCompareNext:
            board_compare_step(model_, 1);
            invalidate();
            break;
        case Control::BoardLeaders:
            if (board_toggle_leaders(model_)) start_leaders();
            invalidate();
            break;
        case Control::BoardHistory:
            board_toggle_history(model_);
            invalidate();
            break;
        case Control::BoardHistoryClose:
            board_close_history(model_);
            invalidate();
            break;
        case Control::BoardHistorySnapshot:   // the scores as they are now, kept to compare with later
            if (model_.board) {
                try {
                    const std::chrono::zoned_time now{std::chrono::current_zone(), std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())};
                    const std::string name = board::c_snapshot_name(now.get_local_time());
                    board::save_c_snapshot(model_.board->root, name, fs::read_text(model_.board->root / "c_scores.tsv"));
                    board_history_refresh(model_);
                    model_.status_text = "Snapshot of the scores kept: " + board::c_snapshot_words(name);
                } catch (const std::exception& e) {
                    model_.status_text = std::string("The snapshot could not be kept: ") + e.what();
                }
                invalidate();
            }
            break;
        case Control::BoardLeadersClose:
            board_close_leaders(model_);
            invalidate();
            break;
        case Control::BoardLeaderRow:
            board_open_leader(model_, index);
            invalidate();
            break;
        case Control::BoardInspectRow:   // a file: the drawer goes to it; a signal: the board shows what shares it; a near miss: side by side
            if (model_.board_inspector && index >= 0 && static_cast<std::size_t>(index) < model_.board_inspector->rows.size()) {
                const board::InspectorRow row = model_.board_inspector->rows[static_cast<std::size_t>(index)];
                if (row.kind == board::InspectorRow::Kind::Function) {
                    board_open_compare(model_, index);
                } else if (row.card >= 0) {
                    board_inspect_card(model_, static_cast<int>(row.card));
                } else if (row.signal >= 0) {
                    if (model_.board_view != 0) board_crumb_back(model_, -1);
                    if (std::find(model_.board_filters.begin(), model_.board_filters.end(), static_cast<std::uint32_t>(row.signal)) == model_.board_filters.end())
                        board_toggle_filter(model_, static_cast<std::uint32_t>(row.signal));
                }
                relayout();
                invalidate();
            }
            break;
        case Control::BoardSignalType:
            board_open_signals(model_, index);
            invalidate();
            break;
        case Control::BoardSignalRow:
            board_toggle_filter(model_, static_cast<std::uint32_t>(index));
            relayout();
            invalidate();
            break;
        case Control::BoardFilterChip:
            board_toggle_filter(model_, static_cast<std::uint32_t>(index));
            relayout();
            invalidate();
            break;
        case Control::BoardGroupCopies:
            model_.board_group_copies = !model_.board_group_copies;
            board_rebuild_stacks(model_);
            relayout();
            invalidate();
            break;
        case Control::BoardCrumb:
            board_crumb_back(model_, index);
            relayout();
            invalidate();
            break;
        case Control::BoardCardOpen: board_open_card(index); break;
        case Control::BoardCardConvert: board_convert(index); break;
        case Control::NavSettings: set_page(Page::Settings); break;
        case Control::ToolRow: select_tool(index); break;
        case Control::Run:
            if (run_ != nullptr) stop_tool();
            else run_tool();
            break;
        case Control::FieldBrowse: browse_field(index); break;
        case Control::FieldBrowseFolder: browse_field(index, true); break;
        case Control::OpenResult: open_result(); break;
        case Control::ToolOutputToggle:
            model_.tool_output_shown = !model_.tool_output_shown;
            model_.output_scroll = 0;
            model_.focus = Control::ToolOutputToggle;
            model_.focus_index = -1;
            relayout();
            invalidate();
            break;
        case Control::ToolChoice:
            if (model_.tool_selected >= 0 && index >= 0 && index < static_cast<int>(model_.tool_choices.size())) {
                model_.tool_choice = index;
                model_.focus = Control::ToolChoice;
                model_.focus_index = index;
                tool_values_[model_.tool_selected].choice = index;
                invalidate();
            }
            break;
        case Control::SettingsAdvanced: open_advanced(true); break;
        case Control::SettingsBack: open_advanced(false); break;
        case Control::SettingsNav:
            if (index >= 0 && static_cast<std::size_t>(index) < model_.settings_nav.size() && !model_.settings_nav[static_cast<std::size_t>(index)].heading) {
                model_.settings_group = index;
                model_.settings_query.clear();
                model_.field_popup = -1;
                fill_settings();
                set_focus(Control::SettingsNav, index);
            }
            break;
        case Control::SettingsSearch: set_focus(Control::SettingsSearch, -1); break;
        case Control::SettingsScan: {
            model_.status_text = "Looking on this computer...";
            invalidate();
            UpdateWindow(hwnd_);
            const std::vector<std::string> found = settings::attach_found(settings_config_);
            fill_settings(true);
            model_.status_text = found.empty() ? "Scanned: nothing new found" : "Found and attached: " + text::join(found, ", ");
            invalidate();
            break;
        }
        case Control::ToolTileButton:
            if (index >= 0 && static_cast<std::size_t>(index) < model_.tool_tiles.size()) attach_tool(model_.tool_tiles[static_cast<std::size_t>(index)]);
            break;
        case Control::ToolAttach:
            if (index >= 0 && static_cast<std::size_t>(index) < model_.tool_attachable.size()) attach_tool(model_.tool_attachable[static_cast<std::size_t>(index)]);
            break;
        case Control::ToolTileGet:
            if (index >= 0 && static_cast<std::size_t>(index) < model_.tool_tiles.size() && !model_.tool_tiles[static_cast<std::size_t>(index)].download.empty()) {
                const std::string& url = model_.tool_tiles[static_cast<std::size_t>(index)].download;
                if (url.starts_with("https://")) ShellExecuteW(hwnd_, L"open", widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            break;
        case Control::Locate: locate_tool(index); break;
        case Control::Field: {
            std::vector<FieldItem>& fields = model_.page == Page::Settings ? model_.setting_fields : model_.tool_fields;
            if (index < 0 || static_cast<std::size_t>(index) >= fields.size()) break;
            FieldItem& f = fields[static_cast<std::size_t>(index)];
            if (f.kind == 4) {   // a switch
                f.text = f.text.empty() ? "1" : "";
                model_.focus = Control::Field;
                model_.focus_index = index;
                edited();
                if (model_.page == Page::Settings) commit_setting(index);
            } else if (f.kind == 3) {
                open_field_popup(model_.field_popup == index ? -1 : index);
            } else {
                set_focus(Control::Field, index);
            }
            break;
        }
        default: break;
    }
}

void WwApp::scroll_page(float x, float y, int lines) {
    const float step = 36.0f * static_cast<float>(lines);
    if (model_.page == Page::Tools) {
        const ToolsLayout t = compute_tools_layout(layout_, model_);
        if (t.list_area.contains(x, y)) {
            model_.tool_scroll = std::clamp(model_.tool_scroll - step, 0.0f, std::max(0.0f, t.list_content_height - t.list_area.h));
        } else if (t.output.contains(x, y)) {
            model_.output_scroll = std::max(0.0f, model_.output_scroll + static_cast<float>(lines) * 3.0f);
        }
    } else if (model_.page == Page::Settings) {
        const SettingsLayout s = compute_settings_layout(layout_, model_);
        model_.setting_scroll = std::clamp(model_.setting_scroll - step, 0.0f, std::max(0.0f, s.form.content_height - s.fields_area.h));
    } else if (model_.page == Page::Board && model_.board_view == 0 && model_.board_compare && layout_board_compare(compute_board_layout(layout_, model_)).outline.contains(x, y)) {   // the side under the pointer
        const BoardCompareLayout panel = layout_board_compare(compute_board_layout(layout_, model_));
        const int side = x >= panel.assembly.x ? 1 : 0;
        float& scroll = model_.board_compare_scroll[static_cast<std::size_t>(side)];
        scroll = std::clamp(scroll - step * 2, 0.0f, board_compare_max_scroll(panel, model_, side));
    } else if (model_.page == Page::Board && model_.board_view == 0 && model_.board_history_open && layout_board_history(compute_board_layout(layout_, model_), model_).outline.contains(x, y)) {   // what changed
        model_.board_history_scroll = std::clamp(model_.board_history_scroll - step * 2, 0.0f, layout_board_history(compute_board_layout(layout_, model_), model_).max_scroll);
    } else if (model_.page == Page::Board && model_.board_view == 0 && model_.board_leaders_open && layout_board_leaders(compute_board_layout(layout_, model_), model_).outline.contains(x, y)) {   // the closest functions
        model_.board_leaders_scroll = std::clamp(model_.board_leaders_scroll - step * 2, 0.0f, layout_board_leaders(compute_board_layout(layout_, model_), model_).max_scroll);
    } else if (model_.page == Page::Board && model_.board_inspecting && compute_board_layout(layout_, model_).drawer.contains(x, y)) {   // the X-Ray drawer
        model_.board_inspect_scroll = std::clamp(model_.board_inspect_scroll - step * 2, 0.0f, layout_inspector(compute_board_layout(layout_, model_), model_).max_scroll);
    } else if (model_.page == Page::Board && model_.board && model_.board_view == 0 && model_.board_signal_type >= 0 &&
               layout_signal_panel(compute_board_layout(layout_, model_), model_).outline.contains(x, y)) {   // the open list of signals
        model_.board_signal_scroll = std::clamp(model_.board_signal_scroll - step * 2, 0.0f, layout_signal_panel(compute_board_layout(layout_, model_), model_).max_scroll);
    } else if (model_.page == Page::Board && model_.board && model_.board_view == 3 && model_.board_library) {   // the Library view: the list under the pointer
        const LibraryLayout library = layout_library(compute_board_layout(layout_, model_).canvas, *model_.board_library, model_.board_left_scroll, model_.board_right_scroll, model_.board_hover_export);
        if (library.left_area.contains(x, y)) model_.board_left_scroll = std::clamp(model_.board_left_scroll - step * 2, 0.0f, library.left_max_scroll);
        else if (library.right_area.contains(x, y)) model_.board_right_scroll = std::clamp(model_.board_right_scroll - step * 2, 0.0f, library.right_max_scroll);
    } else if (model_.page == Page::Board && model_.board) {
        const BoardLayout b = compute_board_layout(layout_, model_);
        bool scrolled = false;
        if ((GetKeyState(VK_SHIFT) & 0x8000) == 0) {   // over an expanded column: it scrolls; anywhere else the columns move sideways
            for (std::size_t i = 0; i < board::kPileCount && !scrolled; ++i) {
                const BoardColumn c = compute_board_column(b, model_, i);
                if (!c.expanded || !c.area.contains(x, y)) continue;
                model_.board_scroll[i] = std::clamp(model_.board_scroll[i] - step * 2, 0.0f, board_max_scroll(c));
                scrolled = true;
            }
        }
        if (!scrolled) model_.board_hscroll = std::clamp(model_.board_hscroll - step * 2, 0.0f, board_max_hscroll(b));
    }
    invalidate();
}


}  // namespace cb::app::window::native
#endif  // _WIN32
