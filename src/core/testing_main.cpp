// main() of cb_tests: runs every registered test (see testing.hpp for the options).
#include "core/testing.hpp"
#include "core/sys.hpp"
#include "decompile/capstone_x86_provider.hpp"

int main(int argc, char** argv) {
    cb::sys::use_utf8_console();
    cb::decompile::install_capstone_x86();   // the Capstone API's x86 on CodeBreaker's own disassembler
    return cb::testing::run_all(argc, argv);
}
