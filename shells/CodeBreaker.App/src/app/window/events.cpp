// app/window/events.cpp -- what the system tells the window: its size, its place in front, the theme, the timers and the workers' messages.
// cb-unity: alone
#include "app/window/app.hpp"

namespace cb::app::window::ui {

// What of the window is at a place: its title bar's parts are the system's to act on.
Zone WwApp::zone_at(float x, float y) const {
    if (layout_.caption_close.contains(x, y)) return Zone::Close;
    if (layout_.caption_maximize.contains(x, y)) return Zone::Maximize;
    if (layout_.caption_minimize.contains(x, y)) return Zone::Minimize;
    if (layout_.app_icon.contains(x, y)) return Zone::Icon;
    return y < kTitleBarHeight ? Zone::Caption : Zone::Page;
}

void WwApp::resized(bool maximized) {
    model_.maximized = maximized;
    relayout();
    invalidate();
}

void WwApp::on_message(Message message) {
    switch (message) {
        case Message::Progress: on_progress(); break;
        case Message::Finished: on_finished(); break;
        case Message::BoardProgress: on_board_progress(); break;
        case Message::BoardDone: on_board_done(); break;
        case Message::BoardLeaders: on_leaders_done(); break;
        case Message::Update: on_update_news(); break;
    }
}

void WwApp::activated(bool active) {
    model_.window_active = active;
    if (model_.window_active) {   // looked at again: a failure on the taskbar button has been seen, and folders may have moved since
        if (taskbar_ == TaskbarState::Error) show_on_taskbar(TaskbarState::None);
        if (!running_) refresh_recent();
    }
    if (!model_.window_active) model_.language_open = false;
    invalidate();
}

// The theme or the accent colour changed: follow it live.
void WwApp::appearance_changed() {
    apply_theme();
    invalidate();
}

void WwApp::closing() {
    if (running_) cancel_ = true;
    board_cancel_ = true;
}

void WwApp::tick_flow() {
    const auto now = std::chrono::steady_clock::now();
    model_.board_flow_time = std::fmod(model_.board_flow_time + std::chrono::duration<double>(now - flow_tick_).count(), 3600.0);
    flow_tick_ = now;
    if (!host_->minimized()) invalidate();
}

void WwApp::tick_scores() {
    if (model_.page == Page::Board && !host_->minimized() && board_refresh_scores(model_)) {
        relayout();
        invalidate();
    }
}

void WwApp::tick_clock() {
    if (model_.view != View::Working) {
        host_->stop_timer(kWwClockTimer);
        return;
    }
    std::string now = elapsed_clock(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - run_started_));
    if (now != model_.elapsed) {
        model_.elapsed = std::move(now);
        if (!host_->minimized()) invalidate();
    }
}

void WwApp::on_timer(int id) {
    switch (id) {
        case kWwRunTimer: poll_tool(); break;
        case kWwStreamTimer: stream_frame(); break;
        case kWwFadeTimer: fade_frame(); break;
        case kWwTaskbarTimer:   // a failure has been on the taskbar button long enough for a window that is in front
            host_->stop_timer(kWwTaskbarTimer);
            if (taskbar_ == TaskbarState::Error) show_on_taskbar(TaskbarState::None);
            break;
        case kWwFlowTimer: tick_flow(); break;
        case kWwScoresTimer: tick_scores(); break;
        case kWwClockTimer: tick_clock(); break;   // the run's clock moves on a second
        case kWwMinuteTimer:   // "2 minutes ago" moves on
            if (model_.page == Page::Convert && model_.view == View::Idle && !model_.recent.empty()) refresh_recent();
            update_tick();
            break;
        default: break;
    }
}

}  // namespace cb::app::window::ui
