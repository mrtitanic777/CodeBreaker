// part.cpp -- what Formats.Windows brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "formats/upx_command.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"unpack", "unpack list FILE | unpack [extract] FILE [OUT]", "a Windows program packed by UPX, unpacked as `upx -d` gives it back (into OUT, FILE.d by default)"},
};

void introduce(Commands& commands, const Surroundings& /*around*/) {
    commands.set("unpack", [](std::span<const std::string> args) -> int { return formats::upx::run_command(args); });
}

}  // namespace

extern const Part Formats_Windows;
const Part Formats_Windows{"Formats.Windows", kDocs, introduce};

}  // namespace cb::parts
