// main() of cb_tests: runs every registered test (see testing.hpp for the options).
#include "core/testing.hpp"
#include "core/sys.hpp"
#include "decompile/capstone_provider.hpp"
#include "store/judge_seat.hpp"

int main(int argc, char** argv) {
    cb::sys::use_utf8_console();
    cb::decompile::install_capstone_provider();   // the Capstone API on CodeBreaker's own disassembler
    cb::store::take_judge_seat();                // its tests judge in this process
    return cb::testing::run_all(argc, argv);
}
