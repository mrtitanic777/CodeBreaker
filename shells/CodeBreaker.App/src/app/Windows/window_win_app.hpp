// app/Windows/window_win_app.hpp -- the CodeBreaker window's application class and the things its files share (Windows).
//
// WwApp is the window: its members are written in the files named for what they do -- window_win_app.cpp (the window, its theme, layout and paint, the
// language list), window_win_pages.cpp (the rail, the Tools and Settings pages, the text boxes), window_win_board.cpp (the Board page),
// window_win_activate.cpp (what a click on a page's control does), window_win_run.cpp (a conversion: the queue, its progress and its end),
// window_win_preview.cpp (Recent, the preview, the Source card's tabs), window_win_input.cpp (the command palette and the Convert page's keys),
// window_win_messages.cpp, window_win_mouse.cpp and window_win_keys.cpp (the messages the system sends it), and window_win.cpp (the window drawn
// into a PNG, `codebreaker app --screenshot`). window_win_models.cpp makes the models of the Tools and Settings pages; window_win_entry.cpp is
// `codebreaker app`; window_win_board_cli.cpp the Board's command line.
//
// A top-level window with its own 48 px title bar (WM_NCCALCSIZE takes the system caption away; WM_NCHITTEST gives the system back the caption, the
// caption buttons -- so the snap layouts flyout and the system menu work -- and the resize borders), the Mica backdrop on Windows 11 (a solid colour
// elsewhere), the system theme and accent colour followed live, per-monitor DPI. Everything inside is drawn by window_render_win.cpp. What an older
// Windows does not have, down to XP, window_system_win.cpp and window_canvas_gdiplus.cpp stand in for.
//
// The conversion runs on a worker thread; its progress reaches the window by messages (WM_APP + n), so the window never blocks.
#pragma once
#include <windows.h>
#include <windowsx.h>

#include <objbase.h>
#include <ole2.h>
#include <shellapi.h>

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
#include "app/Windows/window_render_win.hpp"
#include "app/Windows/window_shell_win.hpp"
#include "app/Windows/window_system_win.hpp"
#include "base/config.hpp"
#include "base/corpus.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/process.hpp"
#include "formats/media.hpp"
#include "core/text.hpp"
#include "core/version.hpp"

