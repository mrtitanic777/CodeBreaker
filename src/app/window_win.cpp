// app/window_win.cpp -- the CodeBreaker window (Windows) drawn into a PNG: `codebreaker app --screenshot OUT.png --state NAME`.
//
// The Win32 shell around the drawing of window_render_win.cpp is the application class of window_win_app.hpp, in the files it names. The states here are
// what the window shows in each of them (the Model of each, with the sample board a screenshot draws), made without the system's own window.
// cb-unity: alone
#ifdef _WIN32
#include "app/window_win_app.hpp"

namespace cb::app::window::native {

namespace {

// The sample the Board states draw: six thousand made-up cards (the screenshot shows no one's own files), some converted, one failed.
std::shared_ptr<board::Board> ww_board_sample() {
    static constexpr int kCounts[board::kPileCount] = {412, 980, 640, 720, 130, 96, 84, 1530, 31, 1377};
    static constexpr const char* kExt[board::kPileCount] = {"exe", "dll", "vxd", "inf", "txt", "hlp", "ttf", "bmp", "cab", "dat"};
    static constexpr const char* kFormat[board::kPileCount] = {"PE", "PE", "LE", "text", "text", "", "", "", "CAB", ""};
    auto b = std::make_shared<board::Board>();
    b->source = "Sample OS.iso";
    b->complete = true;
    b->cabinets = 31;
    for (std::size_t p = 0; p < board::kPileCount; ++p) {
        for (int i = 0; i < kCounts[p]; ++i) {
            board::Card c;
            c.name = std::format("sample{:04}.{}", i, kExt[p]);
            c.rel = std::format("disc/{}/{}", kExt[p], c.name);
            c.size = 1024ull + static_cast<std::uint64_t>(i) * 733;
            c.pile = static_cast<board::Pile>(p);
            c.format = kFormat[p];
            if (p <= 2 && i % 5 == 0) c.conv = board::Conv::Done;
            else if (p <= 2 && i % 17 == 1) c.conv = board::Conv::CannotConvert;
            else if (p == 1 && i == 3) c.conv = board::Conv::Failed;
            b->cards.push_back(std::move(c));
        }
    }
    return b;
}

Model ww_model_for(const std::string& state, bool dark, const std::string& board_root = {}, const std::string& board_focus_name = {}, const std::string& board_width = {}) {
    Model m;
    m.dark = dark;
    m.platforms = convert::platform_summary();
    m.drop_hint = convert::drop_hint();
    m.languages = ww_items(convert::targets_for({}));
    if (state.starts_with("board")) {   // board (fans), board-expanded (a long column, a card selected), board-empty, board-scanning
        m.page = Page::Board;
        if (state == "board-empty") return m;
        if (state == "board-scanning") {
            m.board_busy = true;
            m.board_stage = "Opening cabinets";
            m.board_detail = "12 of 31";
            m.board_percent = 69;
            m.status_text = "Laying out Sample OS.iso";
            return m;
        }
        if (!board_root.empty()) {
            std::optional<board::Board> kept = board::load(fs::from_text(board_root));
            if (kept) m.board = std::make_shared<board::Board>(std::move(*kept));
        }
        if (!m.board) {
            m.board = ww_board_sample();
            auto links = std::make_shared<board::Index>();   // made-up links for the sample: programs on twelve libraries, libraries on three
            links->nodes.resize(m.board->cards.size());
            for (std::uint32_t i = 0; i < links->nodes.size(); ++i) links->nodes[i].group = i;
            for (std::uint32_t i = 0; i < 412; ++i) links->edges.push_back({i, 412 + i % 12, board::Link::Imports, 100});
            for (std::uint32_t i = 415; i < 1392; ++i) links->edges.push_back({i, 412 + i % 3, board::Link::Imports, 100});
            links->finish();
            m.board_index = links;
        } else {
            if (std::optional<board::Index> kept = board::load_index(*m.board)) m.board_index = std::make_shared<const board::Index>(std::move(*kept));
            if (std::optional<board::Signals> kept = board::load_signals(*m.board)) m.board_signals = std::make_shared<const board::Signals>(std::move(*kept));
        }
        board_load_decks(m);
        board_rebuild_stacks(m);
        if (state == "board-orphans") board_toggle_orphans(m);
        if (state == "board-history") board_toggle_history(m);   // (read only: a screenshot takes no snapshot)
        if ((state == "board-leaders" || state == "board-leaders-compare" || state == "board-leaders-bytes" || state == "board-leaders-search") && m.board_scores) {   // (read here: a screenshot has no message loop)
            const std::atomic<bool> go{false};
            if (std::optional<board::CLeaders> read = board::build_c_leaders(m.board->root, *m.board_scores, go)) m.board_leaders = std::make_shared<const board::CLeaders>(std::move(*read));
            m.board_leaders_open = true;
            if (state == "board-leaders-compare") board_open_leader(m, 0);
            if (state == "board-leaders-bytes") {
                board_open_leader(m, 0);
                board_toggle_compare_bytes(m);
            }
            if (state == "board-leaders-search") {   // --board-focus: the words
                m.board_leaders_query = board_focus_name.empty() ? "lzread" : board_focus_name;
                board_search_leaders(m);
            }
        }
        if (state == "board-c-identical") board_toggle_c_view(m, board::CView::MostIdentical);
        if (state == "board-c-near") board_toggle_c_view(m, board::CView::NearMisses);
        if (state == "board-c-nocompile") board_toggle_c_view(m, board::CView::WillNotCompile);
        if (state == "board-c-unscored") board_toggle_c_view(m, board::CView::NotScored);
        if (state.starts_with("board-c-") && !m.board_stacks[static_cast<std::size_t>(board::Pile::Programs)].done.empty())
            m.board_selected = static_cast<int>(m.board_stacks[static_cast<std::size_t>(board::Pile::Programs)].done[0]);   // (its result on the strip)
        if (state == "board-deck") {
            board_apply_deck(m, 0);
            m.board_decks_open = true;
        }
        if (state == "board-filter" && m.board_signals) {   // the first Mutex shared by the most files, as a filter, with the list open
            board_open_signals(m, static_cast<int>(board::SignalType::Mutex));
            if (!m.board_signal_rows.empty()) board_toggle_filter(m, m.board_signal_rows[0].first);
        }
        if ((state == "board-inspect" || state == "board-compare" || state == "board-hover") && m.board_index) {   // a named file (else the first program), in the drawer or under the pointer
            int card = -1;
            const std::string wanted = text::lower(board_focus_name);
            for (const board::Stack& stack : m.board_stacks) {
                for (const std::uint32_t i : stack.todo)
                    if (card < 0 && (wanted.empty() ? m.board->cards[i].pile == board::Pile::Programs : text::lower(m.board->cards[i].name) == wanted)) card = static_cast<int>(i);
            }
            for (std::size_t i = 0; card < 0 && !wanted.empty() && i < m.board->cards.size(); ++i)   // (a converted file is in no stack's to-do list)
                if (text::lower(m.board->cards[i].name) == wanted) card = static_cast<int>(i);
            if (state == "board-inspect" || state == "board-compare") {
                board_inspect_card(m, card);
                if (state == "board-compare" && m.board_inspector)   // its closest function, side by side
                    for (std::size_t i = 0; i < m.board_inspector->rows.size() && !m.board_compare; ++i) board_open_compare(m, static_cast<int>(i));
            } else {
                board_hover_card(m, card);
                m.hot = Control::BoardCard;
                m.hot_index = card;
            }
        }
        if (state == "board-flow" || state == "board-trace" || state.starts_with("board-library")) {
            m.board_width = board_width == "links" ? board::Width::Links : board_width == "calls" ? board::Width::Calls : board::Width::Files;
            board_show_view(m, state == "board-flow" ? 1 : state == "board-trace" ? 2 : 3);
            if (m.board_graph && !board_focus_name.empty()) {
                const std::string wanted = text::lower(board_focus_name);
                for (std::size_t i = 0; i < m.board_graph->modules.size(); ++i)
                    if (m.board_graph->modules[i].name == wanted) board_go_to(m, static_cast<int>(i));
            }
            if (state == "board-library-hover" && m.board_library && !m.board_library->right.empty()) m.board_hover_export = 0;    // the heaviest export, its lines showing
            if (state == "board-library-function" && m.board_library && !m.board_library->right.empty()) board_go_to(m, m.board_focus, m.board_library->right[0].key);
        }
        m.status_text = board::count_words(m.board->cards.size()) + " files on the board";
        if (m.board_scores) m.status_text += " · " + board::c_score_words(*m.board_scores);
        if (state == "board-expanded") {
            m.board_expanded[1] = true;
            m.board_scroll[1] = 46 * 200;
            if (m.board_stacks[1].todo.size() > 205) m.board_selected = static_cast<int>(m.board_stacks[1].todo[203]);
            else if (!m.board_stacks[1].todo.empty()) m.board_selected = static_cast<int>(m.board_stacks[1].todo[0]);
        }
        return m;
    }
    if (state == "welcome") {   // the welcome as the window opens, its words fully shown
        m.welcome = true;
        m.welcome_alpha = 1;
        m.chrome_alpha = 0;
        return m;
    }
    if (state == "tools" || state == "tools-output") {   // a tool selected, its form filled in, a run finished (sample text: the screenshot shows no one's own files)
        m.page = Page::Tools;
        m.tool_output_shown = state == "tools-output";
        m.status_text = "Done";
        ww_fill_tool_rows(m);
        const tools::Tool* t = tools::find("java-port");
        tools::Values v = tools::empty_values(*t);
        v.inputs[0] = "C:\\Games\\Example\\game-1.2.6.jar";
        v.choice = 1;
        ww_load_tool(m, ww_tool_index(t), v);
        m.tool_done = true;
        m.tool_percent = 100;
        m.tool_note = "Finished";
        m.tool_elapsed = "4:37";
        m.tool_result = "C:\\Games\\Example\\game-1.2.6-converted";
        m.tool_output =
            "C:\\Games\\Example\\game-1.2.6.jar -> C++ for Xbox 360\n  input: a game jar\n  0%  Decompiling game-1.2.6\n 14%  Converting the Java to C++\n"
            "  612 class(es) -> 618 header(s), 640 source(s)\n 28%  Writing the platform config and the Visual Studio solution\n 42%  Copying the game's textures and resources into Content\n"
            " 57%  Making the XACT audio banks\n 71%  Mapping the achievements\n 85%  Building the solution\n  built\n100%  Done\nOutput: C:\\Games\\Example\\game-1.2.6-converted\n";
        return m;
    }
    if (state == "settings" || state.starts_with("advanced")) {   // advanced[-assemblers|-decompilers|-build|-sdks|-performance|-folders|-developer|-search]
        m.page = Page::Settings;
        m.settings_advanced = state.starts_with("advanced");
        int shot_group = 1;
        std::string shot_query;
        const std::string part = state.size() > 9 ? state.substr(9) : std::string();
        static const std::pair<const char*, int> kParts[] = {{"assemblers", 2}, {"decompilers", 3}, {"build", 4}, {"sdks", 5}, {"performance", 7}, {"folders", 8}, {"developer", 9}};
        for (const auto& [name, group] : kParts)
            if (part == name) shot_group = group;
        if (part == "search") shot_query = "java";
        m.status_text = "Saved: " + settings::plain_label("low_load");
        const auto row = [](const char* key, const char* value, settings::Kind kind, bool present) {
            return settings::Row{key, value, kind, present, *value != 0, settings::plain_label(key), settings::plain_hint(key)};
        };
        const std::vector<settings::Row> rows = {
            row("ilspycmd", "C:\\Tools\\ilspycmd.exe", settings::Kind::Path, true),
            row("java", "C:\\Program Files\\Java\\jdk-21", settings::Kind::Path, true),
            row("xbox360_sdk", "", settings::Kind::Path, false),
            {"openwatcom", "C:\\Tools\\WATCOM", settings::Kind::Path, true, true, settings::plain_label("openwatcom"), settings::plain_hint("openwatcom")},
            {"converted", "C:\\CodeBreaker\\Converted", settings::Kind::Path, true, true, settings::plain_label("converted"), settings::plain_hint("converted")},
            {"workers", "4", settings::Kind::Text, true, true, settings::plain_label("workers"), settings::plain_hint("workers")},
            {"low_load", "true", settings::Kind::Toggle, true, true, settings::plain_label("low_load"), settings::plain_hint("low_load")},
        };
        if (m.settings_advanced) {   // the tools of a computer with the JDK, Visual Studio, ILSpy and OpenWatcom, and no Xbox 360 SDK
            const std::vector<config::tools::Tool> catalog = config::tools::catalog_of(config::find_checkout());
            using S = config::Config::Source;
            const std::map<std::string, settings::ToolSource> sources = {
                {"java", {"C:/Program Files/Eclipse Adoptium/jdk-21.0.2.13-hotspot/bin/java.exe", S::Attached, "found", true, "21"}},
                {"visual_studio", {"C:/Program Files/Microsoft Visual Studio/18/Community", S::Attached, "found", true, ""}},
                {"openwatcom", {"C:/WATCOM", S::Attached, "found", true, ""}},
                {"ilspycmd", {"C:/Users/you/.dotnet/tools/ilspycmd.exe", S::Attached, "found", true, ""}},
                {"msbuild", {"C:/Program Files/Microsoft Visual Studio/18/Community/MSBuild/Current/Bin/MSBuild.exe", S::Attached, "found", true, ""}},
                {"cmake", {"C:/Program Files/CMake/bin/cmake.exe", S::Attached, "found", true, ""}},
                {"msc6", {"C:/CodeBreaker/period/msc6", S::Attached, "you", true, ""}}};
            m.settings_group = shot_group;
            m.settings_query = shot_query;
            ww_fill_settings(m, rows, dark ? settings::Theme::Dark : settings::Theme::Light, settings::tool_cards(catalog, sources), catalog);
            return m;
        }
        ww_fill_settings(m, rows, dark ? settings::Theme::Dark : settings::Theme::Light);
        return m;
    }
    if (state == "language" || state == "translating") {
        // a C# file is chosen: the list is what the translator says it can write from C# (C++17 chosen)
        m.languages = ww_items(translate::capability::targets_for_source("csharp"));
        m.language_selected = ww_index_of(m.languages, "cpp17");
    }
    if (state == "language") {
        m.language_open = true;
        m.language_hot = m.language_selected;
        m.file_name = "Bank.cs";
        m.status_text = "Ready";
    } else if (state == "translating") {
        m.view = View::Working;
        m.file_name = "Bank.cs";
        m.stage_label = std::string(convert::state_label(convert::State::Translating));
        m.detail = "9 of 14 functions";
        m.elapsed = "0:48";
        m.percent = 31;
        m.status_text = "Translating Bank.cs to C++17";
        // a frame of the character stream (sample text in the shape the translator writes)
        m.stream = {"=== Bank.cpp ===", "#include \"cs_runtime.hpp\"", "namespace Bank {", "class Account {", "public:",
                    "    std::int64_t Balance = 0;", "    void Deposit(std::int64_t amount) {", "        if (amount <= 0) throw cs::ArgumentException(\"amount\");",
                    "        Balance += amount;", "    }", "    bool Withdraw(std::int64_t amount) {", "        if (amount > Balance) return false;",
                    "        Balance -= amount;", "        return true;", "    }", "};", "std::int64_t Total(const cs::List<Account>& all) {",
                    "    std::int64_t sum = 0;", "    for (const Account& a : all) sum += a.Balance;", "    return sum;", "}", "int Main() {",
                    "    cs::List<Account> accounts;", "    accounts.Add(Account{});", "    accounts[0].Dep"};
        m.stream_cursor = true;
    } else if (state == "working") {
        m.view = View::Working;
        m.file_name = "setup.exe";
        m.stage_label = std::string(convert::state_label(convert::State::Decompiling));
        m.detail = "17 of 39 functions";
        m.elapsed = "3:12";
        m.percent = 62;
        m.status_text = "Converting setup.exe";
        // a frame of the character stream (sample text in the shape the writers produce: the file's bytes, then its assembly source)
        m.stream = {"0000  4D 5A 90 00 03 00 00 00  04 00 00 00 FF FF 00 00  MZ..............",
                    "0010  B8 00 00 00 00 00 00 00  40 00 00 00 00 00 00 00  ........@.......",
                    "=== setup.asm ===", "; setup.exe -- 32-bit Windows program (PE), i386", "bits 32", "section .text",
                    "WinMain:", "        push    ebp", "        mov     ebp, esp", "        sub     esp, 0x54", "        push    ebx",
                    "        push    esi", "        push    edi", "        push    0", "        call    [GetModuleHandleA]",
                    "        mov     [hInstance], eax", "        call    InitApplication", "        test    eax, eax", "        jz      .quit",
                    "        push    dword [ebp+0x14]", "        push    eax", "        call    InitInstance", "        test    eax, eax",
                    "        jz      .quit", ".pump:", "        lea     eax, [ebp-0x54]", "        push    0", "        push    0",
                    "        push    0", "        push    eax", "        call    [GetMess"};
        m.stream_cursor = true;
    } else if (state == "done") {
        m.view = View::Done;
        m.file_name = "lz32.dll";
        m.output_path = "C:\\CodeBreaker\\Converted\\lz32";   // (a sample: the screenshot shows no one's own folders)
        m.done_note = "12 files written.";
        m.status_text = "Done";
    } else if (state == "unsupported") {
        m.view = View::Unsupported;
        m.file_name = "photo.png";
        m.info_title = "This file can't be converted";
        m.info_message = "This looks like a PNG image. CodeBreaker cannot convert it.";
        m.status_text = "Cannot convert this file";
    } else if (state == "failed") {
        m.view = View::Failed;
        m.file_name = "broken.exe";
        m.info_title = "The conversion failed";
        m.info_message = "The file is cut short: its section table runs past the end of the file.";
        m.status_text = "Something went wrong";
    } else if (state == "recent") {   // the Program card with the Recent list (sample rows: the screenshot shows no one's own files)
        m.recent = {{"lz32.dll", "C", "12 files \xC2\xB7 2 minutes ago", false, false},
                    {"Bank.cs", "C++17", "3 files \xC2\xB7 today 11:52 PM", false, false},
                    {"gothicvania.sfc", "Assembly", "4 files \xC2\xB7 yesterday", false, true}};
        m.hot = Control::RecentRow;
        m.hot_index = 0;
        m.status_text = "Ready";
    } else if (state == "batch") {   // several files: the queue, one running
        m.view = View::Working;
        m.file_name = "setup.exe";
        m.queue = {{"lz32.dll", "", "Done", 2, 100},
                   {"ver.dll", "", "Done", 2, 100},
                   {"setup.exe", "Decompiling \xC2\xB7 17 of 39 functions", "62%", 1, 62},
                   {"mpr.dll", "", "Waiting", 0, 0},
                   {"msacm32.dll", "", "Waiting", 0, 0},
                   {"photo.png", "", "Can't convert", 3, 0}};
        m.queue_note = "3 of 6 done";
        m.status_text = "Converting 6 files";
    } else if (state == "preview") {   // the Source card with the output folder's files and the main source (sample text)
        m.view = View::Done;
        m.file_name = "lz32.dll";
        m.done_file_name = "lz32.dll";
        m.output_path = "C:\\CodeBreaker\\Converted\\lz32";
        m.done_note = "12 files written.";
        m.status_text = "Done";
        m.preview_files = {{"lz32.c", false}, {"lz32.asm", false}, {"lz32.inc", false}, {"lz32.def", false}, {"lz32.rc", false}, {"build.cmd", true}};
        m.preview_lines = {"/* lz32.dll -- decompiled by CodeBreaker */",
                           "#include <windows.h>",
                           "",
                           "INT WINAPI LZStart(void)",
                           "{",
                           "    return 1;",
                           "}",
                           "",
                           "HFILE WINAPI LZOpenFileA(LPSTR name, LPOFSTRUCT of, WORD style)",
                           "{",
                           "    HFILE h = OpenFile(name, of, style);",
                           "    if (h == HFILE_ERROR) return LZERROR_BADINHANDLE;",
                           "    if (style & (OF_WRITE | OF_READWRITE)) return h;",
                           "    return LZInit(h);",
                           "}",
                           "",
                           "LONG WINAPI LZCopy(HFILE from, HFILE to)",
                           "{",
                           "    BYTE buffer[0x1000];",
                           "    LONG total = 0;",
                           "    INT n;",
                           "    while ((n = LZRead(from, (LPSTR)buffer, sizeof buffer)) > 0) {",
                           "        if (_lwrite(to, (LPCSTR)buffer, n) != (UINT)n) return LZERROR_WRITE;",
                           "        total += n;",
                           "    }",
                           "    return n < 0 ? n : total;",
                           "}"};
        m.preview_spans = preview::highlight(preview::Lang::C, m.preview_lines);
    } else if (state == "dragout") {   // the Source card (no preview) while the folder is dragged out of its output box
        m.view = View::Done;
        m.file_name = "lz32.dll";
        m.done_file_name = "lz32.dll";
        m.output_path = "C:\\CodeBreaker\\Converted\\lz32";
        m.done_note = "12 files written.";
        m.status_text = "Done";
        m.hot = Control::OutputBox;
        m.drag_out = true;
        m.drag_ghost = true;
    } else if (state == "functions" || state == "functions-judged" || state == "check" || state == "checknone" || state == "compare") {   // the Source card's tabs (sample functions, no one's own)
        m.view = View::Done;
        m.file_name = "lz32.dll";
        m.done_file_name = "lz32.dll";
        m.output_path = "C:\\CodeBreaker\\Converted\\lz32";
        m.done_note = "12 files written.";
        m.status_text = "Done";
        m.preview_files = {{"lz32.c", false}, {"lz32.asm", false}, {"lz32.inc", false}, {"lz32.def", false}, {"lz32.rc", false}, {"build.cmd", true}};
        const char* names[] = {"LZStart", "LZInit", "LZOpenFileA", "LZSeek", "LZRead", "LZCopy", "LZClose", "CopyLZFile", "GetExpandedNameA", "lz_decode_block", "lz_fill_buffer"};
        const char* addresses[] = {"0x1000", "0x1024", "0x10B8", "0x1192", "0x11F0", "0x1388", "0x1452", "0x1480", "0x14C4", "0x1590", "0x1702"};
        for (int i = 0; i < 42; ++i) {   // 38 behave like the original, 1 differs (LZRead), 3 were not checked (GetExpandedNameA and two more)
            convert::FunctionRecord f;
            f.name = i < 11 ? names[i] : "lz_helper_" + std::to_string(i - 10);
            if (i < 11) {
                f.address = addresses[i];
            } else {
                char hex[16];
                std::snprintf(hex, sizeof hex, "0x%X", 0x1800 + (i - 11) * 0x40);
                f.address = hex;
            }
            f.verdict = i == 4 ? convert::FunctionVerdict::Differs : (i == 8 || i == 40 || i == 41) ? convert::FunctionVerdict::NotChecked : convert::FunctionVerdict::Matches;
            f.source_file = "lz32.c";
            m.functions.push_back(std::move(f));
        }
        if (state == "checknone")
            for (convert::FunctionRecord& f : m.functions) f.verdict = convert::FunctionVerdict::NotChecked;
        if (state == "functions-judged") {   // after Convert's judging stage: each function's class (convert_judge.hpp)
            const store::Class classes[] = {store::Class::Verified, store::Class::Weak, store::Class::Verified, store::Class::NoCompile, store::Class::Unverified,
                                             store::Class::Verified, store::Class::NoSource, store::Class::Weak, store::Class::NotJudged};
            for (std::size_t i = 0; i < m.functions.size(); ++i) {
                m.functions[i].judged = classes[i % std::size(classes)];
                m.functions[i].verdict = convert::verdict_of(*m.functions[i].judged);
            }
            m.done_note = "12 files written. Checked: 42 functions judged in the win64 lane: 15 verified, 9 weak, 5 unverified, 4 not run, 5 do not compile, 4 no source";
        }
        m.source_tab = state == "check" || state == "checknone" ? SourceTab::Check : SourceTab::Functions;
        if (state == "functions") {
            m.hot = Control::FnRow;
            m.hot_index = 4;
        }
        if (state == "compare") {
            m.cmp_index = 4;
            m.cmp_asm = {"LZRead:", "    push    ebp", "    mov     ebp, esp", "    push    ebx", "    mov     eax, [ebp+8]", "    call    lz_handle_of",
                         "    test    eax, eax", "    jz      .bad", "    mov     ebx, eax", "    mov     ecx, [ebp+16]", "    cmp     ecx, [ebx+LZ.left]", "    jbe     .fits",
                         "    mov     ecx, [ebx+LZ.left]", ".fits:"};
            m.cmp_c = {"INT WINAPI LZRead(HFILE h, LPSTR buf, INT count)", "{", "    LZSTATE *lz = lz_handle_of(h);", "    if (lz == NULL)",
                       "        return LZERROR_BADINHANDLE;", "    if (count > lz->left)", "        count = lz->left;", "    return lz_copy_out(lz, buf, count);", "}"};
            m.cmp_asm_spans = preview::highlight(preview::Lang::Asm, m.cmp_asm);
            m.cmp_c_spans = preview::highlight(preview::Lang::C, m.cmp_c);
            m.cmp_links = {{4, 7, 2, 4}, {9, 12, 5, 6}};   // (the sample's lines that correspond)
            m.cmp_side = 1;
            m.cmp_line = 3;
        }
    } else if (state == "palette") {   // the command palette over the Program card, "s" typed (the real tool list; one sample recent conversion)
        m.palette_open = true;
        m.palette_query = "s";
        m.palette_items = palette::make_items(tools::all(), {{"lz32.dll", "converted 2 minutes ago", false}});
        m.palette_result = palette::search(m.palette_items, m.palette_query);
    }
    return m;
}

bool ww_save_png(IWICImagingFactory* wic, IWICBitmap* bitmap, UINT width, UINT height, const std::wstring& file) {
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> bag;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateStream(stream.put())) || FAILED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE))) return false;
    if (FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) || FAILED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache))) return false;
    if (FAILED(encoder->CreateNewFrame(frame.put(), bag.put())) || FAILED(frame->Initialize(bag.get()))) return false;
    if (FAILED(frame->SetSize(width, height))) return false;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&format))) return false;
    if (FAILED(wic->CreateFormatConverter(converter.put())) ||
        FAILED(converter->Initialize(bitmap, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        return false;
    return SUCCEEDED(frame->WriteSource(converter.get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

}  // namespace

int ww_screenshot(const WwShot& shot) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return kWwExitCannotStart;
    Painter painter;
    if (!painter.ok()) {
        err_text("codebreaker: Direct2D is not available\n");
        return kWwExitCannotStart;
    }
    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put())))) return kWwExitCannotStart;
    const bool dark = shot.theme.empty() ? ww_system_dark() : shot.theme == "dark";
    const UINT px_w = static_cast<UINT>(shot.width * shot.scale), px_h = static_cast<UINT>(shot.height * shot.scale);
    ComPtr<IWICBitmap> bitmap;
    if (FAILED(wic->CreateBitmap(px_w, px_h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, bitmap.put()))) return kWwExitCannotStart;
    ComPtr<ID2D1RenderTarget> target;
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(painter.d2d()->CreateWicBitmapRenderTarget(bitmap.get(), props, target.put()))) return kWwExitCannotStart;
    target->SetDpi(96.0f * shot.scale, 96.0f * shot.scale);
    const Model model = ww_model_for(shot.state, dark, shot.board_root, shot.board_focus, shot.board_width);
    const Layout layout = compute_layout(model.view, shot.width, shot.height, kRailWidth, extras_for(model, model.view));
    Appearance look;
    look.dark = dark;
    look.accent = ww_accent(dark);
    look.rounded_corners = true;
    target->BeginDraw();
    painter.paint(target.get(), model, layout, look);
    if (FAILED(target->EndDraw())) return kWwExitCannotStart;
    if (!ww_save_png(wic.get(), bitmap.get(), px_w, px_h, widen(shot.path))) {
        err_text(std::string("codebreaker: cannot write ") + shot.path + "\n");
        return kExitFailed;
    }
    out("{}\n", shot.path);
    return kExitOk;
}


}  // namespace cb::app::window::native
#endif  // _WIN32
