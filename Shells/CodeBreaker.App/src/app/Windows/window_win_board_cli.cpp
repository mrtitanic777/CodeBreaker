// app/Windows/window_win_board_cli.cpp -- the Board's command line: scan, convert, batch and trace a disc image or a trace without the window.
// cb-unity: alone
#include "app/Windows/window_win_app.hpp"
#include "files/files.hpp"

namespace cb::app::window::native {

// `app --board-scan IMAGE [--board-out FOLDER]`: the board with no window (what the window's worker does): extracted or reloaded, with the real counts printed.
int ww_board_scan(const stdfs::path& image, const std::string& out_folder) {
    try {
        const stdfs::path root = out_folder.empty() ? board::board_folder(ww_boards_root(), image) : fs::from_text(out_folder);
        const auto start = std::chrono::steady_clock::now();
        std::optional<board::Board> b = board::load(root);
        const bool reloaded = b.has_value();
        if (!b) {
            const std::atomic<bool> never{false};
            std::string last;
            b = board::scan(image, root, [&](const board::ScanProgress& p) {
                if (p.stage != last) out("{}\n", p.stage);
                last = p.stage;
            }, never);
            board::save(*b);
        }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        out("{} in {:.2f} s: {}\n", reloaded ? "reloaded" : "extracted", seconds, fs::to_text(root));
        out("files {}  cabinets {}  could not be read {}\n", b->cards.size(), b->cabinets, b->failures.size());
        const board::Stacks stacks = board::build_stacks(*b);
        std::uint64_t bytes = 0;
        for (const board::Card& c : b->cards) bytes += c.size;
        for (std::size_t i = 0; i < board::kPileCount; ++i)
            out("  {:<10} {:>6}  ({} done)\n", board::pile_name(static_cast<board::Pile>(i)), stacks[i].total(), stacks[i].done.size());
        out("total size {}\n", board::size_words(bytes));
        for (const board::Failure& f : b->failures) out("failed: {}: {}\n", f.path, f.why);
        const auto index_start = std::chrono::steady_clock::now();
        std::optional<board::Index> index = board::load_index(*b);
        const bool index_kept = index.has_value();
        if (!index) {
            const std::atomic<bool> go{false};   // (the board command builds what the window would)
            index = board::build_index(*b, {}, go);
            if (index) board::save_index(*b, *index);
        }
        if (index) {
            std::uint64_t by_link[3] = {}, unresolved = 0, groups = 0, duplicated = 0, no_inbound = 0;
            for (const board::Edge& e : index->edges) ++by_link[static_cast<int>(e.link)];
            for (std::uint32_t i = 0; i < index->nodes.size(); ++i) {
                const board::Node& n = index->nodes[i];
                unresolved += n.unresolved;
                if (n.group == i) {
                    ++groups;
                    duplicated += n.copies > 1 ? 1 : 0;
                }
                no_inbound += index->into(i).empty() ? 1 : 0;
            }
            out("index {} in {:.2f} s\n", index_kept ? "reloaded" : "built", std::chrono::duration<double>(std::chrono::steady_clock::now() - index_start).count());
            out("distinct files {}  with copies {}\n", groups, duplicated);
            out("links {}  imports {}  installs {}  references {}\n", index->edges.size(), by_link[0], by_link[1], by_link[2]);
            out("names not on the board {}  unreadable {}  damaged tables {}  cards with no inbound link {}\n", unresolved, index->unreadable, index->damaged, no_inbound);
            std::uint64_t symbols = 0, matched = 0, calls = 0;
            for (const board::Edge& e : index->edges) {
                symbols += e.symbols;
                matched += e.matched;
                calls += e.calls;
            }
            out("imported functions {}  matched to a real export {}  static call sites {}\n", symbols, matched, calls);
            {
                const std::optional<board::Signals> kept_signals = board::load_signals(*b);
                const std::optional<board::Measured> kept_trace = board::load_measured(b->root);
                const board::Projection projection = board::build_projection(*b, *index, kept_signals ? &*kept_signals : nullptr, kept_trace ? &*kept_trace : nullptr);
                const board::Graph graph = board::build_graph(*b, *index, board::kLinkImports);
                std::string path;
                for (const std::uint32_t m : projection.hot_path) path += (path.empty() ? "" : " > ") + graph.modules[m].name;
                const board::Orphans orphans = board::find_orphans(*b, *index, kept_signals ? &*kept_signals : nullptr, kept_trace ? &*kept_trace : nullptr);
                out("orphans (no link found): {} distinct files; {} more had no link but were seen running\n", orphans.distinct, orphans.seen_running);
                for (const board::Deck& deck : board::builtin_decks()) {
                    const std::vector<char> named = board::cards_named(*b, deck.names);
                    std::set<std::uint32_t> files;
                    for (std::uint32_t c = 0; c < named.size(); ++c)
                        if (named[c]) files.insert(index->nodes[c].group);
                    out("deck {}: {} distinct files\n", deck.name, files.size());
                }
                out("{}: {} calls/hour in all, busiest channel {}/h, hot path {}\n", projection.has_measured ? "measured where traced, else a scaled model" : "projected (a model, not measured)", board::rate_words(projection.total), board::rate_words(projection.max_channel), path);
                std::vector<std::pair<double, std::uint64_t>> top;
                for (const auto& [key, rate] : projection.channels) top.emplace_back(rate, key);
                std::sort(top.begin(), top.end(), [](const auto& x, const auto& y) { return x.first != y.first ? x.first > y.first : x.second < y.second; });
                for (std::size_t i = 0; i < top.size() && i < 8; ++i)
                    out("  {:>7}/h  {:>3.0f}% density  {} > {}\n", board::rate_words(top[i].first), 100 * board::flow_intensity(top[i].first, projection.max_channel), graph.modules[top[i].second >> 32].name, graph.modules[static_cast<std::uint32_t>(top[i].second)].name);
            }
            const auto signals_start = std::chrono::steady_clock::now();
            std::optional<board::Signals> signals = board::load_signals(*b);
            const bool signals_kept = signals.has_value();
            if (!signals) {
                const std::atomic<bool> go{false};
                signals = board::build_signals(*b, *index, {}, go);
                if (signals) board::save_signals(*b, *signals);
            }
            if (signals) {
                out("signals {} in {:.2f} s: {} distinct, {} file-to-signal links\n", signals_kept ? "reloaded" : "built", std::chrono::duration<double>(std::chrono::steady_clock::now() - signals_start).count(),
                    signals->signals.size(), signals->links.size());
                for (std::size_t type = 0; type < board::kSignalTypes; ++type) {
                    std::uint64_t distinct = 0, links = 0, shared = 0, best = 0;
                    std::string busiest;
                    for (std::uint32_t id = 0; id < signals->signals.size(); ++id) {
                        if (static_cast<std::size_t>(signals->signals[id].type) != type) continue;
                        ++distinct;
                        std::set<std::uint32_t> files;
                        for (const std::uint32_t at : signals->of_signal(id)) files.insert(index->nodes[signals->links[at].node].group);
                        links += signals->of_signal(id).size();
                        shared += files.size() > 1 ? 1 : 0;
                        if (files.size() > best) {
                            best = files.size();
                            busiest = signals->signals[id].value;
                        }
                    }
                    out("  {:<15} {:>6} distinct  {:>6} links  {:>5} shared by 2+ files  busiest: {} ({} files)\n", board::signal_type_name(static_cast<board::SignalType>(type)), distinct, links, shared, busiest.substr(0, 60), best);
                }
            }
        }
        return kExitOk;
    } catch (const std::exception& e) {
        err_text(std::string("codebreaker app --board-scan: ") + e.what() + "\n");
        return kExitFailed;
    }
}

// `app --board-convert-one FILE --board-out BOARD`: one batch worker. Converts FILE into BOARD/converted and says how it ended on its last line; only the batch writes the board's state.
int ww_board_convert_one(const std::string& file, const std::string& board_folder) {
    convert::Request request;
    request.input = fs::from_text(file);
    request.converted_root = fs::from_text(board_folder) / "converted";
    const std::atomic<bool> go{false};
    convert::Outcome outcome;
    try {
        fs::make_dirs(request.converted_root);
        outcome = convert::convert(request, convert::standard_planner("original"), [](const convert::Progress&) {}, go);
    } catch (const std::exception& e) {
        outcome.state = convert::State::Failed;
        outcome.message = e.what();
    }
    std::string message = outcome.message;
    std::replace_if(message.begin(), message.end(), [](char c) { return c == '\t' || c == '\r' || c == '\n'; }, ' ');
    const char* const state = outcome.state == convert::State::Done ? "done" : outcome.state == convert::State::Unsupported ? "refused" : "failed";
    out("\nBOARDRESULT\t{}\t{}\t{}\t{}\n", state, outcome.files, fs::to_text(outcome.output), message);
    return kExitOk;
}

// `app --board-batch N --board-out BOARD [--board-jobs J]`: convert the next N binaries, what really ran first, J at a time, each in its own process, keeping each real result as it ends.
// Two files with one name never run together: their output folders and scratch folders are chosen by name, and a second `s3` is given the folder `s3_2`, which a file
// called s3_2 would ask for too, so a trailing _N does not tell names apart here.
int ww_board_batch(std::size_t count, const std::string& board_folder, std::size_t jobs) {
    try {
        std::optional<board::Board> b = board::load(fs::from_text(board_folder));
        if (!b) {
            err_text("codebreaker app --board-batch: no board there\n");
            return kExitFailed;
        }
        const std::optional<board::Index> index = board::load_index(*b);
        if (!index) {
            err_text("codebreaker app --board-batch: the board has no index\n");
            return kExitFailed;
        }
        const std::optional<board::Signals> signals = board::load_signals(*b);
        const std::optional<board::Measured> measured = board::load_measured(b->root);
        const board::Projection projection = board::build_projection(*b, *index, signals ? &*signals : nullptr, measured ? &*measured : nullptr);
        board::StackOptions options;
        std::vector<std::uint32_t> group(b->cards.size());
        for (std::size_t i = 0; i < group.size(); ++i) group[i] = index->nodes[i].group;
        options.group = &group;
        const std::vector<std::uint32_t> order = board::batch_order(*b, *index, board::build_stacks(*b, {}, options), &projection);
        fs::make_dirs(b->root / "converted");
        const std::size_t total = std::min(count, order.size());
        const auto name_of = [&](std::size_t i) {
            std::string name = fs::to_text(b->file_of(b->cards[order[i]]).stem());
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (const std::size_t bar = name.rfind('_'); bar != std::string::npos && bar > 0 && bar + 1 < name.size() &&
                                                         std::all_of(name.begin() + static_cast<std::ptrdiff_t>(bar) + 1, name.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
                name.resize(bar);
            return name;
        };
        std::mutex lock;
        std::condition_variable freed;
        std::vector<char> started(total, 0);
        std::set<std::string> running;
        std::size_t finished = 0, done = 0, refused = 0, failed = 0;
        const stdfs::path self = fs::executable_path();
        const auto worker = [&] {
            while (true) {
                std::size_t at = total;
                std::string name;
                stdfs::path file;
                {
                    std::unique_lock held(lock);
                    while (true) {
                        bool waiting = false;
                        for (std::size_t i = 0; i < total && at == total; ++i) {
                            if (started[i]) continue;
                            waiting = true;
                            if (std::string n = name_of(i); !running.contains(n)) {
                                at = i;
                                name = std::move(n);
                            }
                        }
                        if (at != total || !waiting) break;
                        freed.wait(held);
                    }
                    if (at == total) return;
                    started[at] = 1;
                    running.insert(name);
                    file = b->file_of(b->cards[order[at]]);
                }
                const auto began = std::chrono::steady_clock::now();
                std::string state = "failed", files = "0", output, note;
                try {
                    process::ProcessSpec spec;
                    spec.argv = {fs::to_text(self), "app", "--board-convert-one", fs::to_text(file), "--board-out", board_folder};
                    spec.err = process::Capture::Discard;
                    spec.priority = process::Priority::BelowNormal;
                    const process::ProcessResult result = process::run(spec);
                    const std::string text(reinterpret_cast<const char*>(result.out.data()), result.out.size());
                    const std::size_t line = text.rfind("BOARDRESULT\t");
                    if (result.ok() && line != std::string::npos) {
                        std::vector<std::string> parts;
                        std::size_t from = line;
                        const std::size_t stop = std::min(text.find('\n', line), text.size());
                        while (from <= stop) {
                            const std::size_t tab = std::min(text.find('\t', from), stop);
                            parts.push_back(text.substr(from, tab - from));
                            from = tab + 1;
                        }
                        if (parts.size() >= 5) {
                            state = parts[1];
                            files = parts[2];
                            output = parts[3];
                            note = parts[4];
                            if (!note.empty() && note.back() == '\r') note.pop_back();
                        }
                    } else {
                        note = std::format("the converter stopped with exit code {:#x}", result.exit_code);
                    }
                } catch (const std::exception& e) {
                    note = e.what();
                }
                std::lock_guard held(lock);
                board::Card& card = b->cards[order[at]];
                const board::Conv conv = state == "done" ? board::Conv::Done : state == "refused" ? board::Conv::CannotConvert : board::Conv::Failed;
                board::record(card, conv, conv == board::Conv::Done ? fs::from_text(output) : stdfs::path{}, note);
                board::save_states(*b);
                done += conv == board::Conv::Done ? 1 : 0;
                refused += conv == board::Conv::CannotConvert ? 1 : 0;
                failed += conv == board::Conv::Failed ? 1 : 0;
                ++finished;
                out("[{}/{}] {:<18} {:<14} {:>6.1f} s  {} files  {}/h\n", finished, total, card.name, board::conv_words(card.conv), std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(), files,
                    board::rate_words(projection.activity[projection.module_of_card[order[at]]]));
                if (card.conv != board::Conv::Done && !card.note.empty()) out("        {}\n", card.note.substr(0, 150));
                running.erase(name);
                freed.notify_all();
            }
        };
        std::vector<std::thread> workers;
        for (std::size_t i = 0; i < std::clamp<std::size_t>(jobs, 1, 16); ++i) workers.emplace_back(worker);
        for (std::thread& t : workers) t.join();
        out("converted {}  cannot convert {}  failed {}  of {} (with {} more waiting)\n", done, refused, failed, total, order.size() - total);
        return kExitOk;
    } catch (const std::exception& e) {
        err_text(std::string("codebreaker app --board-batch: ") + e.what() + "\n");
        return kExitFailed;
    }
}

// `app --board-trace TRACE --board-trace-disk IMAGE|FOLDER --board-out BOARD`: a measured run of the system, named with the files installed on that machine and kept with the board.
int ww_board_trace(const std::string& trace, const std::string& disk, const std::string& board_folder) {
    try {
        if (board_folder.empty() || disk.empty()) {
            err_text("codebreaker app --board-trace: needs --board-trace-disk and --board-out\n");
            return kExitUsage;
        }
        const stdfs::path root = fs::from_text(board_folder), source = fs::from_text(disk);
        stdfs::path installed = source;
        if (std::error_code ec; !stdfs::is_directory(source, ec)) {
            installed = root / "trace_installed";
            if (!stdfs::is_directory(installed, ec)) {
                const std::vector<std::string> kinds{"*.dll", "*.exe", "*.drv", "*.cpl", "*.ocx", "*.scr", "*.acm", "*.ax", "*.tlb", "*.ime"};
                files::extract(source, installed, kinds);
            }
        }
        const std::vector<board::InstalledImage> images = board::read_installed(installed);
        const std::optional<board::Measured> m = board::read_trace(fs::read_text(fs::from_text(trace)), images);
        if (!m) {
            err_text("codebreaker app --board-trace: that is not a calltrace file with a clock\n");
            return kExitFailed;
        }
        board::save_measured(root, *m);
        out("{} installed PE images; {:.1f} s of guest time; {} indirect transfers\n", images.size(), m->seconds, board::count_words(m->transfers));
        out("  ring 0 (VxD) {}  not an export {}  source not an installed image {}  ambiguous {}  inside one module {}\n", board::count_words(m->ring0), board::count_words(m->not_export),
            board::count_words(m->no_source), board::count_words(m->ambiguous), board::count_words(m->inside));
        out("named import calls {} over {} channels, {} function paths\n", board::count_words(m->named), m->channels.size(), m->functions.size());
        for (std::size_t i = 0; i < m->channels.size() && i < 8; ++i)
            out("  {:>8}/h  {:>9}  {} > {}\n", board::rate_words(m->per_hour(m->channels[i].count)), m->channels[i].count, m->channels[i].from, m->channels[i].to);
        if (const std::optional<board::Board> b = board::load(root)) {
            if (const std::optional<board::Index> index = board::load_index(*b)) {
                const std::optional<board::Signals> signals = board::load_signals(*b);
                const board::Projection p = board::build_projection(*b, *index, signals ? &*signals : nullptr, &*m);
                const board::Graph graph = board::build_graph(*b, *index, board::kLinkImports);
                std::string path;
                for (const std::uint32_t module : p.hot_path) path += (path.empty() ? "" : " > ") + graph.modules[module].name;
                out("measured hot path: {}\n", path);
                static constexpr const char* kKinds[] = {"message pump", "sync", "memory and strings", "paint", "window state", "file and registry", "lifecycle", "other"};
                for (std::size_t k = 0; k < p.kind_scale.size(); ++k) out("  model scale, {}: {:.4f}\n", kKinds[k], p.kind_scale[k]);
            }
        }
        return kExitOk;
    } catch (const std::exception& e) {
        err_text(std::string("codebreaker app --board-trace: ") + e.what() + "\n");
        return kExitFailed;
    }
}


}  // namespace cb::app::window::native
