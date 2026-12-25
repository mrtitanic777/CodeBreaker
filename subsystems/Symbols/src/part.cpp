// part.cpp -- what Symbols brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "core/error.hpp"
#include "core/log.hpp"
#include "symbols/demangle.hpp"
#include "symbols/dos_interrupts.hpp"
#include "symbols/program_commands.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"demangle", "demangle <name>", "a decorated C++ name as its declaration"},
    {"dos-interrupts", "dos-interrupts [int [AH]]", "name a DOS or BIOS service"},
    {"xdk-match", "xdk-match <.xex or image> [libs] [-o F]", "name the XDK library functions it was linked with"},
    {"classes", "classes <.xex, image or x86 .exe/.dll> [-o F]", "its C++ classes from run-time type information: bases, virtual function tables, which class introduces each virtual function"},
};

void introduce(Commands& commands, const Surroundings& around) {
    // demangle <name> ...: each name readable, or said to be not readable
    commands.set("demangle", [](std::span<const std::string> args) -> int {
        if (args.empty() || args[0] == "--help" || args[0] == "-h") {
            out("usage: codebreaker demangle <name> [<name> ...]\n");
            return args.empty() ? kExitUsage : kExitOk;   // (--help is a success)
        }
        for (const std::string& name : args) {
            if (symbols::demangle::parse(name) || !name.starts_with('?')) out("{}\n", symbols::demangle::readable(name));
            else out("{}  (not readable)\n", name);
        }
        return kExitOk;
    });
    // the knowledge base's DOS and BIOS interrupt services (config/symbols/dos_interrupts.json)
    commands.set("dos-interrupts", [](std::span<const std::string> args) -> int {
        return symbols::dos_interrupts::run(symbols::dos_interrupts::ServiceTable::standard(), args);
    });
    // what a PowerPC program's run-time type information and the XDK's libraries name
    commands.set(symbols::program_commands::classes_command(symbols::program_commands::Environment{around.config}));
    commands.set("xdk-match", symbols::program_commands::xdk_match_runner(symbols::program_commands::Environment{around.config}));
}

}  // namespace

extern const Part Symbols;
const Part Symbols{"Symbols", kDocs, introduce};

}  // namespace cb::parts
