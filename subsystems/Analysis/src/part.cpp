// part.cpp -- what Analysis brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include <algorithm>

#include "analyze/dos_functions.hpp"
#include "analyze/ppc_calls.hpp"
#include "base/part.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "formats/dos.hpp"
#include "knowledge/package.hpp"
#include "symbols/dos_interrupts.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"dos-functions", "dos-functions <program>", "functions found in a real-mode program, by evidence"},
    {"ppc-calls", "ppc-calls <.xex or image> [-o F]", "what its calls show: argument counts, registers kept, variadic functions"},
};

void introduce(Commands& commands, const Surroundings& around) {
    // dos-functions <program> [--all]: the functions found in a real-mode program, and the interrupt services it calls
    commands.set("dos-functions", [corpus = around.corpus](std::span<const std::string> args) -> int {
        if (args.empty() || args[0] == "--help" || args[0] == "-h") {
            out("usage: codebreaker dos-functions <program> [--all]\n");
            return args.empty() ? kExitUsage : kExitOk;
        }
        const std::filesystem::path path = corpus->resolve(args[0]);
        const std::string name = fs::to_text(path.filename());
        const formats::dos::Program program = formats::dos::read_program(fs::read_file(path), name);
        const analyze::dos_functions::Analysis analysis = analyze::dos_functions::discover(program);
        const bool all = std::find(args.begin(), args.end(), "--all") != args.end();
        const symbols::dos_interrupts::ServiceTable& services = symbols::dos_interrupts::ServiceTable::standard();
        for (const std::string& line : analyze::dos_functions::report(name, program, analysis, all, services)) out("{}\n", line);
        return kExitOk;
    });
    formats::xex::Tools xex;
    xex.unpacked_dir = around.config.state() / "unpacked" / "xex";
    commands.set(analyze::ppc_calls::command({xex, [](std::string_view library, std::uint32_t ordinal) -> std::optional<std::string> {
        return knowledge::standard().export_name("xbox360", library, ordinal);
    }}));
}

}  // namespace

extern const Part Analysis;
const Part Analysis{"Analysis", kDocs, introduce};

}  // namespace cb::parts
