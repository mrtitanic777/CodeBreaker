// app/window/app.hpp -- the CodeBreaker window's application class and the things its files share.
//
// WwApp is the window on every system: its members are written in the files named for what they do -- app.cpp (its start and end, the theme, the
// focus, the Language list), pages.cpp (the rail, the Tools and Settings pages, the text boxes), board.cpp (the Board page), activate.cpp (what a
// click on a page's control does), run.cpp (a conversion: the queue, its progress and its end), preview.cpp (Recent, the preview, the Source card's
// tabs), input.cpp (the command palette and the Convert page's keys), events.cpp, mouse.cpp and keys.cpp (what the system tells it), and
// pictures.cpp (the window drawn into a PNG, `codebreaker app --screenshot`). models.cpp makes the models of the Tools and Settings pages;
// entry.cpp is `codebreaker app`; board_cli.cpp the Board's command line. painter.cpp draws it all.
//
// The frame it lives in is a Host (host.hpp): app/Windows/window_host_win.cpp on Windows, app/Posix/window_host_x11.cpp on Linux.
//
// The conversion runs on a worker thread; its progress reaches the window by messages (Host::post), so the window never blocks.
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>

#include "app/batch_queue.hpp"
#include "app/board.hpp"
#include "app/board_index.hpp"
#include "app/board_signals.hpp"
#include "app/board_trace.hpp"
#include "app/convert.hpp"
#include "app/notify.hpp"
#include "app/recent.hpp"
#include "app/settings_edit.hpp"
#include "app/source_preview.hpp"
#include "app/tools.hpp"
#include "app/tools_run.hpp"
#include "app/update.hpp"
#include "app/window_update.hpp"
#include "app/window_board.hpp"
#include "app/window_pages.hpp"
#include "app/window.hpp"
#include "app/window_convert.hpp"
#include "app/window_functions.hpp"
#include "app/function_source.hpp"
#include "app/palette.hpp"
#include "app/window_layout.hpp"
#include "app/window/painter.hpp"
#include "app/window/host.hpp"
#include "base/config.hpp"
#include "base/corpus.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "formats/media.hpp"
#include "core/text.hpp"
#include "core/version.hpp"

namespace cb::app::window {

// The window (or the picture of it) could not be made on this computer: the same number a mistake in the command line gets.
constexpr int kWwExitCannotStart = kExitUsage;

namespace ui {

namespace stdfs = std::filesystem;

constexpr int kWwRunTimer = 1;       // while a tool runs: its output is read into the page
constexpr int kWwStreamTimer = 2;    // while a conversion runs: the character stream types on (about 30 frames a second)
constexpr int kWwStreamFrameMs = 33;
constexpr std::size_t kWwStreamRows = 40;  // the most lines of the stream the drop area can show
constexpr int kWwFadeTimer = 3;      // while the welcome shows or a card changes: about 60 frames a second
constexpr int kWwFadeFrameMs = 16;
// the welcome: its words fade in, stay, fade out, then the page fades in (seconds from the window opening)
constexpr double kWwWelcomeIn = 0.6, kWwWelcomeHold = 1.5, kWwWelcomeOut = 2.0, kWwWelcomeEnd = 2.4;
// a card change: the old card fades out, then the new one fades in (seconds)
constexpr double kWwCardOut = 0.2, kWwCardIn = 0.3;

// 0..1 with a gentle start and end.
inline float ww_ease(double t) {
    const double x = std::clamp(t, 0.0, 1.0);
    return static_cast<float>(x * x * (3 - 2 * x));
}

constexpr int kWwTaskbarTimer = 4;    // a failure shown on the taskbar button while the window is in front: cleared after a few seconds
constexpr int kWwTaskbarErrorMs = 4000;
constexpr int kWwMinuteTimer = 5;     // the Recent list's "when" words are made new
constexpr int kWwMinuteMs = 30000;
constexpr int kWwScoresTimer = 17;    // the Board looks for new rows in its score table
constexpr int kWwScoresMs = 5000;
constexpr int kWwClockTimer = 18;     // while a conversion runs: its running clock ticks (once a second, animations on or off)
constexpr int kWwClockMs = 1000;
constexpr int kWwFlowTimer = 6;       // while Flow, Trace or Library shows: the projected-call dots move
constexpr int kWwFlowFrameMs = 33;

// The parts of the window as the system sees them: it moves the window by its caption, and knows its buttons.
enum class Zone : std::uint8_t { Page, Caption, Icon, Minimize, Maximize, Close };

// ---- the Tools and Settings models (models.cpp)

// The Language list of the window from what the translator says it can write.
std::vector<LanguageItem> ww_items(const std::vector<translate::capability::Target>& targets);
// The index of the language `id` in `items`; the first supported one when it is not there.
int ww_index_of(const std::vector<LanguageItem>& items, const std::string& id);
inline int ww_tool_index(const tools::Tool* t) { return static_cast<int>(t - tools::all().data()); }
// The list as shown: every group that has a tool matching the search, its heading, then the tools (their indexes in tools::all()).
void ww_fill_tool_rows(Model& m);
// The selected tool's title, sentence and form, with the values entered so far.
void ww_load_tool(Model& m, int tool, const tools::Values& values);
// The key the Settings page's "Show developer tools" row is known by (a preference of this window, kept per user beside the theme: no settings.json key).
constexpr std::string_view kWwDeveloperKey = "#developer_tools";
constexpr std::string_view kWwUpdateKey = "#update_check";

// The Settings page from the settings: the main view is Theme, the output folder and Keep the computer responsive, and what this computer can
// convert; Advanced (m.settings_advanced) is the tools attached to this computer by group, then Performance, Folders and Developer.
void ww_fill_settings(Model& m, const std::vector<settings::Row>& rows, settings::Theme theme, const std::vector<settings::ToolCard>& cards = {},
                      const std::vector<config::tools::Tool>& catalog = {});
// A UTF-8 string one character before / after byte `at`.
std::size_t ww_prev_char(const std::string& s, std::size_t at);
std::size_t ww_next_char(const std::string& s, std::size_t at);

class WwApp {
public:
    explicit WwApp(Host& host) : host_(&host) {}

