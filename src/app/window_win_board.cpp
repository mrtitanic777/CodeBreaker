// app/window_win_board.cpp -- the Board page: opening a board, its extraction and its leaders, its cards and the conversion of one.
// cb-unity: alone
#ifdef _WIN32
#include "app/window_win_app.hpp"

namespace cb::app::window::native {

// The folder boards are kept in, and the file naming the one open last.
stdfs::path ww_boards_root() { return config::current().state("boards"); }

namespace {

bool ww_is_disc_image(const stdfs::path& file) {
    const std::string ext = text::lower(fs::to_text(file.extension()));
    return ext == ".iso" || ext == ".img" || ext == ".ima" || ext == ".vfd" || ext == ".bin";
}

}  // namespace

// A drop on the Board page is for the board: a disc image opens, anything else is said to be no image.
bool WwApp::drop_on_board(const std::vector<stdfs::path>& files) {
    if (model_.page != Page::Board) return false;
    if (files.size() == 1 && ww_is_disc_image(files[0])) open_board(files[0], {});
    else model_.status_text = "The board takes one disc image (.iso, .img)";
    invalidate();
    return true;
}

void WwApp::browse_board() {
    if (model_.board_busy) return;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put())))) return;
    const COMDLG_FILTERSPEC types[] = {{L"Disc images", L"*.iso;*.img;*.ima;*.vfd;*.bin"}, {L"All files", L"*.*"}};
    dialog->SetFileTypes(static_cast<UINT>(std::size(types)), types);
    dialog->SetTitle(L"Choose a disc image");
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
    if (FAILED(dialog->Show(hwnd_))) return;
    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(item.put()))) return;
    PWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || path == nullptr) return;
    const stdfs::path image(path);
    CoTaskMemFree(path);
    open_board(image, {});
}

// Reads the kept board of `image` (or the board at `kept`), or extracts the image, on a thread of its own.
void WwApp::open_board(const stdfs::path& image, const stdfs::path& kept) {
    if (model_.board_busy) return;
    board_tried_last_ = true;   // (set_page below must not start a second load of the board opened last)
    if (board_worker_.joinable()) board_worker_.join();
    stdfs::path root = kept;
    try {
        if (root.empty()) root = board::board_folder(ww_boards_root(), image);
    } catch (const std::exception& e) {
        model_.board_error = e.what();
        invalidate();
        return;
    }
    set_page(Page::Board);
    model_.board_busy = true;
    model_.board_error.clear();
    model_.board_percent = 0;
    model_.board_stage = "Opening";
    model_.board_detail = fs::to_text(image.filename());
    model_.status_text = "Laying out " + model_.board_detail;
    board_cancel_ = false;
    HWND window = hwnd_;
    board_worker_ = std::thread([this, window, image, root] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::optional<board::Board> result;
        std::optional<board::Index> index;
        std::optional<board::Signals> signals;
        std::string failure;
        try {
            result = board::load(root);
            if (!result && !image.empty()) {
                result = board::scan(image, root, [this, window](const board::ScanProgress& p) {
                    {
                        std::lock_guard hold(board_lock_);
                        board_latest_ = p;
                    }
                    if (!board_posted_.exchange(true)) PostMessageW(window, kWmBoardProgress, 0, 0);
                }, board_cancel_);
                if (result->complete) board::save(*result);
            }
            if (result && result->complete) {   // how the files link: read once, then kept beside the board
                index = board::load_index(*result);
                if (!index) {
                    index = board::build_index(*result, [this, window](const board::IndexProgress& p) {
                        board::ScanProgress shown;
                        shown.stage = "Linking files: " + p.stage;
                        shown.detail = board::count_words(p.done) + " of " + board::count_words(p.total);
                        shown.percent = p.total == 0 ? 0 : static_cast<int>(p.done * 100 / p.total);
                        {
                            std::lock_guard hold(board_lock_);
                            board_latest_ = shown;
                        }
                        if (!board_posted_.exchange(true)) PostMessageW(window, kWmBoardProgress, 0, 0);
                    }, board_cancel_);
                    if (index) board::save_index(*result, *index);
                }
                if (index) {   // the channels the files share: read once, then kept too
                    signals = board::load_signals(*result);
                    if (!signals) {
                        signals = board::build_signals(*result, *index, [this, window](const board::IndexProgress& p) {
                            board::ScanProgress shown;
                            shown.stage = p.stage;
                            shown.detail = board::count_words(p.done) + " of " + board::count_words(p.total);
                            shown.percent = p.total == 0 ? 0 : static_cast<int>(p.done * 100 / p.total);
                            {
                                std::lock_guard hold(board_lock_);
                                board_latest_ = shown;
                            }
                            if (!board_posted_.exchange(true)) PostMessageW(window, kWmBoardProgress, 0, 0);
                        }, board_cancel_);
                        if (signals) board::save_signals(*result, *signals);
                    }
                }
            }
        } catch (const std::exception& e) {
            failure = e.what();
        }
        {
            std::lock_guard hold(board_lock_);
            board_result_ = std::move(result);
            board_result_index_ = std::move(index);
            board_result_signals_ = std::move(signals);
            board_failure_ = std::move(failure);
        }
        PostMessageW(window, kWmBoardDone, 0, 0);
    });
    relayout();
    invalidate();
}

