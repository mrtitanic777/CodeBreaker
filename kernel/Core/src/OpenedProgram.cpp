// OpenedProgram: handing a program's functions to analyses, and keeping what they make.
#include "OpenedProgram.hpp"

#include "CrashGuard.hpp"

#include "decompile/engine/governor.hh"

#include <algorithm>
#include <atomic>
#include <exception>
#include <sstream>
#include <thread>
#include <utility>

namespace Core {
namespace {

// This thread's place in the engine's account of memory and time, for one function.
struct AnalysisTurn {
    AnalysisTurn() { governor::claim_slot(); }
    ~AnalysisTurn() { governor::release_slot(); }
    AnalysisTurn(const AnalysisTurn&) = delete;
    AnalysisTurn& operator=(const AnalysisTurn&) = delete;
};

}  // namespace

OpenedProgram::OpenedProgram(std::shared_ptr<const decompiler_session::Program> program)
    : program_(std::move(program)), results_(program_->count()) {}

OpenedProgram::~OpenedProgram() = default;

std::unique_ptr<decompiler_session::Analyst> OpenedProgram::TakeAnalyst() {
    {
        std::lock_guard guard(lock_);
        if (!free_.empty()) {
            auto analyst = std::move(free_.back());
            free_.pop_back();
            return analyst;
        }
    }
    auto analyst = std::make_unique<decompiler_session::Analyst>(program_);
    std::lock_guard guard(lock_);
    ++analysts_;
    return analyst;
}

// An analysis that threw is not used again: what it holds of the function it was at is unknown. One that crashed is not even
// destroyed: its memory may not be whole.
std::string OpenedProgram::Run(std::size_t index) {
    auto analyst = TakeAnalyst();
    std::ostringstream out;
    try {
        const AnalysisTurn turn;
        struct Work {
            decompiler_session::Analyst& analyst;
            std::size_t index;
            std::ostringstream& out;
        } work{*analyst, index, out};
        const auto run = [](void* context) {
            const Work& asked = *static_cast<Work*>(context);
            asked.analyst.decompile(asked.index, asked.out);
        };
        if (const std::uint32_t crash = cb::run_guarded(run, &work); crash != 0) {
            static_cast<void>(analyst.release());
            throw AnalysisCrash{crash};
        }
    } catch (...) {
        std::lock_guard guard(lock_);
        --analysts_;
        throw;
    }
    std::lock_guard guard(lock_);
    free_.push_back(std::move(analyst));
    return std::move(out).str();
}

std::shared_ptr<const std::string> OpenedProgram::Decompile(std::size_t index) {
    {
        std::unique_lock guard(lock_);
        finished_.wait(guard, [&] { return !results_[index].running; });
        if (results_[index].text != nullptr) {
            return results_[index].text;
        }
        results_[index].running = true;
    }
    std::shared_ptr<const std::string> text;
    std::exception_ptr failure;
    try {
        text = std::make_shared<const std::string>(Run(index));
    } catch (...) {
        failure = std::current_exception();
    }
    {
        std::lock_guard guard(lock_);
        results_[index].running = false;
        results_[index].text = text;
    }
    finished_.notify_all();
    if (failure != nullptr) {
        std::rethrow_exception(failure);
    }
    return text;
}

void OpenedProgram::DecompileAll(unsigned threads) {
    const std::size_t count = program_->count();
    std::atomic<std::size_t> next{0};
    std::mutex failureLock;
    std::exception_ptr failure;
    const auto work = [&] {
        try {
            for (std::size_t i = next.fetch_add(1); i < count; i = next.fetch_add(1)) {
                Decompile(i);
            }
        } catch (...) {
            std::lock_guard guard(failureLock);
            failure = std::current_exception();
            next = count;
        }
    };
    std::vector<std::jthread> workers;
    for (std::size_t i = 1; i < std::min<std::size_t>(threads, count); ++i) {
        workers.emplace_back(work);
    }
    work();
    workers.clear();
    if (failure != nullptr) {
        std::rethrow_exception(failure);
    }
}

void OpenedProgram::Discard() {
    std::lock_guard guard(lock_);
    for (Result& result : results_) {
        result.text = nullptr;
    }
}

std::size_t OpenedProgram::DecompiledCount() {
    std::lock_guard guard(lock_);
    return static_cast<std::size_t>(std::ranges::count_if(results_, [](const Result& r) { return r.text != nullptr; }));
}

std::size_t OpenedProgram::AnalysisCount() {
    std::lock_guard guard(lock_);
    return analysts_;
}

}  // namespace Core