    // ---- the window's life, in this order: prepare, created (the frame exists), before_shown, shown, closing, finish (the frame is gone)
    bool prepare();
    void created();
    void before_shown();
    void shown();
    void closing();
    void finish();
    void open_at_start(const stdfs::path& file) { initial_file_ = file; }
    Painter& painter() { return painter_; }
    void paint(Canvas& canvas);

    // ---- what the system tells it (events.cpp, mouse.cpp, keys.cpp)
    Zone zone_at(float x, float y) const;
    void resized(bool maximized);
    void activated(bool active);
    void appearance_changed();
    void on_timer(int id);
    void on_message(Message message);
    void on_notification(bool open_folder);
    void mouse_moved(float x, float y, bool button_down);
    void mouse_left();
    void wheel(float x, float y, int notches);
    void left_down(float x, float y);
    void left_up(float x, float y);
    void capture_lost();
    void caption_hover(Control button) { set_hot(button); }
    void caption_down(Control button);
    bool step_back();
    bool key_down(Key key, bool ctrl, bool alt, bool repeated);
    void typed(const std::string& utf8);
    void drag_changed(bool over);
    void dropped(const std::vector<stdfs::path>& files);
    // (not while the folder is being dragged out of this window, nor once Cancel was pressed)
    bool can_take_files() const { return !drag_out_active_ && !model_.update.open && !(running_ && cancel_); }
    // Files to convert: they start a run, or join the queue of the run under way.
    void add_files(const std::vector<stdfs::path>& files);
    bool drop_on_tool(const std::vector<stdfs::path>& files);
    bool drop_on_board(const std::vector<stdfs::path>& files);
    void say_updated() { model_.status_text = "CodeBreaker " + std::string(kVersion) + " is installed"; }
    void open_board_at_start(const stdfs::path& image) { initial_board_ = image; }

private:
    void tick_flow();
    void tick_scores();
    void tick_clock();
    bool mouse_move_drags(float mx, float my, bool button_down);
    bool dragged_from(PointF start, float mx, float my) const;
    void mouse_move_palette(float mx, float my);
    void mouse_move_lists(float mx, float my);
    void mouse_move_board(const PageHit& h, float mx, float my);
    // ---- a newer CodeBreaker (update.cpp)
    struct UpdateNews {
        enum class Kind { Looked, Progress, Ended } kind = Kind::Looked;
        std::optional<update::Release> release;
        update::Report report;
        update::Installed installed;
        std::string failure;
    };
    void update_tick();
    void update_look(bool asked);
    void update_say(UpdateNews news);
    void on_update_news();
    void update_show();
    void update_start();
    void update_restart();
    void update_press(UpdateButton button);
    void update_key(Key key);
    void update_mouse(float x, float y, bool pressed);