void WwApp::on_board_progress() {
    std::optional<board::ScanProgress> p;
    {
        std::lock_guard hold(board_lock_);
        p = std::move(board_latest_);
        board_latest_.reset();
    }
    board_posted_ = false;
    if (!p || !model_.board_busy) return;
    model_.board_stage = p->stage;
    model_.board_detail = p->detail;
    model_.board_percent = p->percent;
    invalidate();
}

void WwApp::on_board_done() {
    if (board_worker_.joinable()) board_worker_.join();
    std::optional<board::Board> result;
    std::optional<board::Index> index;
    std::optional<board::Signals> signals;
    std::string failure;
    {
        std::lock_guard hold(board_lock_);
        result = std::move(board_result_);
        board_result_.reset();
        index = std::move(board_result_index_);
        board_result_index_.reset();
        signals = std::move(board_result_signals_);
        board_result_signals_.reset();
        failure = std::move(board_failure_);
    }
    model_.board_busy = false;
    board_posted_ = false;
    if (!result || !result->complete) {
        model_.board_error = !failure.empty() ? failure : result ? std::string() : std::string("There is no board there.");
        model_.status_text = !failure.empty() ? "The image could not be read" : "Cancelled";
        relayout();
        invalidate();
        return;
    }
    model_.board = std::make_shared<board::Board>(std::move(*result));
    model_.board_selected = -1;
    model_.board_hscroll = 0;
    model_.board_scroll = {};
    model_.board_expanded = {};
    model_.board_show_done = {};
    model_.board_filters.clear();
    model_.board_orphans.reset();
    model_.board_orphans_only = false;
    model_.board_decks_open = false;
    model_.board_batch_armed = 0;
    model_.board_signal_type = -1;
    model_.board_signal_rows.clear();
    model_.board_view = 0;
    model_.board_focus = -1;
    model_.board_index = index ? std::make_shared<const board::Index>(std::move(*index)) : nullptr;
    model_.board_signals = signals ? std::make_shared<const board::Signals>(std::move(*signals)) : nullptr;
    model_.board_graph.reset();
    model_.board_flow.reset();
    model_.board_trace.reset();
    model_.board_library.reset();
    model_.board_inspecting = false;
    model_.board_inspector.reset();
    model_.board_hover.reset();
    model_.board_hover_linked = {};
    model_.board_projection.reset();
    model_.board_crumbs.clear();
    model_.board_function.clear();
    model_.board_hover_export = -1;
    board_paths_.clear();
    board_paths_.reserve(model_.board->cards.size());
    for (std::size_t i = 0; i < model_.board->cards.size(); ++i)
        board_paths_.emplace(text::lower(fs::to_text(model_.board->file_of(model_.board->cards[i]))), static_cast<std::uint32_t>(i));
    try {
        fs::write_text(ww_boards_root() / "last.txt", fs::to_text(model_.board->root));
    } catch (const std::exception&) {}   // (only what opens by itself next time)
    model_.status_text = board::count_words(model_.board->cards.size()) + " files on the board";
    board_load_decks(model_);
    if (model_.board_scores) model_.status_text += " · " + board::c_score_words(*model_.board_scores);
    refresh_board();
}

