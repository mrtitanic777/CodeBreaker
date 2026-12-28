// decompile/kernel_workers.cpp -- starting, asking and keeping Worker.exe's processes.
#include "decompile/kernel_workers.hpp"

#include <array>
#include <format>
#include <memory>
#include <mutex>
#include <system_error>
#include <vector>

#include "CbDecompiler.h"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "decompile/kernel_programs.hpp"

namespace cb::decompile::kernel_workers {

namespace {

// Kept without work: more than these at once are ended when their request is done.
constexpr std::size_t kIdle = 8;

// One process, asked and answering by lines (shells/Worker/README.md).
class Worker {
public:
    Worker(const std::filesystem::path& program, const std::filesystem::path& languages) : process_(process::start(spec(program, languages))) {}

    void ask(std::string_view line) { process_.write(as_bytes(std::string(line) + "\n")); }

    // The next line without its end; nullopt when the process has ended.
    std::optional<std::string> line() {
        for (;;) {
            if (const std::size_t end = kept_.find('\n', at_); end != std::string::npos) {
                std::string out = kept_.substr(at_, end - at_);
                at_ = end + 1;
                std::erase(out, '\r');
                return out;
            }
            kept_.erase(0, at_);
            at_ = 0;
            std::array<std::uint8_t, 16384> more;
            const std::size_t n = process_.read(process::Process::Stream::Out, more);
            if (n == 0) return std::nullopt;
            kept_ += as_text(ByteView(more.data(), n));
        }
    }

private:
    static process::ProcessSpec spec(const std::filesystem::path& program, const std::filesystem::path& languages) {
        process::ProcessSpec s;
        s.argv = {fs::to_text(program), fs::to_text(languages), std::to_string(kernel_programs::kMemoryMegabytes),
                  std::to_string(kernel_programs::kSecondsPerFunction)};
        s.err = process::Capture::Discard;
        return s;
    }

    process::Process process_;
    std::string kept_;
    std::size_t at_ = 0;
};

struct Idle {
    std::mutex lock;
    std::filesystem::path program, languages;
    std::vector<std::unique_ptr<Worker>> workers;
};

Idle& idle() {
    static Idle* const only = new Idle;   // (never destroyed: the workers end when this process does, their input closing)
    return *only;
}

std::unique_ptr<Worker> take(const std::filesystem::path& program, const std::filesystem::path& languages) {
    {
        Idle& i = idle();
        const std::lock_guard hold(i.lock);
        if (!i.workers.empty() && i.program == program && i.languages == languages) {
            auto worker = std::move(i.workers.back());
            i.workers.pop_back();
            return worker;
        }
    }
    return std::make_unique<Worker>(program, languages);
}

void give_back(std::unique_ptr<Worker> worker, const std::filesystem::path& program, const std::filesystem::path& languages) {
    std::vector<std::unique_ptr<Worker>> others;   // (ended after the lock is let go)
    Idle& i = idle();
    const std::lock_guard hold(i.lock);
    if (i.program != program || i.languages != languages) {
        others.swap(i.workers);
        i.program = program;
        i.languages = languages;
    }
    if (i.workers.size() < kIdle) i.workers.push_back(std::move(worker));
    else others.push_back(std::move(worker));
}

enum class End { Done, Refused, Died };

void leave_out(Made& made, Va va) {
    made.notes += std::format("\n[decompiler died on {:x}; left out]\n", va);
    made.whole = false;
}

// Asks one worker for the functions in `left`; each one answered is taken out of it. `at`: the one it is working on.
End ask(Worker& worker, const Request& request, std::vector<Va>& left, std::optional<Va>& at, Made& made, const std::function<void()>& finished) {
    const std::uint32_t options = (request.structures ? CB_PROGRAM_STRUCTURES : 0) | (request.l2 ? CB_PROGRAM_L2 : 0) | (request.frame16 ? CB_PROGRAM_FRAME16 : 0);
    try {
        worker.ask(std::format("open {} {} {}", options, request.max_instructions, fs::to_text(request.description)));
        const std::optional<std::string> opened = worker.line();
        if (!opened) return End::Died;
        if (*opened != "opened") return End::Refused;
        std::string line = "decompile";
        for (const Va va : left) line += std::format(" {:x}", va);
        worker.ask(line);
        for (;;) {
            const std::optional<std::string> answer = worker.line();
            if (!answer) return End::Died;
            if (*answer == "done") return End::Done;
            if (answer->starts_with("at ")) {
                const std::optional<Va> va = text::parse_int<Va>(std::string_view(*answer).substr(3), 16);
                if (!va) return End::Died;
                at = *va;
                continue;
            }
            if (!at) return End::Died;
            if (*answer == "lost") {
                leave_out(made, *at);
            } else if (answer->starts_with("text ")) {
                const std::optional<std::size_t> lines = text::parse_int<std::size_t>(std::string_view(*answer).substr(5));
                if (!lines) return End::Died;
                std::string text;
                for (std::size_t n = 0; n < *lines; ++n) {
                    const std::optional<std::string> one = worker.line();
                    if (!one) return End::Died;   // (cut short: this function is the one it died on)
                    text += *one;
                    text += '\n';
                }
                made.text += text;
            } else {
                return End::Died;
            }
            std::erase(left, *at);
            at.reset();
            if (finished) finished();
        }
    } catch (const ToolError&) {   // (its input is closed: it has ended)
        return End::Died;
    } catch (const IoError&) {
        return End::Died;
    }
}

}  // namespace

std::optional<std::filesystem::path> worker_for(const std::filesystem::path& program) {
    if (!kernel_programs::may_replace(program)) return std::nullopt;
    const std::filesystem::path worker = program.parent_path() / fs::program_file("Worker");
    std::error_code ec;
    return std::filesystem::is_regular_file(worker, ec) ? std::optional(worker) : std::nullopt;
}

std::optional<Made> decompile(const std::filesystem::path& worker, const std::filesystem::path& languages, const Request& request,
                              std::span<const Va> wanted, const std::function<void()>& finished) {
    Made made;
    std::vector<Va> left(wanted.begin(), wanted.end());
    while (!left.empty()) {
        std::unique_ptr<Worker> process;
        try {
            process = take(worker, languages);
        } catch (const ToolError&) {
            return std::nullopt;
        }
        std::optional<Va> at;
        const End end = ask(*process, request, left, at, made, finished);
        if (end == End::Done) {
            give_back(std::move(process), worker, languages);
            return made;
        }
        if (end == End::Refused || !at) return std::nullopt;   // (it ended before any function: no worker will do better)
        leave_out(made, *at);   // (as when decompiler.exe dies on a function)
        std::erase(left, *at);
        if (finished) finished();
    }
    return made;
}

void end_idle() {
    std::vector<std::unique_ptr<Worker>> ending;   // (ended after the lock is let go)
    Idle& i = idle();
    const std::lock_guard hold(i.lock);
    ending.swap(i.workers);
}

}  // namespace cb::decompile::kernel_workers
