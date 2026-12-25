// part.cpp -- what Invert brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "exact/command.hpp"
#include "invert/draft_model.hpp"
#include "invert/production.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"invert", "invert <16-bit module>", "read functions back into the source their compiler was given (compiler models)"},
    {"exact", "exact <module> ...", "exact recovery: a module's functions rebuilt to the original's bytes"},
};

void introduce(Commands& commands, const Surroundings& around) {
    // the inverse models (Microsoft C 6, MSVC 2, early C) and the module pass, with the period compilers
    commands.later_runner("invert", [around] { return invert::command::runner(invert::command::production(around.config, around.corpus)); });
    // the exact-match stages (toolchains, library, carve, names, ledger, draft, ...), whose drafts these models make
    commands.set("exact", exact::command::runner(exact::command::Environment{around.config, invert::draft_model::inverse_model_named}));
}

}  // namespace

extern const Part Invert;
const Part Invert{"Invert", kDocs, introduce};

}  // namespace cb::parts
