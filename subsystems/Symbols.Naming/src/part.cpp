// part.cpp -- what Symbols.Naming brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "naming/identify.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"identify", "identify <module>", "runtime-library functions of a module, and what built it"},
};

void introduce(Commands& commands, const Surroundings& around) {
    commands.set(naming::identify::command(symbols::Environment{around.corpus.get(), &around.config}));
}

}  // namespace

extern const Part Symbols_Naming;
const Part Symbols_Naming{"Symbols.Naming", kDocs, introduce};

}  // namespace cb::parts
