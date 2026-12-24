// app/Windows/window_win_run.cpp -- a conversion: the queue of files, the worker's progress and its end, the notification, the welcome and the fades.
// cb-unity: alone
#include "app/Windows/window_win_app.hpp"

namespace cb::app::window::native {

void WwApp::cancel_conversion() {
    if (!running_) return;
    cancel_ = true;
    queue_.cancel_waiting();   // (Cancel all: the files still waiting are not started)
    model_.status_text = "Cancelling…";
    model_.stage_label = "Cancelling";
    sync_queue();
}

void WwApp::reset_to_idle(const std::string& status) {
    Model m = model_;   // (the pages and what they hold stay; the Convert page starts over)
    m.view = View::Idle;
    m.dragging = false;
    m.file_name.clear();
    m.stage_label.clear();
    m.detail.clear();
    m.percent = 0;
    m.info_title.clear();
    m.info_message.clear();
    m.output_path.clear();
    m.done_note.clear();
    m.stream.clear();
    m.stream_cursor = false;
    m.language_open = false;
    m.pressed = Control::None;
    m.status_text = status;
    model_ = std::move(m);
    stream_.clear();
    KillTimer(hwnd_, kWwStreamTimer);
    KillTimer(hwnd_, kWwClockTimer);
    relayout();
    invalidate();
}

// The language the run writes `file` in: the one chosen when the translator can write it for this file, else the first it can (not remembered).
LanguageItem WwApp::language_for(const stdfs::path& file) const {
    const std::vector<LanguageItem> items = ww_items(convert::targets_for(file));
    const std::string wanted = model_.languages.empty() ? std::string("original") : model_.languages[static_cast<std::size_t>(model_.language_selected)].id;
    for (const LanguageItem& i : items)
        if (i.id == wanted && i.supported) return i;
    for (const LanguageItem& i : items)
        if (i.supported) return i;
    return LanguageItem{"original", "Original", true, {}};
}

// Files to convert. With no run under way they start one (a single file behaves as it always did: its own progress, then its Source card); while a run
// is under way they join the end of its queue, and the Program card lists the files.
void WwApp::add_files(const std::vector<stdfs::path>& files) {
    if (files.empty()) return;
    if (running_ || queue_.active()) {
        if (cancel_) return;
        queue_.add(files);
        sync_queue();
        return;
    }
    if (worker_.joinable()) worker_.join();
    queue_.clear();
    queue_.add(files);
    run_results_.clear();
    begin_run();
}

// The window turns to the working view for the queue just made, then runs its first file.
void WwApp::begin_run() {
    const stdfs::path first = queue_.items().front().file;
    // the translator says which languages it can write for this file; one the file cannot have gives way to the first it can (not remembered)
    set_language_list(convert::targets_for(first));
    model_.language_selected = ww_index_of(model_.languages, language_for(first).id);
    const View before = model_.view;
    skip_welcome();
    model_.view = View::Working;
    begin_card_fade(before);   // (from the Source card: it fades out with what it showed -- the output path and note stay until the next Done)
    model_.focus = Control::None;
    model_.queue.clear();
    model_.queue_scroll = 0;
    taskbar_.set(Taskbar::State::Indeterminate);
    KillTimer(hwnd_, kWwTaskbarTimer);
    run_started_ = std::chrono::steady_clock::now();   // the running clock starts with the work
    model_.elapsed = elapsed_clock(std::chrono::seconds{0});
    SetTimer(hwnd_, kWwClockTimer, kWwClockMs, nullptr);
    if (ww_animations_on()) {
        stream_tick_ = std::chrono::steady_clock::now();
        stream_frames_ = 0;
        SetTimer(hwnd_, kWwStreamTimer, kWwStreamFrameMs, nullptr);
    }
    run_next();
}

// Start the next file of the queue on the worker thread.
void WwApp::run_next() {
    const int next = queue_.next_waiting();
    if (next < 0) return;
    if (worker_.joinable()) worker_.join();
    const stdfs::path file = queue_.items()[static_cast<std::size_t>(next)].file;
    const LanguageItem language = language_for(file);
    const std::string target = language.id;
    queue_.start(static_cast<std::size_t>(next));
    board_sync_states();
    running_item_ = next;
    run_language_name_ = target == "original" ? std::string() : language.name;
    model_.file_name = queue_.items()[static_cast<std::size_t>(next)].name;
    model_.stage_label = std::string(convert::state_label(convert::State::Identifying));
    model_.detail.clear();
    model_.percent = 0;
    model_.status_text = (target == "original" ? "Converting " + model_.file_name : "Translating " + model_.file_name + " to " + language.name);
    stream_.clear();
    model_.stream.clear();
    model_.stream_cursor = false;
    {
        std::lock_guard hold(lock_);
        stream_waiting_.clear();
    }
    cancel_ = false;   // (before the queue is shown: the status text of several files is not kept while cancelling)
    sync_queue();
    running_ = true;
    HWND window = hwnd_;
    worker_ = std::thread([this, file, window, target] {
        convert::Request request;
        request.input = file;
        request.converted_root = convert::converted_root();
        convert::Outcome outcome;
        try {
            outcome = convert::convert(
                request, convert::standard_planner(target),
                [this, window](const convert::Progress& p) {
                    {
                        std::lock_guard hold(lock_);
                        latest_ = p;
                        stream_waiting_.insert(stream_waiting_.end(), p.lines.begin(), p.lines.end());
                        if (stream_waiting_.size() > CharStream::kStreamPendingLines)
                            stream_waiting_.erase(stream_waiting_.begin(), stream_waiting_.end() - static_cast<std::ptrdiff_t>(CharStream::kStreamPendingLines));
                    }
                    if (!progress_posted_.exchange(true)) PostMessageW(window, kWmProgress, 0, 0);
                },
                cancel_);
        } catch (const std::exception& e) {
            outcome.state = convert::State::Failed;
            outcome.message = e.what();
        }
        {
            std::lock_guard hold(lock_);
            outcome_ = std::move(outcome);
        }
        running_ = false;
        PostMessageW(window, kWmFinished, 0, 0);
    });
}

// The queue's rows, "n of m done" and the status text of several files, the layout they imply, and the taskbar button's progress.
void WwApp::sync_queue() {
    const bool batch = queue_.total() > 1;
    model_.queue.clear();
    if (batch) {
        for (const batch::Item& item : queue_.items()) {
            QueueRowItem row;
            row.name = item.name;
            row.status = batch::Queue::status_words(item);
            row.percent = item.percent;
            row.state = static_cast<int>(item.state);   // (Waiting, Running, Done, CannotConvert, Failed, Cancelled are 0..5)
            if (item.state == batch::ItemState::Running) row.detail = item.stage + (item.detail.empty() ? std::string() : " \xC2\xB7 " + item.detail);
            model_.queue.push_back(std::move(row));
        }
        model_.queue_note = queue_.progress_words();
        if (!cancel_) model_.status_text = "Converting " + std::to_string(queue_.total()) + " files";
    } else {
        model_.queue_note.clear();
        model_.queue_scroll = 0;
    }
    relayout();
    if (batch) model_.queue_scroll = std::clamp(model_.queue_scroll, 0.0f, queue_max_scroll(compute_queue_layout(layout_, model_)));
    invalidate();
    update_taskbar();
}

// The taskbar button's bar follows the run: a moving one until there is a percentage, then the percentage (of the whole queue when there are several files).
void WwApp::update_taskbar() {
    if (!queue_.active()) return;
    const int percent = queue_.total() > 1 ? queue_.overall_percent() : model_.percent;
    taskbar_.set(percent <= 0 ? Taskbar::State::Indeterminate : Taskbar::State::Normal, percent);
}

void WwApp::on_progress() {
    std::optional<convert::Progress> p;
    std::vector<std::string> lines;
    {
        std::lock_guard hold(lock_);
        p = std::move(latest_);
        latest_.reset();
        lines.swap(stream_waiting_);
    }
    progress_posted_ = false;
    if (!p || model_.view != View::Working) return;
    if (!cancel_) model_.stage_label = p->label;
    model_.detail = p->detail;
    model_.percent = p->percent;
    if (running_item_ >= 0) queue_.progress(static_cast<std::size_t>(running_item_), p->percent, p->label, p->detail);
    if (!lines.empty()) {
        stream_.push(lines);
        if (!ww_animations_on()) {   // Windows' "Animation effects" off: the newest lines, still, no typing and no blinking cursor
            stream_.show_all();
            model_.stream = stream_.visible(kWwStreamRows);
            model_.stream_cursor = false;
        }
    }
    sync_queue();
}

// A finished run that the person is not looking at (the window is not in front, or is minimised) says so.
void WwApp::notify_finished() {
    if (!notifier_ || run_results_.empty()) return;
    if (GetForegroundWindow() == hwnd_ && !IsIconic(hwnd_)) return;
    notifier_->show(notify::compose(run_results_));
}

// A button or click on the notification: Open folder, or Show (the window comes forward).
void WwApp::on_toast(WPARAM action) {
    if (action == 1) {
        open_output();
        return;
    }
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
}

// The welcome as the window opens: its words fade in, stay, fade out, then the page fades in. Not when Windows' animations are off.
void WwApp::start_welcome() {
    if (!ww_animations_on()) return;
    model_.welcome = true;
    model_.welcome_alpha = 0;
    model_.chrome_alpha = 0;
    welcome_start_ = std::chrono::steady_clock::now();
    SetTimer(hwnd_, kWwFadeTimer, kWwFadeFrameMs, nullptr);
}

// A click or a key during the welcome: straight to the page fading in.
void WwApp::skip_welcome() {
    if (!model_.welcome) return;
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - welcome_start_).count();
    if (elapsed < kWwWelcomeOut)
        welcome_start_ = std::chrono::steady_clock::now() - std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(kWwWelcomeOut));
    model_.welcome_alpha = 0;
}