namespace cb::app::window {

// The window (or the picture of it) could not be made on this computer: the same number a mistake in the command line gets.
constexpr int kWwExitCannotStart = kExitUsage;

namespace native {

namespace stdfs = std::filesystem;

// DWM attributes newer than some SDKs' headers.
constexpr DWORD kWwUseImmersiveDarkMode = 20;
constexpr DWORD kWwWindowCornerPreference = 33;
constexpr DWORD kWwSystemBackdropType = 38;
constexpr int kWwRound = 2;
constexpr int kWwMainWindowBackdrop = 2;   // DWMSBT_MAINWINDOW: Mica
constexpr DWORD kWwCaptionColor = 35;      // DWMWA_CAPTION_COLOR
constexpr DWORD kWwColorNone = 0xFFFFFFFE;    // DWMWA_COLOR_NONE: no colour, the backdrop shows

constexpr UINT kWmProgress = WM_APP + 1;   // the worker has progress to show
constexpr UINT_PTR kWwRunTimer = 1;       // while a tool runs: its output is read into the page
constexpr UINT_PTR kWwStreamTimer = 2;    // while a conversion runs: the character stream types on (about 30 frames a second)
constexpr UINT kWwStreamFrameMs = 33;
constexpr std::size_t kWwStreamRows = 40;  // the most lines of the stream the drop area can show
constexpr UINT_PTR kWwFadeTimer = 3;      // while the welcome shows or a card changes: about 60 frames a second
constexpr UINT kWwFadeFrameMs = 16;
// the welcome: its words fade in, stay, fade out, then the page fades in (seconds from the window opening)
constexpr double kWwWelcomeIn = 0.6, kWwWelcomeHold = 1.5, kWwWelcomeOut = 2.0, kWwWelcomeEnd = 2.4;
// a card change: the old card fades out, then the new one fades in (seconds)
constexpr double kWwCardOut = 0.2, kWwCardIn = 0.3;

// 0..1 with a gentle start and end.
inline float ww_ease(double t) {
    const double x = std::clamp(t, 0.0, 1.0);
    return static_cast<float>(x * x * (3 - 2 * x));
}

constexpr UINT kWmFinished = WM_APP + 2;   // the worker is done: its outcome is ready
constexpr UINT kWmToast = WM_APP + 3;      // a button or click on the notification: wParam 1 open the folder, 2 show the window
constexpr UINT kWmTray = WM_APP + 4;       // the balloon's callbacks (where there is no toast)
constexpr UINT kWmBoardProgress = WM_APP + 5;   // the board's extraction has progress to show
constexpr UINT kWmBoardDone = WM_APP + 6;       // the board's extraction or load has ended
constexpr UINT kWmBoardLeaders = WM_APP + 7;    // the whole OS's closest functions have been read
constexpr UINT kWmUpdate = WM_APP + 8;          // the update's worker has something to say
constexpr UINT_PTR kWwTaskbarTimer = 4;    // a failure shown on the taskbar button while the window is in front: cleared after a few seconds
constexpr UINT kWwTaskbarErrorMs = 4000;
constexpr UINT_PTR kWwMinuteTimer = 5;     // the Recent list's "when" words are made new
constexpr UINT kWwMinuteMs = 30000;
constexpr UINT_PTR kWwScoresTimer = 17;    // the Board looks for new rows in its score table
constexpr UINT kWwScoresMs = 5000;
constexpr UINT_PTR kWwClockTimer = 18;     // while a conversion runs: its running clock ticks (once a second, animations on or off)
constexpr UINT kWwClockMs = 1000;
constexpr UINT_PTR kWwFlowTimer = 6;       // while Flow, Trace or Library shows: the projected-call dots move
constexpr UINT kWwFlowFrameMs = 33;
constexpr wchar_t kWwClass[] = L"CodeBreakerWindow";


// ---- what the system says (window_win_app.cpp) -------------------------------------------------------------------------------------

// Windows' "Animation effects" (Settings > Accessibility > Visual effects): when off, nothing in the window moves on its own.
bool ww_animations_on();
bool ww_system_dark();
// The accent colour for the theme (0 when the palette cannot be read).
std::uint32_t ww_accent(bool dark);

inline float ww_dip(int pixels, UINT dpi) { return static_cast<float>(pixels) * 96.0f / static_cast<float>(dpi); }

// ---- the Tools and Settings models (window_win_models.cpp)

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
// A file or folder the person chooses ("" when they cancel).
std::string ww_choose_path(HWND owner, bool folder);
// A UTF-8 string one character before / after byte `at`.
std::size_t ww_prev_char(const std::string& s, std::size_t at);
std::size_t ww_next_char(const std::string& s, std::size_t at);

// ---- the drop target -------------------------------------------------------------------------------------------------------------------

class WwApp;
class WwDropTarget final : public IDropTarget {
public:
    explicit WwDropTarget(WwApp* app) : app_(app) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == IID_IUnknown || id == IID_IDropTarget) {
            *out = static_cast<IDropTarget*>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }   // (one per process: not counted)
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragLeave() override;
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override;

private:
    WwApp* app_;
    bool acceptable_ = false;
};

class WwApp {
public:
    WwApp() : painter_(), drop_(this) {}

    int run();
    void open_at_start(const stdfs::path& file) { initial_file_ = file; }

