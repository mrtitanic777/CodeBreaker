// part.cpp -- what Verify.Exact brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "exact/emu/dos_run_command.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"dos-run", "dos-run [--dir D] [--save S] [--trace-calls] [--out F] <program> [args...]", "run a DOS program on CodeBreaker's own DOS executive: what it printed and wrote"},
};

void introduce(Commands& commands, const Surroundings& /*around*/) {
    commands.set(exact::emu::dos_run::command());   // (CodeBreaker's own DOS executive)
}

}  // namespace

extern const Part Verify_Exact;
const Part Verify_Exact{"Verify.Exact", kDocs, introduce};

}  // namespace cb::parts
