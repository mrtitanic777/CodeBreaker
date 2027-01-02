// engine/judge_program.cpp -- see judge_program.hpp.
#include "engine/judge_program.hpp"

#include <array>
#include <chrono>
#include <format>
#include <fstream>
#include <string>
#include <utility>

#include "CbVerify.h"
#include "base/kernel.hpp"
#include "core/env.hpp"
#include "core/log.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/parts.hpp"
#include "engine/judge_crash.hpp"
#include "engine/lane_kit.hpp"
#include "engine/lane_kit_internal.hpp"
#include "engine/pipeline_world.hpp"

namespace cb::engine {

namespace stdfs = std::filesystem;
namespace rc = verify::reconstruct;
using Clock = std::chrono::steady_clock;

namespace {

static_assert(jobs::kWorkerFlag == CB_JUDGE_FLAG);   // (what the kernel starts the judge with)
constexpr auto kTold = std::chrono::milliseconds(100);   // how often a step is told

std::int64_t milliseconds(double seconds) { return static_cast<std::int64_t>(seconds * 1000); }

std::string answer_of(const rc::Outcome& o) {
    jobs::TokenWriter out;
    out.text(o.sha).text(o.profile).text(o.name);
    for (const std::size_t n : {o.functions, o.judged, o.kept}) out.integer(static_cast<std::int64_t>(n));
    for (const double s : {o.seconds, o.decompile_seconds, o.build_seconds, o.judge_seconds}) out.integer(milliseconds(s));
    out.integer(static_cast<std::int64_t>(o.scores.size()));
    for (const auto& [cls, count] : o.scores) out.integer(static_cast<std::int64_t>(cls)).integer(count);
    return out.str();
}

rc::Outcome outcome_of(jobs::TokenReader& in) {
    rc::Outcome o;
    o.sha = in.text();
    o.profile = in.text();
    o.name = in.text();
    for (std::size_t* n : {&o.functions, &o.judged, &o.kept}) *n = static_cast<std::size_t>(in.integer());
    for (double* s : {&o.seconds, &o.decompile_seconds, &o.build_seconds, &o.judge_seconds}) *s = static_cast<double>(in.integer()) / 1000;
    for (std::int64_t n = in.integer(); n > 0; --n) {
        const auto cls = static_cast<store::Class>(in.integer());
        o.scores[cls] = in.integer();
    }
    return o;
}

// The judge's side. Arguments: the folder of the hand-over.
int judge_module(const jobs::Args& args) {
    const stdfs::path folder = fs::from_text(args.at(0));
    jobs::TokenReader in(fs::read_text(folder / "job.txt"));
    config::Config config = kit_detail::read_settings(in);
    const std::string state = in.text(), module = in.text();
    const bool workers = in.integer() != 0;
    const stdfs::path store = fs::from_text(in.text());
    const fs::ScopedEnv same_state("CB_STATE", state);   // (the store the asking program reads, whatever told it where)
    std::optional<fs::ScopedEnv> apart;
    if (in.integer() != 0) apart.emplace("CB_JUDGE_APART", "1");
    std::string answer;
    try {
        pipeline::World world(pipeline::Environment{.config = std::move(config), .corpus = nullptr, .workers = workers, .store = store});
        rc::Services services = world.reconstructor().services();
        std::ofstream steps(folder / CB_JUDGE_STEPS_FILE, std::ios::app);
        rc::Step last_step{};
        auto last = Clock::time_point{};
        services.progress = [&](rc::Step step, std::size_t done, std::size_t total) {
            if (step == last_step && done != total && Clock::now() - last < kTold) return;
            last_step = step;
            last = Clock::now();
            steps << static_cast<int>(step) << ' ' << done << ' ' << total << std::endl;
        };
        services.stop = [&] {
            std::error_code ec;
            return stdfs::exists(folder / CB_JUDGE_STOP_FILE, ec);
        };
        const rc::Reconstructor judge(std::move(services));
        answer = std::string(CB_JUDGE_JUDGED "\n") + answer_of(judge.judge(fs::from_text(module), rc::Made::read(fs::read_text(folder / "made.txt"))));
    } catch (const rc::Stopped&) {
        answer = CB_JUDGE_STOPPED;
    } catch (const std::exception& e) {   // isolation boundary: the asking program is told
        answer = std::string(CB_JUDGE_FAILED "\n") + e.what();
    }
    fs::write_text(folder / CB_JUDGE_ANSWER_FILE, answer);
    return 0;
}

// The asking side's routines, as the kernel calls them (CbVerify.h).
struct Asking {
    const rc::Services& services;
    std::string report;
};
void CB_CALL pass_step(void* context, std::uint32_t step, std::uint64_t done, std::uint64_t total) {
    const rc::Services& services = static_cast<Asking*>(context)->services;
    if (services.progress) services.progress(static_cast<rc::Step>(step), static_cast<std::size_t>(done), static_cast<std::size_t>(total));
}
std::uint32_t CB_CALL wants_stop(void* context) {
    const rc::Services& services = static_cast<Asking*>(context)->services;
    return services.stop && services.stop() ? 1 : 0;
}
void CB_CALL keep_report(void* context, const void* text, std::size_t size) {
    static_cast<Asking*>(context)->report.assign(static_cast<const char*>(text), size);
}

}  // namespace

stdfs::path judge_program() {
    const std::string name = fs::program_file("Judge");
    std::error_code ec;
    if (const std::optional<std::string> bin = env::get("CB_DECOMPILER_BIN")) {
        if (const stdfs::path there = fs::from_text(*bin) / name; stdfs::is_regular_file(there, ec)) return there;
    }
    return fs::executable_path().parent_path() / name;
}

namespace {

// Thrown where the judge's program ended by itself: one of the functions it ran stopped it.
struct JudgeStopped {
    std::uint32_t exit_code = 0;
    std::string crash;   // the file that says what it was doing, where it wrote one
};

// `apart`: the judge runs none of the functions itself, but in processes of its own.
rc::Outcome ask_judge(const config::Config& config, const stdfs::path& module, const rc::Made& made, const rc::Services& services, bool workers, const stdfs::path& store,
                      bool apart) {
    const stdfs::path program = judge_program();
    if (!parts::is_there(program))
        throw ToolError("Judge", 0, "", std::format("{} is missing: it is the program that judges, and comes with CodeBreaker", fs::to_text(program)));
    const DynLib* const core = base::kernel::core();
    if (core == nullptr) throw ToolError("Judge", 0, "", "the kernel (Core.dll), which asks the judge, is missing or does not start: it comes with CodeBreaker");
    const jobs::Handover hand(CB_JUDGE_WORK);
    jobs::TokenWriter job;
    kit_detail::write_settings(job, config);
    job.text(fs::to_text(stdfs::absolute(config.state()))).text(fs::to_text(stdfs::absolute(module))).integer(workers ? 1 : 0)
        .text(store.empty() ? std::string() : fs::to_text(stdfs::absolute(store))).integer(apart ? 1 : 0);
    hand.write("job.txt", job.str());
    hand.write("made.txt", made.written());
    const std::string judge = fs::to_text(program), folder = fs::to_text(hand.path());
    Asking asking{services, {}};
    CbJudgeRequest request{};
    request.size = sizeof request;
    request.program = judge.c_str();
    request.folder = folder.c_str();
    request.step = pass_step;
    request.stop = wants_stop;
    request.report = keep_report;
    request.context = &asking;
    std::array<char, 4096> reason{};
    switch (const CbStatus status = core->function<decltype(&VfAskJudge)>("VfAskJudge")(&request, reason.data(), reason.size())) {
        case CB_STATUS_SUCCESS: break;
        case CB_STATUS_CANCELLED: throw rc::Stopped();
        case CB_STATUS_UNSUCCESSFUL: throw ToolError("Judge", 0, "", reason.data());
        case CB_STATUS_UNHANDLED_EXCEPTION: throw JudgeStopped{static_cast<std::uint32_t>(request.exitCode), keep_crashes(hand.path(), config.state())};
        default:
            throw ToolError("Judge", request.exitCode, "", std::format("the judge could not be asked (status {:08X}): {}", static_cast<std::uint32_t>(status), reason.data()));
    }
    jobs::TokenReader answer(asking.report);
    rc::Outcome outcome = outcome_of(answer);
    if (services.log) services.log(outcome.line());
    return outcome;
}

}  // namespace

rc::Outcome judge_in_program(const config::Config& config, const stdfs::path& module, const rc::Made& made, const rc::Services& services, bool workers,
                             const stdfs::path& store) {
    JudgeStopped last;
    try {
        return ask_judge(config, module, made, services, workers, store, false);
    } catch (const JudgeStopped& stopped) {
        last = stopped;
    }
    // Once more, with the functions run apart from the judge: the one that stops its process is not run, the others are judged.
    if (workers) {
        log::warn(std::format("{}: the judge stopped before it answered; the functions are judged again, apart from it", fs::to_text(module.filename())));
        try {
            return ask_judge(config, module, made, services, workers, store, true);
        } catch (const JudgeStopped& stopped) {
            last = stopped;
        }
    }
    throw ToolError("Judge", last.exit_code, "",
                    std::format("{}: the judge stopped before it answered; nothing was recorded{}", fs::to_text(module.filename()),
                                last.crash.empty() ? std::string() : std::format("; what it was doing: {} (and the .dmp beside it)", last.crash)));
}

void register_judge_kinds(jobs::WorkerKinds& kinds) {
    LaneKit::register_worker_kinds(kinds);   // (the copies of itself it starts to judge on every processor)
    kinds.add(CB_JUDGE_WORK, judge_module);
}

}  // namespace cb::engine
