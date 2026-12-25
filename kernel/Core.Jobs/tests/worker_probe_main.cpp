// A tiny program for the worker tests: it is the "host" the launcher starts, with a few kinds of share.
#include <chrono>
#include <stdexcept>
#include <thread>

#include "core/fs.hpp"
#include "core/sys.hpp"
#include "jobs/workers.hpp"

using namespace cb;

int main(int argc, char** argv) {
    jobs::WorkerKinds kinds;
    // exit with the number it is given
    kinds.add("exit", [](const jobs::Args& a) { return std::stoi(a.at(0)); });
    // read the hand-over file `in`, write the integer and the text back doubled to `out`
    kinds.add("double", [](const jobs::Args& a) {
        jobs::TokenReader in(fs::read_text(a.at(0)));
        const std::int64_t n = in.integer();
        const std::string s = in.text();
        jobs::TokenWriter out;
        out.integer(n * 2).text(s + s);
        fs::write_text(a.at(1), out.str());
        return 0;
    });
    // a share that throws
    kinds.add("throw", [](const jobs::Args&) -> int { throw std::runtime_error("the share failed"); });
    // a worker the guest crashed: the process dies with an access-violation code
    kinds.add("crash", [](const jobs::Args&) -> int {
        sys::die_of_access_violation();
    });
    // a share that never ends
    kinds.add("sleep", [](const jobs::Args&) {
        std::this_thread::sleep_for(std::chrono::minutes(5));
        return 0;
    });
    // a worker that starts a worker, as the judge starts the decompiler: exit with the number that one ended with
    kinds.add("again", [](const jobs::Args& a) {
        const jobs::WorkerLauncher self = jobs::WorkerLauncher::for_this_program();
        return static_cast<int>(self.run(a.at(0), jobs::Args(a.begin() + 1, a.end())).exit_code);
    });
    // hold a file open, shared with nobody, and never end
    kinds.add("hold", [](const jobs::Args& a) {
        std::FILE* const held = sys::create_file(fs::from_text(a.at(0)));
        std::this_thread::sleep_for(std::chrono::minutes(5));
        return held == nullptr ? 1 : 0;
    });
    if (const std::optional<int> rc = jobs::run_as_worker(kinds, argc, argv)) return *rc;
    return 99;   // run directly (not as a worker): nothing to do
}
