// part.cpp -- what Verify.Translate brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "conform/conform.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"translate", "translate conform [--backend ID] [--construct NAME] [--lang LANG] [--jobs N] [--refresh] [--details] [--report FILE] [--list] [--freeze]", "the translator's conformance suite: each program of the corpus (one per language construct, frozen as L2 with its reference output) through each back end of the registry, built with the target's own toolchain, run and compared; a matrix of agrees / refused / wrong / no-compile / not-wired"},
};

void introduce(Commands& commands, const Surroundings& around) {
    commands.set(translate::conform::command(translate::conform::Environment{around.config}));
}

}  // namespace

extern const Part Verify_Translate;
const Part Verify_Translate{"Verify.Translate", kDocs, introduce};

}  // namespace cb::parts
