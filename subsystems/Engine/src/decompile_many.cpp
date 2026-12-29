// engine/decompile_many.cpp -- many programs decompiled in one go (see decompile_many.hpp).
//
// The hand-over is a folder: `in.txt` with the settings and the programs, `claims` with the tickets the workers take them by, and for each worker
// started a file it adds a line to when it begins a program and when it has finished one. The parent reads those lines as they come.
#include "engine/decompile_many.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "base/budget.hpp"
#include "base/corpus.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/file_lock.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/parallel.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"
#include "decompile/to_file.hpp"
#include "engine/lane_kit.hpp"
#include "engine/lane_kit_internal.hpp"
#include "formats/detect.hpp"
#include "formats/nes.hpp"

namespace cb::engine::decompile_many {

namespace stdfs = std::filesystem;

namespace {

constexpr std::string_view kKind = "decompile-many";
// A worker that holds more than this after a program ends, and a new one goes on: what a long run gathers is given back.
constexpr std::uint64_t kHeldLittle = 160ull << 20, kHeld = 1024ull << 20;
// With little memory a big program starts in a new worker unless this one holds hardly more than a new one would: MSJT3032 of Windows 95 took
// 314 MB behind five others, where it takes 235 alone.
constexpr std::uint64_t kHeldBeforeBig = 64ull << 20;
constexpr std::uintmax_t kBigProgram = 600u << 10;
constexpr double kGbEach = 0.25, kGbEachLittle = 0.17;   // what one worker and the engine it starts take (and on a computer with little memory)

enum class Said { Begun = 0, Done = 1, Failed = 2, NoMore = 3 };

void say_to(const stdfs::path& file, Said what, std::size_t item, std::string_view line, const std::vector<stdfs::path>& written = {}) {
    jobs::TokenWriter out;
    out.integer(static_cast<std::int64_t>(what)).integer(static_cast<std::int64_t>(item)).text(line).integer(static_cast<std::int64_t>(written.size()));
    for (const stdfs::path& p : written) out.text(fs::to_text(p));
    const std::string text = out.str() + "\n";
    fs::append_file(file, as_bytes(text));
}

// What a worker may hold and still go on, by the program that is likely its next (the one after it in the list: another worker may take that).
std::uint64_t most_held(const std::vector<Item>& items, std::size_t next) {
    if (!parallel::little_memory()) return kHeld;
    std::error_code ec;
    const std::uintmax_t size = next < items.size() ? stdfs::file_size(items[next].program, ec) : 0;
    return !ec && size >= kBigProgram ? kHeldBeforeBig : kHeldLittle;
}

int worker(const jobs::Args& args) {
    jobs::TokenReader in(fs::read_text(fs::from_text(args.at(0))));
    const stdfs::path report = fs::from_text(args.at(1));
    file_lock::Tickets claims(fs::from_text(args.at(2)));
    base::budget::say_waiting(false);
    fs::set_env("CB_NAMES_NOT_FROM", args.at(4));
    fs::set_env("CB_JOBS", args.at(3));   // (the engine's processes, all workers' together)
    config::Config config = kit_detail::read_settings(in);
    const bool by_class = in.integer() != 0;
    std::vector<Item> items;
    for (std::int64_t n = in.integer(); n > 0; --n) {
        Item item{fs::from_text(in.text()), std::nullopt};
        if (const std::string out = in.text(); !out.empty()) item.out = fs::from_text(out);
        items.push_back(std::move(item));
    }
    const store::converted::Store converted(config.converted_root());
    LaneKit kit(std::move(config));
    for (std::uint64_t i = claims.next(); i < items.size(); i = claims.next()) {
        const auto at = static_cast<std::size_t>(i);
        const Item& item = items[at];
        say_to(report, Said::Begun, at, "");
        try {
            const auto made = decompile::decompiler::decompile_to_file(kit.decompiler(), converted, item.program,
                                                                       {.file = item.out, .by_class = by_class, .name_by_language = true});
            say_to(report, Said::Done, at, made.line, made.written);
        } catch (const std::exception& e) {   // isolation boundary: one program of many
            say_to(report, Said::Failed, at, fs::to_text(item.program.filename()) + ": " + e.what());
        }
        if (sys::process_memory_bytes().value_or(0) > most_held(items, at + 1)) return 0;   // (its place is taken by a new one)
    }
    say_to(report, Said::NoMore, 0, "");
    return 0;
}

// Every processor, and no more than three quarters of the memory hold: someone who gives it a folder is waiting for it. CB_JOBS and the settings go first.
int side_by_side(const config::Config& config) {
    const parallel::WorkerPolicy policy = config.worker_policy();
    if (env::is_set("CB_JOBS") || env::is_set("CB_LOW_LOAD") || policy.workers > 0 || policy.low_load) return parallel::workers(policy);
    const std::optional<double> memory = sys::total_memory_gb();
    const int by_memory = memory ? static_cast<int>(std::floor(*memory * 0.75 / (parallel::is_little_memory(*memory) ? kGbEachLittle : kGbEach))) : 1;
    return std::max(1, std::min(parallel::cpu_count(), by_memory));
}

// For each program, the one it is the same file as (itself for the first of them): the same name and the same bytes, whose source is the same.
std::vector<std::size_t> same_as(const std::vector<Item>& items) {
    std::vector<std::size_t> out(items.size());
    std::map<std::pair<std::string, std::uint64_t>, std::vector<std::size_t>> alike;
    for (std::size_t i = 0; i < items.size(); ++i) {
        out[i] = i;
        std::error_code ec;
        const std::uint64_t size = stdfs::file_size(items[i].program, ec);
        if (ec || !items[i].out) continue;   // (project folders are kept by program, each with its own record)
        std::vector<std::size_t>& others = alike[{fs::to_text(items[i].program.filename()), size}];
        if (!others.empty()) {
            const std::string bytes = fs::read_text(items[i].program);
            for (const std::size_t other : others)
                if (fs::read_text(items[other].program) == bytes) {
                    out[i] = other;
                    break;
                }
        }
        if (out[i] == i) others.push_back(i);
    }
    return out;
}

// What the workers say, as they say it.
class Reports {
public:
    Reports(const std::vector<Item>& items, std::function<void(std::size_t, Said, const std::string&, const std::vector<stdfs::path>&)> told)
        : count_(items.size()), told_(std::move(told)) {}