    // the drop target's calls
    void drag_changed(bool over);
    // (not while the folder is being dragged out of this window, nor once Cancel was pressed)
    bool can_take_files() const { return !drag_out_active_ && !model_.update.open && !(running_ && cancel_); }
    // Files to convert: they start a run, or join the queue of the run under way.
    void add_files(const std::vector<stdfs::path>& files);
    bool drop_on_tool(const std::vector<stdfs::path>& files);
    bool drop_on_board(const std::vector<stdfs::path>& files);
    void say_updated() { model_.status_text = "CodeBreaker " + std::string(kVersion) + " is installed"; }
    void open_board_at_start(const stdfs::path& image) { initial_board_ = image; }

private:
    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    // the messages (window_win_messages.cpp, window_win_mouse.cpp, window_win_keys.cpp); an std::optional answer is none where the system's own handling goes on
    LRESULT on_create();
    LRESULT on_nc_calc_size(WPARAM wp, LPARAM lp);
    LRESULT on_nc_hit_test(WPARAM wp, LPARAM lp);
    LRESULT on_nc_mouse_move(WPARAM wp, LPARAM lp);
    LRESULT on_nc_mouse_leave();
    std::optional<LRESULT> on_nc_left_down(WPARAM wp);
    std::optional<LRESULT> on_nc_right_up(WPARAM wp, LPARAM lp);
    std::optional<LRESULT> on_nc_left_up(WPARAM wp);
    LRESULT on_size(WPARAM wp);
    LRESULT on_dpi_changed(WPARAM wp, LPARAM lp);
    LRESULT on_get_min_max_info(LPARAM lp);
    void on_activate(WPARAM wp);
    void on_setting_change(LPARAM lp);
    void on_close();
    LRESULT on_destroy();
    std::optional<LRESULT> on_timer(WPARAM wp);
    void tick_flow();
    void tick_scores();
    void tick_clock();
    LRESULT on_mouse_move(WPARAM wp, LPARAM lp);
    std::optional<LRESULT> mouse_move_drags(WPARAM wp, LPARAM lp, float mx, float my);
    void mouse_move_palette(float mx, float my);
    void mouse_move_lists(float mx, float my);
    void mouse_move_board(const PageHit& h, float mx, float my);
    LRESULT on_mouse_leave();
    LRESULT on_mouse_wheel(WPARAM wp, LPARAM lp);
    LRESULT on_left_down(LPARAM lp);
    // ---- a newer CodeBreaker (window_win_update.cpp)
    struct UpdateNews {
        enum class Kind { Looked, Progress, Ended } kind = Kind::Looked;
        std::optional<update::Release> release;
        update::Report report;
        update::Installed installed;
        std::string failure;
    };
    void update_tick();
    void update_look(bool asked);
    void update_say(HWND window, UpdateNews news);
    void on_update_news();
    void update_show();
    void update_start();
    void update_restart();
    void update_press(UpdateButton button);
    void update_key(WPARAM key);
    void update_mouse(float x, float y, bool pressed);