// The Convert page's one card changes between Program and Source: the old one fades out, then the new one fades in.
void WwApp::begin_card_fade(View from) {
    const bool was_source = from == View::Done, is_source = model_.view == View::Done;
    if (was_source == is_source || !ww_animations_on()) {
        model_.card_alpha = 1;
        model_.fade_from_alpha = 0;
        return;
    }
    model_.fade_from = from;
    model_.fade_from_alpha = 1;
    model_.card_alpha = 0;
    card_fading_ = true;
    fade_start_ = std::chrono::steady_clock::now();
    SetTimer(hwnd_, kWwFadeTimer, kWwFadeFrameMs, nullptr);
}

void WwApp::fade_frame() {
    const auto now = std::chrono::steady_clock::now();
    if (model_.welcome) {
        const double t = std::chrono::duration<double>(now - welcome_start_).count();
        if (t < kWwWelcomeIn) model_.welcome_alpha = ww_ease(t / kWwWelcomeIn);
        else if (t < kWwWelcomeHold) model_.welcome_alpha = 1;
        else if (t < kWwWelcomeOut) model_.welcome_alpha = 1 - ww_ease((t - kWwWelcomeHold) / (kWwWelcomeOut - kWwWelcomeHold));
        else model_.welcome_alpha = 0;
        model_.chrome_alpha = t < kWwWelcomeOut ? 0 : ww_ease((t - kWwWelcomeOut) / (kWwWelcomeEnd - kWwWelcomeOut));
        if (t >= kWwWelcomeEnd) {
            model_.welcome = false;
            model_.chrome_alpha = 1;
            if (update_waits_) update_show();   // (it came during the welcome)
        }
    }
    if (card_fading_) {
        const double t = std::chrono::duration<double>(now - fade_start_).count();
        model_.fade_from_alpha = t < kWwCardOut ? 1 - ww_ease(t / kWwCardOut) : 0;
        model_.card_alpha = t < kWwCardOut ? 0 : ww_ease((t - kWwCardOut) / kWwCardIn);
        if (t >= kWwCardOut + kWwCardIn) {
            card_fading_ = false;
            model_.card_alpha = 1;
            model_.fade_from_alpha = 0;
        }
    }
    if (!model_.welcome && !card_fading_) KillTimer(hwnd_, kWwFadeTimer);
    invalidate();
}