    bool left_down_overlay(float mx, float my);
    bool left_down_board_panels(const PageHit& h, float mx, float my);
    void left_down_focus(const PageHit& h);
    void left_down_press(const PageHit& h, float mx, float my);
    bool key_with_alt(Key key);
    bool key_global(Key key, bool ctrl);
    bool key_on_page(Key key, bool repeated, bool ctrl);
    bool key_tool_row(Key key);
    bool key_on_convert(Key key, bool repeated, bool ctrl);
    void apply_theme();
    void relayout();
    void invalidate() { host_->invalidate(); }
    PageHit hit_at(float x, float y) const;
    void set_hot(Control c, int index = -1);
    void activate(Control c);
    void activate_page(Control c, int index);
    void move_focus(bool backwards);
    void browse();
    void open_output();
    void copy_output_path();
    void set_language_list(const std::vector<translate::capability::Target>& targets);
    void open_language_list(bool open);
    void choose_language(int index);
    void language_key(Key key, bool alt);
    LanguageList language_list() const { return language_list_layout(layout_, model_.languages); }
    // the rail and the other pages
    void set_page(Page page);
    std::string* edit_target();
    void set_focus(Control c, int index);
    void edited();
    void commit_setting(int field);
    void fill_settings(bool keep_scroll = false);
    void open_advanced(bool open);
    void locate_tool(int index);
    void attach_tool(const ToolTileItem& tile);
    void blur();
    void insert_text(const std::string& utf8);
    bool edit_key(Key key, bool ctrl);
    void select_tool(int tool);
    void run_tool();
    void stop_tool();
    void poll_tool();
    std::string choose_path(bool folder);
    void browse_field(int index, bool folder_wanted = false);
    void set_tool_input(int field, const std::string& path);
    void open_result();
    const std::vector<std::string>& work_modules();
    std::vector<LanguageItem> field_popup_items() const;
    LanguageList field_popup_list() const;
    void open_field_popup(int index);
    void choose_in_popup(int item);
    void popup_key(Key key);
    bool popup_is_search() const {   // the open list is a module field's matches (typing goes on into the field)
        return model_.page == Page::Tools && model_.field_popup >= 0 && static_cast<std::size_t>(model_.field_popup) < model_.tool_fields.size() &&
               model_.tool_fields[static_cast<std::size_t>(model_.field_popup)].kind == 6;
    }
    void scroll_page(float x, float y, int lines);
    void cancel_conversion();
    // the queue, Recent, the preview, the drag, the notification (window_convert.hpp, recent.hpp, batch_queue.hpp, host.hpp)
    void begin_run();
    void back_to_program();
    void run_next();
    void sync_queue();
    void finish_run();
    void present_item(const batch::Item& item, const std::string& stage, const std::string& detail, const std::vector<std::string>& stream);
    void refresh_recent();
    void remember_item(const batch::Item& item);
    void open_recent(int index);
    void remove_recent(int index);
    void load_preview_folder(const stdfs::path& folder, const std::string& main_stem);
    void select_preview(int index);
    bool scroll_convert(float x, float y, int lines, bool horizontal);
    bool convert_key(Key key, bool ctrl);
    void scroll_preview_to(float first_line);
    void copy_preview_text();
    // the Source card's tabs and the command palette
    void load_functions(const stdfs::path& folder, const std::vector<convert::FunctionRecord>& recorded, const stdfs::path& input, bool can_recheck);
    void set_source_tab(SourceTab tab);
    void open_compare(int index);
    void close_compare();
    void compare_click(int side, int line);
    void open_picker(bool open);
    void picker_key(Key key);
    void cycle_filter();
    bool source_key(Key key);
    bool scroll_source(float x, float y, int lines);
    void palette_refresh();
    void open_palette();
    void open_licenses();
    void close_palette();
    void palette_run(int pick);
    void palette_key(Key key);
    void begin_drag_out();
    void update_taskbar();
    void notify_finished();
    void show_on_taskbar(TaskbarState state, int percent = 0);
    LanguageItem language_for(const stdfs::path& file) const;
    void on_progress();
    void stream_frame();
    void begin_card_fade(View from);
    void start_welcome();
    void skip_welcome();
    void fade_frame();
    void on_finished();
    void reset_to_idle(const std::string& status);
    // the Board page
    void browse_board();
    void open_board(const stdfs::path& image, const stdfs::path& kept);
    void on_board_progress();
    void on_board_done();
    void refresh_board();
    void board_convert(int index);
    void board_open_card(int index);
    void board_sync_states();
    void start_leaders();
    void on_leaders_done();
    void board_release(float x, float y);
    void sync_board_title();
    void sync_flow_timer();

    Host* host_;
    bool created_ = false;
    Painter painter_;
    Model model_;
    Layout layout_;
    Appearance look_;
    stdfs::path initial_file_;   // a file named on the command line: converted as soon as the window is up

