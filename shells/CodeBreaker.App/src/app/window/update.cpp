// app/window/update.cpp -- a newer CodeBreaker, in the window: asking GitHub once a day (or when a person asks), the box that says what is
// new, and the update itself. Both run on a worker thread; what they have to say reaches the window by Message::Update.
// cb-unity: alone
#include "app/window/app.hpp"

#include "core/version.hpp"

namespace cb::app::window::ui {

namespace {

std::string wu_megabytes(std::uint64_t bytes) { return std::to_string((bytes + (1u << 20) - 1) >> 20) + " MB"; }

}  // namespace

// At the start, and each minute after: once a day the question is asked, and a release found while a conversion ran is shown when it is over.
void WwApp::update_tick() {
    if (update_worker_busy_ || model_.update.open) return;
    if (!update_installed_) update::tidy(update_here_);
    if (update_found_ && update_waits_) {
        update_show();
        return;
    }
    if (update_found_ || !update::time_to_look(update_here_)) return;
    update::remember_looked();
    update_look(false);
}

// Ask GitHub; `asked` by a person, who is told the answer whatever it is.
void WwApp::update_look(bool asked) {
    if (asked) {
        model_.palette_open = false;
        model_.update = {};
        model_.update.open = true;
        model_.update.title = "Looking for a newer version";
        model_.update.message = "Asking GitHub\xE2\x80\xA6";
        model_.update.fraction = -1;
        invalidate();
    }
    update_asked_ = asked;
    if (update_worker_busy_) return;   // (its answer is on the way)
    if (update_worker_.joinable()) update_worker_.join();
    update_worker_busy_ = true;
    update_worker_ = std::thread([this] {
        UpdateNews news;
        try {
            news.release = update::look(update_here_, kVersion);
        } catch (const std::exception& e) {
            news.failure = e.what();
        }
        news.kind = UpdateNews::Kind::Looked;
        update_say(std::move(news));
    });
}

void WwApp::update_say(UpdateNews news) {
    {
        const std::lock_guard<std::mutex> hold(update_lock_);
        update_news_ = std::move(news);
    }
    host_->post(Message::Update);
}

void WwApp::on_update_news() {
    UpdateNews news;
    {
        const std::lock_guard<std::mutex> hold(update_lock_);
        if (!update_news_) return;
        news = std::move(*update_news_);
        update_news_.reset();
    }
    UpdateBox& box = model_.update;
    if (news.kind == UpdateNews::Kind::Progress) {
        if (box.phase != UpdateBox::Phase::Working) return;
        const update::Report& r = news.report;
        box.fraction = r.total == 0 ? 0.0f : static_cast<float>(static_cast<double>(r.done) / static_cast<double>(r.total));
        box.can_stop = r.stage != update::Stage::Installing && !update_cancel_;
        if (update_cancel_) box.message = "Stopping\xE2\x80\xA6";
        else if (r.stage == update::Stage::Downloading) box.message = "Downloading: " + wu_megabytes(r.done) + " of " + wu_megabytes(r.total);
        else box.message = r.stage == update::Stage::Unpacking ? "Unpacking" : "Installing. CodeBreaker restarts when it is done.";
        invalidate();
        return;
    }
    if (update_worker_.joinable()) update_worker_.join();
    update_worker_busy_ = false;
    if (news.kind == UpdateNews::Kind::Looked) {
        if (!box.open && update_asked_) return;   // (the person closed the box meanwhile)
        if (news.release) {
            update_found_ = std::move(news.release);
            update_waits_ = update_asked_ || update_found_->version != update::skipped_version();
            if (update_waits_) update_show();
        } else if (update_asked_) {
            box.phase = UpdateBox::Phase::Message;
            box.title = news.failure.empty() ? "You have the newest version" : "GitHub could not be asked";
            box.message = news.failure.empty() ? "This is CodeBreaker " + std::string(kVersion) + "." : news.failure;
            box.focus = UpdateButton::Close;
        }
    } else if (!news.failure.empty()) {
        update_waits_ = false;
        if (update_cancel_) {
            box = {};
            model_.status_text = "The update was cancelled";
        } else {
            box.phase = UpdateBox::Phase::Failed;
            box.title = "CodeBreaker was not updated";
            box.message = news.failure;
            box.focus = UpdateButton::Close;
        }
    } else {
        update_installed_ = true;
        if (news.installed.kept) {
            box.phase = UpdateBox::Phase::Installed;
            box.title = "CodeBreaker " + update_found_->version + " is installed";
            box.message = "Some of CodeBreaker's own files had been changed on this computer. The new ones took their place; yours are kept in " + fs::to_text(*news.installed.kept);
            box.focus = UpdateButton::Restart;
        } else {
            update_restart();
        }
    }
    invalidate();
}

// The box with what is new. It waits while something runs, or while another list is open.
void WwApp::update_show() {
    if (!update_found_) return;
    if (!update_asked_ && (running_ || run_ != nullptr || model_.board_busy || model_.welcome || model_.palette_open || model_.field_popup >= 0 || model_.language_open || model_.cmp_picker_open)) return;
    update_waits_ = false;
    UpdateBox box;
    box.open = true;
    box.phase = UpdateBox::Phase::Asking;
    box.title = "CodeBreaker " + update_found_->version + " is out";
    box.can_install = !update_found_->url.empty();
    box.subtitle = "You have " + std::string(kVersion) + "." + (box.can_install ? " The update is " + wu_megabytes(update_found_->size) + "."
                   : update_here_.layout == update::Layout::Checkout ? " This one was built from source: update it with Git, or download the new one."
                                                                     : " This one cannot install it by itself: download it once from the page Read more opens.");
    box.notes = update_found_->notes;
    if (box.notes.empty()) box.message = "What is new in it is on the release's page.";
    // (one that comes by itself has no button chosen: an Enter meant for something else installs nothing)
    box.focus = !update_asked_ ? UpdateButton::None : box.can_install ? UpdateButton::Install : UpdateButton::Page;
    model_.update = std::move(box);
    invalidate();
}

void WwApp::update_start() {
    if (!update_found_ || update_worker_busy_) return;
    UpdateBox& box = model_.update;
    if (running_ || run_ != nullptr || model_.board_busy) {
        box.phase = UpdateBox::Phase::Message;
        box.title = "Something is still running";
        box.message = "Wait until it is done, or cancel it. Then choose Check for updates in the command palette (Ctrl+K).";
        box.focus = UpdateButton::Close;
        return;
    }
    box.phase = UpdateBox::Phase::Working;
    box.title = "Updating to " + update_found_->version;
    box.subtitle.clear();
    box.message = "Downloading";
    box.fraction = 0;
    box.can_stop = true;
    box.focus = UpdateButton::Stop;
    if (update_worker_.joinable()) update_worker_.join();
    update_cancel_ = false;
    update_worker_busy_ = true;
    update_worker_ = std::thread([this, release = *update_found_] {
        UpdateNews end;
        end.kind = UpdateNews::Kind::Ended;
        try {
            end.installed = update::install(update_here_, release, [&](const update::Report& r) {
                UpdateNews news;
                news.kind = UpdateNews::Kind::Progress;
                news.report = r;
                update_say(std::move(news));
                return !update_cancel_;
            });
        } catch (const std::exception& e) {
            end.failure = e.what();
        }
        update_say(std::move(end));
    });
}

// The new program takes over: started from the same place, it is the new file.
void WwApp::update_restart() {
    if (!start_window_process({.updated = true})) {
        model_.update = {};
        model_.update.open = true;
        model_.update.phase = UpdateBox::Phase::Message;
        model_.update.title = "The update is installed";
        model_.update.message = "Close CodeBreaker and open it again to use it.";
        model_.update.focus = UpdateButton::Close;
        invalidate();
        return;
    }
    host_->close();
}

void WwApp::update_press(UpdateButton button) {
    UpdateBox& box = model_.update;
    switch (button) {
        case UpdateButton::Install: update_start(); break;
        case UpdateButton::Skip:
            update::remember_skipped(update_found_->version);
            model_.status_text = "You will not be told about " + update_found_->version + " again";
            box = {};
            break;
        case UpdateButton::Later:
        case UpdateButton::Close: box = {}; break;
        case UpdateButton::Page:
            if (update_found_ && update_found_->page.starts_with("https://")) host_->open(update_found_->page);
            break;
        case UpdateButton::Stop:
            update_cancel_ = true;
            box.can_stop = false;
            box.message = "Stopping\xE2\x80\xA6";
            break;
        case UpdateButton::Restart: update_restart(); break;
        case UpdateButton::None: break;
    }
    invalidate();
}

void WwApp::update_key(Key key) {
    UpdateBox& box = model_.update;
    switch (key) {
        case kKeyEscape:
            if (box.phase != UpdateBox::Phase::Working) {
                if (box.phase == UpdateBox::Phase::Installed) update_press(UpdateButton::Restart);
                else box = {};
            } else if (!update_worker_busy_ || box.fraction < 0) {
                box = {};
            }
            break;
        case kKeyEnter:
        case kKeySpace: update_press(box.focus); break;
        case kKeyTab: box.focus = update_next_button(box, box.focus, host_->shift_down()); break;
        case kKeyLeft: box.focus = update_next_button(box, box.focus, false); break;   // (the first button is at the right)
        case kKeyRight: box.focus = update_next_button(box, box.focus, true); break;
        default: break;
    }
    invalidate();
}

void WwApp::update_mouse(float x, float y, bool pressed) {
    const UpdateButton over = update_button_at(compute_update_layout(layout_, model_.update), x, y);
    if (pressed) {
        update_press(over);
    } else if (over != model_.update.hot) {
        model_.update.hot = over;
        invalidate();
    }
}

}  // namespace cb::app::window::ui
