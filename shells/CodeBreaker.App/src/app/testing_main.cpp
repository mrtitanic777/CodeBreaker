// main() of cb_tests: runs every registered test (see testing.hpp for the options). CB_TEST_CRASH_TRACE=1: a crash
// writes where it happened (the test that uses the stack up ends the run then: the trace needs some).
#include "core/crash_trace.hpp"
#include "core/env.hpp"
#include "core/testing.hpp"
#include "core/sys.hpp"
#include "decompile/capstone_provider.hpp"
#include "engine/lane_kit.hpp"
#include "store/judge_seat.hpp"

int main(int argc, char** argv) {
    cb::sys::use_utf8_console();
    if (cb::env::flag("CB_TEST_CRASH_TRACE")) cb::crash_trace::on();
    cb::decompile::install_capstone_provider();   // the Capstone API on CodeBreaker's own disassembler
    cb::engine::install_lane_makers();
    cb::store::take_judge_seat();                // its tests judge in this process
    cb::testing::set_repository(std::filesystem::path(CB_SOURCE_DIR).parent_path());   // (CB_SOURCE_DIR is <repository>/src)
    return cb::testing::run_all(argc, argv);
}
