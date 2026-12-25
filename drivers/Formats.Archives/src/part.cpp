// part.cpp -- what Formats.Archives brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "formats/cab_command.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"cab", "cab list|extract|create ...", "Microsoft cabinet files"},
};

void introduce(Commands& commands, const Surroundings& /*around*/) {
    commands.set("cab", [](std::span<const std::string> args) -> int { return formats::cab::run_command(args); });
}

}  // namespace

extern const Part Formats_Archives;
const Part Formats_Archives{"Formats.Archives", kDocs, introduce};

}  // namespace cb::parts