    // the Tools and Settings pages
    std::map<int, tools::Values> tool_values_;       // what has been entered, per tool
    std::unique_ptr<tools::Run> run_;                // the tool running now (one at a time)
    int last_run_tool_ = -1;                         // the tool whose run the output belongs to
    std::string last_output_, last_note_, last_result_, last_elapsed_;
    std::chrono::steady_clock::time_point tool_started_{};
    std::optional<std::vector<std::string>> modules_;   // the work folder's modules (read the first time a module tool needs them)
    bool last_done_ = false;
    int last_percent_ = -1;
    float phase_ = 0;
    settings::Theme theme_ = settings::Theme::System;
    config::Config settings_config_ = config::Config::load(config::current().checkout_root());

    // the queue of files (one file is a queue of one), Recent, the preview's files, the drag out, the taskbar and the notification
    batch::Queue queue_;
    int running_item_ = -1;                          // the queue's item the worker is on
    std::vector<recent::Entry> recent_;
    std::vector<preview::FileEntry> preview_entries_;
    std::vector<notify::Result> run_results_;        // how each file of this run ended (the notification says it)
    bool drag_pending_ = false, drag_out_active_ = false;
    PointF drag_origin_;
    TaskbarState taskbar_ = TaskbarState::None;
    std::string run_language_name_;                  // the language the run writes (empty: Original)

    // the conversion
    std::thread worker_;
    std::atomic<bool> cancel_{false};
    std::mutex lock_;
    std::optional<convert::Progress> latest_;
    std::vector<std::string> stream_waiting_;        // lines from the worker not yet handed to the stream (under lock_: latest_ keeps only the newest report)
    CharStream stream_;                              // the character stream (UI thread)
    std::chrono::steady_clock::time_point stream_tick_{};
    std::chrono::steady_clock::time_point run_started_{};   // when the current run began: the running clock counts from here
    std::uint32_t stream_frames_ = 0;
    std::chrono::steady_clock::time_point fade_start_{}, welcome_start_{};   // the fades (fade_frame)
    bool card_fading_ = false;
    std::optional<convert::Outcome> outcome_;
    std::atomic<bool> progress_posted_{false};
    std::atomic<bool> running_{false};

    // the Board page: the thread that extracts or loads, what it hands over (under board_lock_), and each card by its file
    stdfs::path initial_board_;
    std::thread board_worker_;
    std::atomic<bool> board_cancel_{false}, board_posted_{false};
    std::mutex board_lock_;
    std::optional<board::ScanProgress> board_latest_;
    std::optional<board::Board> board_result_;
    std::optional<board::Index> board_result_index_;
    std::optional<board::Signals> board_result_signals_;
    update::Installation update_here_;
    std::thread update_worker_;        // asks GitHub, or makes the update
    bool update_worker_busy_ = false;
    std::atomic<bool> update_cancel_{false};
    std::mutex update_lock_;
    std::optional<UpdateNews> update_news_;             // (under update_lock_) the last thing it said
    std::optional<update::Release> update_found_;
    bool update_asked_ = false;        // a person asked: the answer is shown whatever it is
    bool update_waits_ = false;        // update_found_ is still to be shown
    bool update_installed_ = false;    // this process is the old version now
    std::thread leaders_worker_;       // reads every program's results, at low priority
    std::atomic<bool> leaders_cancel_{false};
    std::optional<board::CLeaders> leaders_result_;     // (under board_lock_)
    stdfs::path leaders_root_;
    std::string board_failure_;
    std::unordered_map<std::string, std::uint32_t> board_paths_;
    int board_press_card_ = -1;
    PointF board_press_at_;
    bool board_tried_last_ = false;
    std::string board_title_ = "CodeBreaker";
    bool flow_timer_on_ = false;
    std::chrono::steady_clock::time_point flow_tick_{};
};

stdfs::path ww_boards_root();

// ---- screenshots (pictures.cpp) and the Board's command line (board_cli.cpp) ------------------------------------------------

struct WwShot {
    std::string board_focus;   // the Flow and Trace states centre on this file
    std::string board_width;   // and size their channels by "files", "links" or "calls"
    std::string path, state = "idle", theme, board_root;   // board_root: the Board states draw this kept board instead of the sample
    float width = kDefaultWidth, height = kDefaultHeight, scale = 1.0f;
};

int ww_screenshot(const WwShot& shot);
int ww_board_scan(const stdfs::path& image, const std::string& out_folder);
int ww_board_convert_one(const std::string& file, const std::string& board_folder);
int ww_board_batch(std::size_t count, const std::string& board_folder, std::size_t jobs);
int ww_board_trace(const std::string& trace, const std::string& disk, const std::string& board_folder);

}  // namespace ui

}  // namespace cb::app::window