void WwApp::refresh_board() {
    board_rebuild_stacks(model_);
    relayout();
    invalidate();
}

// A card goes to the convert queue. It reaches its foundation only if the conversion ends Done (board_sync_states).
void WwApp::board_convert(int index) {
    if (!model_.board || index < 0 || static_cast<std::size_t>(index) >= model_.board->cards.size()) return;
    board::Card& card = model_.board->cards[static_cast<std::size_t>(index)];
    if (card.conv == board::Conv::Done) {
        model_.status_text = card.name + " is already converted";
    } else if (card.conv == board::Conv::Queued || card.conv == board::Conv::Running) {
        model_.status_text = card.name + " is already on its way";
    } else if (!can_take_files()) {
        model_.status_text = "Wait for the cancelled run to stop";
    } else {
        card.conv = board::Conv::Queued;
        card.note.clear();
        add_files({model_.board->file_of(card)});
        board_sync_states();
    }
    invalidate();
}

void WwApp::board_open_card(int index) {
    if (!model_.board || index < 0 || static_cast<std::size_t>(index) >= model_.board->cards.size()) return;
    const board::Card& card = model_.board->cards[static_cast<std::size_t>(index)];
    if (card.conv == board::Conv::Done) {
        ShellExecuteW(hwnd_, L"open", fs::from_text(card.output).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    const std::wstring select = L"/select,\"" + stdfs::path(model_.board->file_of(card)).make_preferred().wstring() + L"\"";
    ShellExecuteW(hwnd_, L"open", L"explorer.exe", select.c_str(), nullptr, SW_SHOWNORMAL);
}

// The cards the board sent to the queue follow it. Only what the queue really says moves a card, and a Done needs its output folder (board::record).
// The whole OS's closest functions, read on a thread of its own: 80 MB of results must not hold up the window or the scorer.
void WwApp::start_leaders() {
    if (!model_.board || !model_.board_scores || model_.board_leaders_busy) return;
    leaders_cancel_ = true;
    if (leaders_worker_.joinable()) leaders_worker_.join();
    leaders_cancel_ = false;
    model_.board_leaders_busy = true;
    leaders_worker_ = std::thread([this, window = hwnd_, scores = model_.board_scores, root = model_.board->root] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::optional<board::CLeaders> result;
        try {
            result = board::build_c_leaders(root, *scores, leaders_cancel_);
        } catch (const std::exception&) {}   // (the list says it could not be read)
        {
            std::lock_guard hold(board_lock_);
            leaders_result_ = std::move(result);
            leaders_root_ = root;
        }
        PostMessageW(window, kWmBoardLeaders, 0, 0);
    });
}

void WwApp::on_leaders_done() {
    if (leaders_worker_.joinable()) leaders_worker_.join();
    std::optional<board::CLeaders> result;
    stdfs::path root;
    {
        std::lock_guard hold(board_lock_);
        result = std::move(leaders_result_);
        leaders_result_.reset();
        root = leaders_root_;
    }
    model_.board_leaders_busy = false;
    if (result && model_.board && model_.board->root == root) {
        model_.board_leaders = std::make_shared<const board::CLeaders>(std::move(*result));
        board_search_leaders(model_);
    }
    invalidate();
}

void WwApp::board_sync_states() {
    if (!model_.board) return;
    bool moved = false, ended = false;
    for (const batch::Item& item : queue_.items()) {
        const auto it = board_paths_.find(text::lower(fs::to_text(item.file)));
        if (it == board_paths_.end()) continue;
        board::Card& card = model_.board->cards[it->second];
        if (card.conv != board::Conv::Queued && card.conv != board::Conv::Running) continue;
        switch (item.state) {
            case batch::ItemState::Waiting: break;
            case batch::ItemState::Running:
                moved = moved || card.conv != board::Conv::Running;
                card.conv = board::Conv::Running;
                break;
            case batch::ItemState::Done: board::record(card, board::Conv::Done, item.output, {}); moved = ended = true; break;
            case batch::ItemState::CannotConvert: board::record(card, board::Conv::CannotConvert, {}, item.message); moved = ended = true; break;
            case batch::ItemState::Failed: board::record(card, board::Conv::Failed, {}, item.message); moved = ended = true; break;
            case batch::ItemState::Cancelled: board::record(card, board::Conv::Cancelled, {}, {}); moved = ended = true; break;
        }
    }
    if (ended) {
        try {
            board::save_states(*model_.board);
        } catch (const std::exception& e) {
            model_.status_text = std::string("The board could not be saved: ") + e.what();
        }
    }
    if (moved) refresh_board();
}

// The window's name (the taskbar's and Alt+Tab's) says where on the map it is.
// The dots move only while a map is on screen, and not at all with Windows' "Animation effects" off.
void WwApp::sync_flow_timer() {
    const bool wanted = model_.page == Page::Board && model_.board_view != 0 && model_.board_projection != nullptr && ww_animations_on();
    if (wanted == flow_timer_on_) return;
    flow_timer_on_ = wanted;
    if (wanted) {
        flow_tick_ = std::chrono::steady_clock::now();
        SetTimer(hwnd_, kWwFlowTimer, kWwFlowFrameMs, nullptr);
    } else {
        KillTimer(hwnd_, kWwFlowTimer);
    }
}

void WwApp::sync_board_title() {
    sync_flow_timer();
    board_sync_inspector(model_);
    std::wstring title = L"CodeBreaker";
    if (model_.page == Page::Board && model_.board_view != 0 && model_.board_graph) {
        const std::vector<std::string> words = board_crumb_words(model_);
        title += L" - " + widen(words.back());
        if (model_.board_view == 3 && model_.board_library && model_.board_hover_export >= 0 && static_cast<std::size_t>(model_.board_hover_export) < model_.board_library->right.size()) {
            const board::LibraryChannel& hovered = model_.board_library->right[static_cast<std::size_t>(model_.board_hover_export)];
            title += L" [" + widen(hovered.label) + L": " + std::to_wstring(hovered.users.size()) + L" files]";
        }
    }
    if (model_.page == Page::Board && model_.board_view == 0 && model_.board_hover && model_.board)
        title += L" - " + widen(model_.board->cards[model_.board_hover->card].name) + L" [uses " + std::to_wstring(model_.board_hover->uses) + L", used by " + std::to_wstring(model_.board_hover->used_by) + L"]";
    if (model_.page == Page::Board && model_.board_inspecting && model_.board_inspector && model_.board)
        title += L" (X-Ray: " + widen(model_.board->cards[model_.board_inspector->card].name) + L")";
    if (model_.page == Page::Board && model_.board_orphans_only) title += L" {orphans}";
    if (model_.page == Page::Board && model_.board_active_deck >= 0 && static_cast<std::size_t>(model_.board_active_deck) < model_.board_decks.size())
        title += L" {deck: " + widen(model_.board_decks[static_cast<std::size_t>(model_.board_active_deck)].name) + L"}";
    if (model_.page == Page::Board && model_.board_batch_armed > 0) title += L" {queue " + std::to_wstring(model_.board_batch_armed) + L"?}";
    if (model_.page == Page::Board && !model_.board_filters.empty()) title += L" {" + std::to_wstring(model_.board_filters.size()) + L" filters}";
    if (title != board_title_) {
        board_title_ = title;
        SetWindowTextW(hwnd_, title.c_str());
    }
}

// A dragged card let go: on a foundation it is sent to be converted; it does not land there until that is true.
void WwApp::board_release(float x, float y) {
    const int card = model_.board_drag;
    model_.board_drag = -1;
    model_.board_drop_pile = -1;
    board_press_card_ = -1;
    if (card < 0 || !model_.board) return;
    if (board_foundation_at(compute_board_layout(layout_, model_), model_, x, y) >= 0) board_convert(card);
    invalidate();
}


}  // namespace cb::app::window::native
#endif  // _WIN32