    struct Reading {
        stdfs::path file;
        std::size_t read = 0;
        std::optional<std::size_t> at;   // the program begun and not finished
        bool no_more = false;
    };

    void read(Reading& r) {
        std::error_code ec;
        const std::uint64_t size = stdfs::file_size(r.file, ec);
        if (ec || size <= r.read) return;
        const std::string all = fs::read_text(r.file);
        for (std::size_t end = all.find('\n', r.read); end != std::string::npos; end = all.find('\n', r.read)) {
            jobs::TokenReader line(std::string_view(all).substr(r.read, end - r.read));
            r.read = end + 1;
            const Said what = static_cast<Said>(line.integer());
            const auto item = static_cast<std::size_t>(line.integer());
            const std::string text = line.text();
            std::vector<stdfs::path> written;
            for (std::int64_t n = line.integer(); n > 0; --n) written.push_back(fs::from_text(line.text()));
            if (what == Said::NoMore) r.no_more = true;
            else if (item >= count_) continue;
            else if (what == Said::Begun) r.at = item;
            else {
                r.at.reset();
                told_(item, what, text, written);
            }
        }
    }

private:
    std::size_t count_;
    std::function<void(std::size_t, Said, const std::string&, const std::vector<stdfs::path>&)> told_;
};

}  // namespace

std::vector<stdfs::path> programs_in(const stdfs::path& folder) {
    std::vector<stdfs::path> out;
    for (const stdfs::directory_entry& e : stdfs::recursive_directory_iterator(folder, stdfs::directory_options::skip_permission_denied)) {
        std::error_code ec;
        if (!e.is_regular_file(ec) || ec) continue;
        try {
            if (formats::nes::probe(e.path()) || formats::detect::kind(e.path())) out.push_back(e.path());
        } catch (const std::exception&) {   // isolation boundary: a file that cannot be read is none of the programs
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<Item> placed(const std::vector<stdfs::path>& programs, const std::optional<stdfs::path>& out) {
    std::vector<Item> items;
    for (const stdfs::path& p : programs) items.push_back({p, std::nullopt});
    if (!out || programs.empty()) return items;
    std::vector<stdfs::path> whole;
    for (const stdfs::path& p : programs) whole.push_back(stdfs::absolute(p).lexically_normal());
    stdfs::path common = whole.front().parent_path();
    for (const stdfs::path& p : whole) {
        while (common.has_relative_path()) {
            const auto [mine, theirs] = std::mismatch(common.begin(), common.end(), p.begin(), p.end());
            if (mine == common.end()) break;
            common = common.parent_path();
        }
    }
    for (std::size_t i = 0; i < items.size(); ++i) {
        stdfs::path below = whole[i].lexically_relative(common);
        if (below.empty() || *below.begin() == "..") below = whole[i].relative_path();   // (programs on two drives)
        below += ".c";
        items[i].out = *out / below;
    }
    return items;
}

std::vector<std::string> new_among(const std::vector<Item>& items, const std::function<std::optional<std::string>(const stdfs::path&)>& hash_of,
                                   const std::function<bool(const std::string&)>& known) {
    std::set<std::string> out;
    for (const Item& item : items)
        if (const std::optional<std::string> hash = hash_of(item.program); hash && !known(*hash)) out.insert(*hash);
    return {out.begin(), out.end()};
}

Summary run(const config::Config& config, const jobs::WorkerLauncher& launcher, const std::vector<Item>& given, const Options& options,
            const std::function<void(std::string_view)>& say) {
    // The largest first: the long ones begin while there are others to fill the processors beside them.
    std::vector<Item> items = given;
    const auto size_of = [](const Item& i) {
        std::error_code ec;
        const std::uint64_t n = stdfs::file_size(i.program, ec);
        return ec ? std::uint64_t{0} : n;
    };
    std::stable_sort(items.begin(), items.end(), [&](const Item& a, const Item& b) { return size_of(a) > size_of(b); });
    const std::vector<std::size_t> first = same_as(items);
    std::vector<std::vector<std::size_t>> copies(items.size());
    std::vector<std::size_t> own;   // the ones that are decompiled
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (first[i] == i) own.push_back(i);
        else copies[first[i]].push_back(i);
    }
    for (const Item& item : items)
        if (item.out) fs::make_dirs(item.out->parent_path());

    const jobs::Handover hand("decompile");
    jobs::TokenWriter in;
    kit_detail::write_settings(in, config);
    in.integer(options.by_class ? 1 : 0).integer(static_cast<std::int64_t>(own.size()));
    for (const std::size_t i : own)
        in.text(fs::to_text(stdfs::absolute(items[i].program))).text(items[i].out ? fs::to_text(stdfs::absolute(*items[i].out)) : std::string());
    hand.write("in.txt", in.str());
    std::string new_modules;
    for (const std::string& hash : options.new_modules) new_modules += hash + "\n";
    hand.write("new.txt", new_modules);
    const stdfs::path claims = hand.file("claims");
    file_lock::Tickets::make(claims);

    Summary summary;
    std::mutex lock;   // the summary, `say` and what is told
    std::set<std::size_t> told;
    const auto finished = [&](std::size_t at, Said what, const std::string& line, const std::vector<stdfs::path>& written) {
        const std::lock_guard hold(lock);
        if (!told.insert(at).second) return;
        const std::size_t item = own[at];
        (what == Said::Done ? summary.done : summary.failed) += 1;
        say(line);
        for (const std::size_t copy : copies[item]) {
            const stdfs::path& to = *items[copy].out;
            const std::string name = fs::to_text(items[copy].program.filename());
            try {
                if (what != Said::Done) throw UsageError("the same file, not decompiled either");
                for (const stdfs::path& file : written) stdfs::copy_file(file, to.parent_path() / file.filename(), stdfs::copy_options::overwrite_existing);
                ++summary.done, ++summary.copies;
                say(name + ": the same file as " + fs::to_text(items[item].program) + " -> " + fs::to_text(to.parent_path()));
            } catch (const std::exception& e) {   // isolation boundary: one copy
                ++summary.failed;
                say(name + ": " + e.what());
            }
        }
    };
    Reports reports(items, finished);
    const int most = options.at_once > 0 ? options.at_once : side_by_side(config);
    const auto at_once = static_cast<std::size_t>(std::max(1, std::min(most, static_cast<int>(own.size()))));
    // The engine's processes, all workers' together: a program alone at the end still gets every processor.
    const int engines = options.at_once > 0 ? options.at_once : std::max(static_cast<int>(at_once), parallel::workers(parallel::for_engines(config.worker_policy())));
    std::atomic<int> number{0};
    // One place of the run: a worker, and another when that one ended with programs left.
    const auto place = [&] {
        for (int without = 0; without < 3;) {   // (workers in a row that ended without a program finished or begun: something is wrong with starting them)
            Reports::Reading reading{hand.file("said" + std::to_string(number++) + ".txt"), 0, std::nullopt, false};
            fs::write_text(reading.file, "");
            std::atomic<bool> ended{false};
            jobs::WorkerResult result;
            std::thread running([&] {
                try {
                    result = launcher.run(kKind, {fs::to_text(hand.file("in.txt")), fs::to_text(reading.file), fs::to_text(claims), std::to_string(engines),
                                                   fs::to_text(hand.file("new.txt"))});
                } catch (const Error& e) {
                    log::warn(std::string("decompile: a worker did not start: ") + e.what());
                    result.exit_code = 1;
                }
                ended = true;
            });
            while (!ended) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                reports.read(reading);
            }
            running.join();
            reports.read(reading);
            if (reading.no_more) return;
            if (reading.at) {
                const stdfs::path& program = items[own[*reading.at]].program;
                finished(*reading.at, Said::Failed, fs::to_text(program.filename()) + ": the program decompiling it stopped (" + std::to_string(result.exit_code) + ")", {});
            }
            without = reading.read == 0 ? without + 1 : 0;
        }
    };
    {
        std::vector<std::thread> places;
        for (std::size_t i = 1; i < at_once; ++i) places.emplace_back(place);
        place();
        for (std::thread& t : places) t.join();
    }
    for (std::size_t at = 0; at < own.size(); ++at)   // (no worker could be started for it)
        finished(at, Said::Failed, fs::to_text(items[own[at]].program.filename()) + ": not decompiled", {});
    return summary;
}

void register_worker_kind(jobs::WorkerKinds& kinds) { kinds.add(std::string(kKind), worker); }

}  // namespace cb::engine::decompile_many