    bool left_down_overlay(float mx, float my);
    bool left_down_board_panels(const PageHit& h, float mx, float my);
    void left_down_focus(const PageHit& h);
    void left_down_press(const PageHit& h, LPARAM lp);
    LRESULT on_left_up(LPARAM lp);
    LRESULT on_capture_changed();
    std::optional<LRESULT> on_x_button_up(WPARAM wp);
    std::optional<LRESULT> on_sys_key_down(WPARAM wp);
    std::optional<LRESULT> on_char(WPARAM wp);
    std::optional<LRESULT> on_key_down(WPARAM wp, LPARAM lp);
    bool key_global(WPARAM wp, bool ctrl);
    std::optional<LRESULT> key_on_page(WPARAM wp, LPARAM lp, bool ctrl);
    bool key_tool_row(WPARAM wp);
    std::optional<LRESULT> key_on_convert(WPARAM wp, LPARAM lp, bool ctrl);
    bool create_window();
    void apply_theme();
    void relayout();
    void invalidate() { InvalidateRect(hwnd_, nullptr, FALSE); }
    void paint();
    void make_canvas();
    Control control_at(LPARAM client_lparam) const;
    PageHit hit_at(float x, float y) const;
    PageHit hit_at(LPARAM client_lparam) const;
    Control control_at_screen(POINT screen) const;
    void set_hot(Control c, int index = -1);
    void activate(Control c);
    void activate_page(Control c, int index);
    void move_focus(bool backwards);
    void browse();
    void open_output();
    void show_system_menu(POINT screen);
    void copy_output_path();
    void set_language_list(const std::vector<translate::capability::Target>& targets);
    void open_language_list(bool open);
    void choose_language(int index);
    void language_key(WPARAM key, bool alt);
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
    bool edit_key(WPARAM key, bool ctrl);
    void select_tool(int tool);
    void run_tool();
    void stop_tool();
    void poll_tool();
    void browse_field(int index, bool folder_wanted = false);
    void set_tool_input(int field, const std::string& path);
    void open_result();
    const std::vector<std::string>& work_modules();
    std::vector<LanguageItem> field_popup_items() const;
    LanguageList field_popup_list() const;
    void open_field_popup(int index);
    void choose_in_popup(int item);
    void popup_key(WPARAM key);
    bool popup_is_search() const {   // the open list is a module field's matches (typing goes on into the field)
        return model_.page == Page::Tools && model_.field_popup >= 0 && static_cast<std::size_t>(model_.field_popup) < model_.tool_fields.size() &&
               model_.tool_fields[static_cast<std::size_t>(model_.field_popup)].kind == 6;
    }
    void scroll_page(float x, float y, int lines);
    void cancel_conversion();
    // the queue, Recent, the preview, the drag, the notification (window_convert.hpp, recent.hpp, batch_queue.hpp, window_shell_win.hpp)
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
    bool convert_key(WPARAM key, bool ctrl);
    void scroll_preview_to(float first_line);
    void copy_preview_text();
    // the Source card's tabs and the command palette
    void load_functions(const stdfs::path& folder, const std::vector<convert::FunctionRecord>& recorded, const stdfs::path& input, bool can_recheck);
    void set_source_tab(SourceTab tab);
    void open_compare(int index);
    void close_compare();
    void compare_click(int side, int line);
    void open_picker(bool open);
    void picker_key(WPARAM key);
    void cycle_filter();
    bool source_key(WPARAM key);
    bool scroll_source(float x, float y, int lines);
    void palette_refresh();
    void open_palette();
    void close_palette();
    void palette_run(int pick);
    void palette_key(WPARAM key);
    void begin_drag_out();
    void update_taskbar();
    void notify_finished();
    void on_toast(WPARAM action);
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

    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    Painter painter_;
    std::unique_ptr<Canvas> canvas_;   // (after the painter, whose graphics it is drawn with)
    Model model_;
    Layout layout_;
    Appearance look_;
    bool tracking_ = false;
    bool backdrop_ = false;
    bool own_frame_ = false;   // Windows draws no frame around the window (window_win_messages.cpp)
    WwDropTarget drop_;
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
    wchar_t pending_high_ = 0;                       // the first half of a surrogate pair typed, waiting for its second
    settings::Theme theme_ = settings::Theme::System;
    config::Config settings_config_ = config::Config::load(config::current().checkout_root());

    // the queue of files (one file is a queue of one), Recent, the preview's files, the drag out, the taskbar and the notification
    batch::Queue queue_;
    int running_item_ = -1;                          // the queue's item the worker is on
    std::vector<recent::Entry> recent_;
    std::vector<preview::FileEntry> preview_entries_;
    std::vector<notify::Result> run_results_;        // how each file of this run ended (the notification says it)
    bool drag_pending_ = false, drag_out_active_ = false;
    POINT drag_origin_{};
    Taskbar taskbar_;
    std::unique_ptr<Notifier> notifier_;
    UINT taskbar_message_ = 0;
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
    POINT board_press_at_{};
    bool board_tried_last_ = false;
    std::wstring board_title_ = L"CodeBreaker";
    bool flow_timer_on_ = false;
    std::chrono::steady_clock::time_point flow_tick_{};
    friend class WwDropTarget;
};

stdfs::path ww_boards_root();

inline WwApp* ww_app(HWND hwnd) { return reinterpret_cast<WwApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)); }

// ---- screenshots (window_win.cpp) and the Board's command line (window_win_board_cli.cpp) ------------------------------------------------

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
// A copy of this program that has no console, running the window.
bool ww_start_detached_copy(const std::string& file, const std::string& board, bool updated = false);

}  // namespace native

}  // namespace cb::app::window
