// engine/lane_kit_workers.cpp -- judging and building in worker processes (see lane_kit.hpp).
//
// Unicorn keeps state per process and cb::emulate serialises every call into it, so judging on threads never uses more than about one core. The
// reconstruction path therefore offers `Services::judge_batch`: here the names to judge are shared out over worker processes of the host program
// (jobs/workers.hpp), each of which makes its own kit, opens the build that is handed over (Built::handed) and judges its share.
// What travels in files is a line of tokens each way.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <optional>
#include <thread>

#include "core/error.hpp"
#include "core/env.hpp"
#include "core/file_lock.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/parallel.hpp"
#include "engine/judge_crash.hpp"
#include "engine/lane_kit_internal.hpp"
#include "engine/lane_registry.hpp"
#include "jobs/workers.hpp"

namespace cb::engine {

namespace stdfs = std::filesystem;
using namespace kit_detail;

namespace {

// A share must be worth a process: starting one and making the module again costs a few seconds.
constexpr std::size_t kNamesPerShare = 4;
// How many processes one share may use up, one after the other, where functions stop them.
constexpr int kTurns = 20;

int kit_judge_share(const jobs::Args& args) {
    jobs::TokenReader in(fs::read_text(fs::from_text(args.at(0))));
    config::Config config = read_settings(in);
    const std::string lane_name = in.text();
    const stdfs::path module = fs::from_text(in.text());
    std::vector<std::string> names;
    for (std::int64_t n = in.integer(); n > 0; --n) names.push_back(in.text());
    const std::string handed = in.text();
    const auto t0 = std::chrono::steady_clock::now();
    const bool trace = env::flag("CB_LANE_KIT_TRACE");
    const auto since = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    LaneKit kit(std::move(config));
    const std::shared_ptr<const verify::lanes::Kind> lane = kit.lane_named(lane_name);
    if (!lane) throw UsageError("worker: no lane '" + lane_name + "' is set up here");
    const verify::lanes::Built built = lane->reopen(handed, module);   // (the asking program's build: one made again here could lack functions it has)
    const std::set<std::string_view> have(built.items.begin(), built.items.end());
    if (trace) std::fprintf(stderr, "judge share: %zu names, the build opened after %.2f s\n", names.size(), since());
    // The workers of one batch share its names: each takes the next one nobody has (a ticket of `claims` is the claim), so a worker that is given
    // quick functions takes more of them and all finish together.
    std::optional<file_lock::Tickets> claims;
    if (args.size() > 2) claims.emplace(fs::from_text(args.at(2)));
    // Each answer is written as it is reached, after the name alone as it is begun: a function that stops the process costs itself, not the share.
    std::ofstream answers(fs::from_text(args.at(1)), std::ios::binary);
    std::size_t in_turn = 0;
    const auto next = [&] { return claims ? static_cast<std::size_t>(claims->next()) : in_turn++; };
    for (std::size_t i = next(); i < names.size(); i = next()) {
        const std::string& name = names[i];
        jobs::TokenWriter begun;
        begun.text(name);
        answers << begun.str() << ' ' << std::flush;
        store::Judgement j = store::not_run();
        if (have.contains(name)) {
            try {
                j = built.judge(name);
            } catch (const std::exception& e) {   // isolation boundary: one function of a share
                log::warn(std::format("worker: judging {} failed: {}", name, e.what()));
            }
        }
        if (trace) std::fprintf(stderr, "judge share: %s %s at %.2f s\n", name.c_str(), std::string(store::word(j.verdict)).c_str(), since());
        jobs::TokenWriter out;
        out.text(store::word(j.verdict)).text(j.reason).integer(static_cast<std::int64_t>(j.limits.size()));
        for (const std::string& limit : j.limits) out.text(limit);
        out.text(j.detail).integer(j.within ? 1 : 0);
        answers << out.str() << ' ' << std::flush;
    }
    answers.close();
    if (!answers) throw IoError(fs::from_text(args.at(1)), 0, "the answers could not be written");
    if (trace) std::fprintf(stderr, "judge share: done after %.2f s\n", since());
    return 0;
}

}  // namespace

void kit_detail::write_settings(jobs::TokenWriter& out, const config::Config& config) {
    const std::map<std::string, std::string> found = config.found_on_host();
    out.text(fs::to_text(config.checkout_root())).integer(static_cast<std::int64_t>(found.size()));
    for (const auto& [key, value] : found) out.text(key).text(value);
}

config::Config kit_detail::read_settings(jobs::TokenReader& in) {
    config::Config config = config::Config::load(fs::from_text(in.text()));
    std::map<std::string, std::string> found;
    for (std::int64_t n = in.integer(); n > 0; --n) {
        std::string key = in.text();
        found.insert_or_assign(std::move(key), in.text());
    }
    config.take_found(found);
    return config;
}

namespace {
std::atomic<bool> g_hosting{false};
}

int host_main_hook(int argc, char** argv) {
    jobs::WorkerKinds kinds;
    LaneKit::register_worker_kinds(kinds);
    if (const std::optional<int> code = jobs::run_as_worker(kinds, argc, argv)) return *code;
    g_hosting = true;
    return -1;
}

bool hosting_workers() { return g_hosting.load(); }

void LaneKit::register_worker_kinds(jobs::WorkerKinds& kinds) {
    register_all_lanes();   // (the platform lanes, in the table of engine/lane_registry.hpp: the host and its workers make the same registrations)
    kinds.add("lane-judge", kit_judge_share);
    if (const LaneMakers* makers = lane_makers()) makers->workers(kinds);
}

void LaneKit::set_worker_launcher(jobs::WorkerLauncher launcher) { impl_->launcher = std::move(launcher); }

std::optional<std::map<std::string, store::Judgement>> LaneKit::judge_apart(const verify::reconstruct::Services::JudgeBatch& batch) {
    if (!impl_->launcher || !impl_->launcher->enabled()) return std::nullopt;
    if (batch.built.handed.empty()) return std::nullopt;
    // Only the lanes that run Unicorn have a lock to get round; the real-mode and cartridge lanes compare images or run CodeBreaker's own interpreters
    // (cheap, and a worker would assemble the whole program again for nothing).
    const std::string_view kind = batch.kind.name();
    if (kind != "pe" && kind != "ne" && kind != "le" && kind != "powerpc" && kind != "win64") return std::nullopt;
    const std::size_t workers =static_cast<std::size_t>(parallel::workers(impl_->config.worker_policy()));
    // (a judge that was stopped by one of the functions is started again with this: it only hands out, and a process that stops is followed by another)
    const bool apart = env::flag("CB_JUDGE_APART");
    const std::size_t shares = std::max<std::size_t>(apart ? 1 : 0, std::min(workers, batch.names.size() / kNamesPerShare));
    if (shares < 2 && !apart) return std::nullopt;   // (too few to share out: the caller's threads judge)
    // One hand-over for the batch: the names, and the tickets the workers claim them by (see kit_judge_share).
    jobs::Handover hand("judge");
    jobs::TokenWriter in;
    write_settings(in, impl_->config);
    in.text(std::string(batch.kind.name())).text(fs::to_text(batch.module))
        .integer(static_cast<std::int64_t>(batch.names.size()));
    for (const std::string& n : batch.names) in.text(n);
    in.text(batch.built.handed);
    hand.write("in.txt", in.str());
    const stdfs::path claims = hand.file("claims");
    file_lock::Tickets::make(claims);
    file_lock::Tickets mine(claims);
    std::vector<std::thread> running;
    const auto answers_of = [&](std::size_t share, int turn) { return std::format("out{}_{}.txt", share, turn); };
    for (std::size_t s = 0; s < shares; ++s) {
        running.emplace_back([&, s] {
            try {
                for (int turn = 0; turn < (apart ? kTurns : 1); ++turn)
                    if (impl_->launcher->run("lane-judge", {fs::to_text(hand.file("in.txt")), fs::to_text(hand.file(answers_of(s, turn))), fs::to_text(claims)}).ok()) break;
            } catch (const Error& e) {
                log::warn(std::format("reconstruct: a judging worker did not start: {}", e.what()));
            }
        });
    }
    // The parent judges too, from the build it has open (the workers are still opening theirs), taking names from the same claims.
    std::map<std::string, store::Judgement> out;
    const auto next = [&]() -> std::uint64_t {
        try {
            return mine.next();
        } catch (const Error& e) {   // (the workers are waited for all the same)
            log::warn(std::format("reconstruct: {}", e.what()));
            return batch.names.size();
        }
    };
    for (std::uint64_t i = apart ? batch.names.size() : next(); i < batch.names.size(); i = next()) {
        try {
            out.emplace(batch.names[i], batch.built.judge(batch.names[i]));
        } catch (const std::exception& e) {   // isolation boundary: one function
            log::warn(std::format("reconstruct: judging {} failed: {}", batch.names[i], e.what()));
            out.emplace(batch.names[i], store::not_run());
        }
    }
    for (std::thread& t : running) t.join();
    if (const std::string crash = keep_crashes(hand.path(), impl_->config.state()); !crash.empty())
        log::warn(std::format("reconstruct: a judging worker crashed; what it was doing: {} (and the .dmp beside it)", crash));
    for (std::size_t s = 0; s < shares; ++s)
        for (int turn = 0; turn < kTurns; ++turn) {
            std::error_code ec;
            if (!stdfs::exists(hand.file(answers_of(s, turn)), ec)) break;
            try {
                jobs::TokenReader answer(hand.read(answers_of(s, turn)));
                while (answer.remaining() > 0) {
                    const std::string name = answer.text();
                    if (answer.remaining() == 0) {
                        log::warn(std::format("reconstruct: judging {} stopped the process that did it", name));
                        out.emplace(name, store::not_run());
                        break;
                    }
                    store::Judgement j;
                    j.verdict = store::parse_verdict(answer.text()).value_or(store::Verdict::Inconclusive);
                    j.reason = answer.text();
                    for (std::int64_t k = answer.integer(); k > 0; --k) j.limits.push_back(answer.text());
                    j.detail = answer.text();
                    j.within = answer.integer() != 0;
                    out.emplace(name, std::move(j));
                }
            } catch (const Error& e) {
                log::warn(std::format("reconstruct: a judging worker's answer did not read: {}", e.what()));
            }
        }
    return out;
}

std::optional<build::module::Built> LaneKit::build_apart(const std::string& module, const std::optional<stdfs::path>& outdir, bool call) {
    if (!impl_->launcher || !impl_->launcher->enabled()) return std::nullopt;
    const std::optional<stdfs::path> found = impl_->corpus->retail(module);
    if (!found) return std::nullopt;
    jobs::Handover hand("build");
    jobs::TokenWriter in;
    write_settings(in, impl_->config);
    in.text(module).text(outdir ? fs::to_text(*outdir) : std::string()).integer(call ? 1 : 0);
    hand.write("in.txt", in.str());
    const jobs::WorkerResult r = impl_->launcher->run("lane-build", {fs::to_text(hand.file("in.txt")), fs::to_text(hand.file("out.txt"))});
    std::string answer;
    try {
        answer = hand.read("out.txt");
    } catch (const Error&) {
    }
    if (!r.ok() || answer.empty()) throw ToolError("build worker", r.exit_code, "", std::format("{}: the build stopped", module));
    const std::optional<base::Lane> lane = impl_->corpus->lane(*found);
    build::module::Built b(*found, lane ? std::optional<std::string>(*lane == base::Lane::Ne ? "ne" : *lane == base::Lane::Pe ? "pe" : *lane == base::Lane::Le ? "le" : "dos") : std::nullopt);
    jobs::TokenReader t(answer);
    b.carried_report = t.text();
    if (const std::string image = t.text(); !image.empty()) b.image = fs::from_text(image);
    if (const std::string folder = t.text(); !folder.empty()) b.folder = fs::from_text(folder);
    for (std::int64_t n = t.integer(); n > 0; --n) {
        std::string k = t.text();
        b.gated.insert_or_assign(std::move(k), t.text());
    }
    for (std::int64_t n = t.integer(); n > 0; --n) {
        std::string k = t.text();
        b.rejected.insert_or_assign(std::move(k), t.text());
    }
    for (std::int64_t n = t.integer(); n > 0; --n) b.placed_c.insert(t.text());
    for (std::int64_t n = t.integer(); n > 0; --n) b.moved_c.insert(t.text());
    return b;
}

}  // namespace cb::engine
