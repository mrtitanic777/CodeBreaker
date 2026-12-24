// The host of observe's worker processes, for the tests of running a module's functions apart: it is the program the launcher starts (codebreaker.exe
// registers the same kind at the top of its main, with its own way of preparing a Setting).
#include "decompile/capstone_provider.hpp"
#include "engine/analysis/observe.hpp"
#include "jobs/workers.hpp"

int main(int argc, char** argv) {
    cb::decompile::install_capstone_provider();   // the Capstone API on CodeBreaker's own disassembler, as codebreaker.exe's main does
    cb::jobs::WorkerKinds kinds;
    cb::engine::analysis::observe::register_worker_kinds(kinds, {});   // (no environment: the emulator's defaults, as the tests' Setting has)
    if (const std::optional<int> rc = cb::jobs::run_as_worker(kinds, argc, argv)) return *rc;
    return 99;   // run directly (not as a worker): nothing to do
}