// The stream's timer: type on by the time that passed, blink the cursor, draw. It stops when the conversion is no longer running.
void WwApp::stream_frame() {
    if (model_.view != View::Working) {
        KillTimer(hwnd_, kWwStreamTimer);
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const double seconds = std::min(0.25, std::chrono::duration<double>(now - stream_tick_).count());
    stream_tick_ = now;
    ++stream_frames_;
    const bool was_typing = stream_.typing();
    stream_.advance(seconds);
    const bool cursor = (stream_frames_ / 16) % 2 == 0;   // on and off about every half second
    if (!was_typing && !stream_.typing() && cursor == model_.stream_cursor) return;   // nothing changed on screen
    model_.stream = stream_.visible(kWwStreamRows);
    model_.stream_cursor = cursor;
    invalidate();
}

// The Source card (or the InfoBar) for the file `item` ended with; what the Program card showed as it ended (`stage`, `detail`, `stream`) fades out with it.
void WwApp::present_item(const batch::Item& item, const std::string& stage, const std::string& detail, const std::vector<std::string>& stream) {
    const View before = model_.view;
    reset_to_idle("Ready");
    model_.file_name = item.name;
    switch (item.state) {
        case batch::ItemState::Done: {
            model_.view = View::Done;
            model_.stage_label = stage;
            model_.detail = detail;
            model_.percent = 100;
            model_.stream = stream;
            model_.done_file_name = item.name;
            model_.output_path = narrow(item.output.wstring());
            model_.done_note = std::to_string(item.files) + (item.files == 1 ? " file written." : " files written.");
            if (!item.checked.empty()) model_.done_note += " Checked: " + item.checked;
            if (std::error_code ec; stdfs::is_regular_file(item.output / "build" / item.file.filename(), ec))   // the program assembled from its source
                model_.done_note += " Built: build\\" + narrow(item.file.filename().wstring()) + ".";
            if (queue_.total() == 1 && run_started_ != std::chrono::steady_clock::time_point{})   // one file: how long it took, counted from when the work began
                model_.done_note += " Took " + took_words(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - run_started_)) + ".";
            model_.status_text = "Done";
            load_preview_folder(item.output, fs::to_text(item.file.stem()));
            load_functions(item.output, item.functions, item.file, item.can_recheck);
            break;
        }
        case batch::ItemState::CannotConvert:
            model_.view = View::Unsupported;
            model_.info_title = "This file can't be converted";
            model_.info_message = item.message;
            model_.status_text = "Cannot convert this file";
            break;
        case batch::ItemState::Cancelled: model_.status_text = "Cancelled"; break;
        default:
            model_.view = View::Failed;
            model_.info_title = "The conversion failed";
            model_.info_message = item.message;
            model_.status_text = "Something went wrong";
            break;
    }
    begin_card_fade(before);
    relayout();
    invalidate();
}

