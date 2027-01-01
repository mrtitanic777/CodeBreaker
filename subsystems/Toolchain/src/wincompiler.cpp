// wincompiler.cpp -- see wincompiler.hpp.
#include "toolchain/wincompiler.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <system_error>

#include "core/fs.hpp"
#include "toolchain/old_names.hpp"

namespace cb::toolchain::wincompiler {

namespace stdfs = std::filesystem;

namespace {

constexpr std::array<std::string_view, 4> kTools = {kCompiler16, kCompiler32, kAssembler, kLinker};

stdfs::path program_of(std::string_view name) { return stdfs::path(std::string(name) + ".exe"); }

}  // namespace

stdfs::path compiler(Target target) { return program_of(target == Target::Win16 ? kCompiler16 : kCompiler32); }
stdfs::path assembler() { return program_of(kAssembler); }
stdfs::path linker() { return program_of(kLinker); }

bool can_start(const stdfs::path& program) {
    std::error_code ec;
    if (stdfs::is_regular_file(program, ec)) return true;
    if (program.has_parent_path()) return false;
    const std::string stem = fs::to_text(program.stem());
    return std::ranges::find(kTools, old_names::tool_today(stem)) != kTools.end();
}

}  // namespace cb::toolchain::wincompiler
