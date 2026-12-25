// engine/judge_program.cpp -- see judge_program.hpp.
#include "engine/judge_program.hpp"

#include <chrono>
#include <condition_variable>
#include <format>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "engine/lane_kit.hpp"
#include "engine/pipeline_world.hpp"

namespace cb::engine {

namespace stdfs = std::filesystem;
namespace rc = verify::reconstruct;
using Clock = std::chrono::steady_clock;

namespace {

constexpr std::string_view kKind = "judge-module";
constexpr auto kTold = std::chrono::milliseconds(100);   // how often a step is told, and looked for

std::int64_t milliseconds(double seconds) { return static_cast<std::int64_t>(seconds * 1000); }

std::string answer_of(const rc::Outcome& o) {
    jobs::TokenWriter out;
    out.text("judged").text(o.sha).text(o.profile).text(o.name);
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
    const std::string checkout = in.text(), state = in.text(), module = in.text();
    const bool workers = in.integer() != 0;
    const fs::ScopedEnv same_state("CB_STATE", state);   // (the store the asking program reads, whatever told it where)
    std::string answer;
    try {
        pipeline::World world(pipeline::Environment{.config = config::Config::load(fs::from_text(checkout)), .corpus = nullptr, .workers = workers});
        rc::Services services = world.reconstructor().services();
        std::ofstream steps(folder / "steps.txt", std::ios::app);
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
            return stdfs::exists(folder / "stop", ec);
        };
        const rc::Reconstructor judge(std::move(services));
        const stdfs::path made = folder / "made.txt", path = fs::from_text(module);
        std::error_code ec;
        answer = answer_of(stdfs::exists(made, ec) ? judge.judge(path, rc::Made::read(fs::read_text(made))) : judge.run(path));
    } catch (const rc::Stopped&) {
        answer = jobs::TokenWriter().text("stopped").str();
    } catch (const std::exception& e) {   // isolation boundary: the asking program is told
        answer = jobs::TokenWriter().text("failed").text(e.what()).str();
    }
    fs::write_text(folder / "answer.txt", answer);
    return 0;
}

// Reads the judge's steps as it writes them and passes them on; asks it to stop.
class Listener {
public:
    Listener(const stdfs::path& folder, const rc::Services& services) : folder_(folder), services_(services), thread_([this] { listen(); }) {}
    ~Listener() {
        {
            const std::lock_guard hold(lock_);
            done_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

private:
    void listen() {
        std::unique_lock hold(lock_);
        for (bool last = false; !last;) {
            last = wake_.wait_for(hold, kTold, [&] { return done_; });
            tell();
            if (!stopping_ && !last && services_.stop && services_.stop()) {
                stopping_ = true;
                fs::write_text(folder_ / "stop", "");
            }
        }
    }
    // The lines written since; one still being written is left for the next time.
    void tell() {
        std::ifstream in(folder_ / "steps.txt", std::ios::binary);
        in.seekg(static_cast<std::streamoff>(read_));
        for (std::string line; std::getline(in, line) && !in.eof();) {
            read_ += line.size() + 1;
            std::istringstream words(line);
            int step = 0;
            std::size_t done = 0, total = 0;
            if (words >> step >> done >> total && services_.progress) services_.progress(static_cast<rc::Step>(step), done, total);
        }
    }

    stdfs::path folder_;
    const rc::Services& services_;
    std::mutex lock_;
    std::condition_variable wake_;
    bool done_ = false, stopping_ = false;
    std::size_t read_ = 0;
    std::thread thread_;   // (last: it uses the others)
};

}  // namespace

stdfs::path judge_program() {
    const std::string name = fs::program_file("Judge");
    std::error_code ec;
    if (const std::optional<std::string> bin = env::get("CB_DECOMPILER_BIN")) {
        if (const stdfs::path there = fs::from_text(*bin) / name; stdfs::is_regular_file(there, ec)) return there;
    }
    return fs::executable_path().parent_path() / name;
}

rc::Outcome judge_in_program(const config::Config& config, const stdfs::path& module, const rc::Made* made, const rc::Services& services, bool workers) {
    const stdfs::path program = judge_program();
    std::error_code ec;
    if (!stdfs::is_regular_file(program, ec))
        throw ToolError("Judge", 0, "", std::format("{} is missing: it is the program that judges, and comes with CodeBreaker", fs::to_text(program)));
    const jobs::Handover hand("judge-module");
    jobs::TokenWriter job;
    job.text(fs::to_text(config.checkout_root())).text(fs::to_text(stdfs::absolute(config.state()))).text(fs::to_text(stdfs::absolute(module))).integer(workers ? 1 : 0);
    hand.write("job.txt", job.str());
    if (made) hand.write("made.txt", made->written());
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(program), std::string(jobs::kWorkerFlag), std::string(kKind), fs::to_text(hand.path())};
    spec.out = process::Capture::Discard;
    spec.err = process::Capture::Inherit;
    process::ProcessResult result;
    {
        const Listener listener(hand.path(), services);
        result = process::run(spec);
    }
    std::string text;
    if (stdfs::exists(hand.file("answer.txt"), ec)) text = hand.read("answer.txt");
    if (result.exit_code != 0 || text.empty())
        throw ToolError("Judge", result.exit_code, "", std::format("{}: the judge stopped before it answered; nothing was recorded", fs::to_text(module.filename())));
    jobs::TokenReader answer(text);
    const std::string said = answer.text();
    if (said == "stopped") throw rc::Stopped();
    if (said == "failed") throw ToolError("Judge", 0, "", answer.text());
    rc::Outcome outcome = outcome_of(answer);
    if (services.log) services.log(outcome.line());
    return outcome;
}

void register_judge_kinds(jobs::WorkerKinds& kinds) {
    LaneKit::register_worker_kinds(kinds);   // (the copies of itself it starts to judge on every processor)
    kinds.add(std::string(kKind), judge_module);
}

}  // namespace cb::engine
