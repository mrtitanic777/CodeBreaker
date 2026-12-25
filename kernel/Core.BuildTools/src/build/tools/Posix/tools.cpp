// build/tools/Posix/tools.cpp -- see tools.hpp: the tools' file layers are Win32, so there are none here yet.
#include "build/tools.hpp"
#include "core/error.hpp"

namespace cb::build::tools {

bool available() { return false; }

std::string_view compilers_identity() { return {}; }

Run compile(Compiler, const std::vector<std::string>&, const std::filesystem::path&, const Environment&, x86cc::BodySource*) {
    throw Error("x86cc: the in-process compilers are built on Windows only");
}

Run link(const std::vector<std::string>&, const std::filesystem::path&, const Environment&) {
    throw Error("x86link: the in-process linker is built on Windows only");
}

void abandon_link() {}

}  // namespace cb::build::tools
