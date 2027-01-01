// toolchain/old_names.hpp -- the names of Open Watcom's that CodeBreaker's own tools had, where something outside this program may still say them.
// Each has a new name beside it. All of them are here and nowhere else: when this file goes, each line that no longer compiles is one to delete.
//
// Not here, since only the settings read them: `openwatcom` in settings.json and CB_OPENWATCOM (nothing of a build asks for that folder any more).
#pragma once

#include <array>
#include <string_view>
#include <utility>

#include "toolchain/wincompiler.hpp"

namespace cb::toolchain::old_names {

// The tools, by the program's name without `.exe`.
inline constexpr std::string_view kAssembler = "wasm", kLinker = "wlink";
inline constexpr std::array<std::pair<std::string_view, std::string_view>, 4> kTools = {{
    {"wcc", wincompiler::kCompiler16}, {"wcc386", wincompiler::kCompiler32}, {kAssembler, wincompiler::kAssembler}, {kLinker, wincompiler::kLinker},
}};
// Today's name of a tool that is asked for by its old one; any other name as it is.
constexpr std::string_view tool_today(std::string_view name) {
    for (const auto& [old, today] : kTools)
        if (name == old) return today;
    return name;
}

// What the settings of a kept verdict of a DOS program or a driver call the two tools. Another name there is another stamp, and every one of those
// verdicts is then made again.
inline constexpr std::array<std::pair<std::string_view, std::string_view>, 2> kStamped = {{{kAssembler, "wasm.exe"}, {kLinker, "wlink.exe"}}};

// The macro by which the C that the decompiler writes asks whether `#pragma aux` is understood (today: wincompiler::kMacro). Goldens, source forms and
// kept C say it, and a verdict is for a text: written otherwise, each such function is judged again.
inline constexpr std::string_view kMacro = "__WATCOMC__";

// `codebreaker vxd owbuild`, today `own-build`.
inline constexpr std::string_view kVxdOwnBuild = "owbuild";

// What a module's kept L2 document says a piece of assembly is written for (MachineFragment.syntax): what the builds' assembler takes. No name of ours
// beside it yet: another is another document.
inline constexpr const char* kFragmentSyntax = "wasm";

// The fields of a kept 16-bit board (score16) about the code of the other compiler, today `other` and `other_vs_msc8`.
inline constexpr const char* kBoardOther = "watcom";
inline constexpr const char* kBoardAgreement = "watcom_vs_msc8";

}  // namespace cb::toolchain::old_names