// Every file of the queue has ended: the card shows the last one that was converted (or, when none was, how the last one ended), Recent has them all,
// the taskbar button is cleared (red when something failed), and a window that is not in front says so with a notification.
void WwApp::finish_run() {
    board_sync_states();   // (files still waiting when Cancel was pressed)
    const std::string stage = model_.stage_label, detail = model_.detail;
    const std::vector<std::string> stream = model_.stream;
    const std::size_t total = queue_.total(), converted = queue_.done();
    int shown = queue_.last_done();
    if (shown < 0) shown = static_cast<int>(total) - 1;
    const batch::Item item = queue_.items()[static_cast<std::size_t>(shown)];
    bool cancelled = false, failed = false;
    for (const batch::Item& i : queue_.items()) {
        cancelled = cancelled || i.state == batch::ItemState::Cancelled;
        failed = failed || i.state == batch::ItemState::Failed;
    }
    present_item(item, stage, detail, stream);
    if (total > 1) {
        if (cancelled) {
            model_.status_text = "Cancelled: " + std::to_string(converted) + " of " + std::to_string(total) + " converted";
        } else if (item.state == batch::ItemState::Done) {
            model_.status_text = "Done: " + std::to_string(converted) + " of " + std::to_string(total) + " converted";
        } else {   // none could be converted: the InfoBar says so
            model_.info_title = "None of the " + std::to_string(total) + " files could be converted";
        }
    }
    taskbar_.set(failed ? Taskbar::State::Error : Taskbar::State::None, 100);
    if (failed && model_.window_active) SetTimer(hwnd_, kWwTaskbarTimer, kWwTaskbarErrorMs, nullptr);
    if (!cancelled) notify_finished();
    queue_.clear();
    running_item_ = -1;
    relayout();
    invalidate();
}

void WwApp::on_finished() {
    if (worker_.joinable()) worker_.join();
    std::optional<convert::Outcome> outcome;
    {
        std::lock_guard hold(lock_);
        outcome = std::move(outcome_);
        outcome_.reset();
    }
    progress_posted_ = false;
    if (!outcome) return;
    const int index = running_item_;
    running_item_ = -1;
    if (index < 0 || static_cast<std::size_t>(index) >= queue_.total()) return;
    batch::Item ended;
    ended.output = outcome->output;
    ended.files = outcome->files;
    ended.message = outcome->message;
    ended.checked = outcome->checked;
    ended.functions = outcome->functions;
    ended.can_recheck = outcome->can_recheck;
    batch::ItemState state = batch::ItemState::Failed;
    switch (outcome->state) {
        case convert::State::Done: state = batch::ItemState::Done; break;
        case convert::State::Unsupported: state = batch::ItemState::CannotConvert; break;
        case convert::State::Cancelled: state = batch::ItemState::Cancelled; break;
        default: break;
    }
    queue_.finish(static_cast<std::size_t>(index), state, std::move(ended));
    board_sync_states();
    const batch::Item& item = queue_.items()[static_cast<std::size_t>(index)];
    if (state == batch::ItemState::Done) remember_item(item);
    if (state != batch::ItemState::Cancelled) {
        notify::Result result;
        result.name = item.name;
        result.outcome = state == batch::ItemState::Done ? notify::Outcome::Done : state == batch::ItemState::CannotConvert ? notify::Outcome::CannotConvert : notify::Outcome::Failed;
        result.files = item.files;
        result.folder = fs::to_text(item.output.filename());
        result.detail = item.message;
        run_results_.push_back(std::move(result));
    }
    if (queue_.next_waiting() >= 0) {   // the next file of the queue
        sync_queue();
        run_next();
        return;
    }
    finish_run();
}


}  // namespace cb::app::window::native
