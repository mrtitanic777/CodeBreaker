// part.cpp -- what Source brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "core/log.hpp"
#include "source/dos_writer.hpp"
#include "source/le_writer.hpp"
#include "source/ne_writer.hpp"
#include "source/pe_writer.hpp"
#include "source/xex_edit.hpp"
#include "toolchain/watcom.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"pe-source", "pe-source <program> [--stub F]", "a 32-bit Windows program's assembly source (NASM), built and compared byte for byte"},
    {"ne-source", "ne-source <program>", "a 16-bit Windows / OS/2 program's assembly source (NASM), built and compared byte for byte"},
    {"le-source", "le-source <driver>", "a VxD's (or VMM32.VXD's) file as assembly source (NASM), built and compared byte for byte"},
    {"xex-edit", "xex-edit <op> <file.xex> ...", "change its privilege flags, or its code at an address (nop, bytes, asm, hook)"},
};

void introduce(Commands& commands, const Surroundings& around) {
    const auto say = [](std::string_view line) { out("{}\n", line); };
    // a VxD, a 32-bit or a 16-bit Windows module as NASM source that reassembles to it; a module's DOS stub is written by the DOS writer
    // (OpenWatcom's wasm/wlink, the probes kept in <state>/assembly_probes.json)
    const auto stub_finder = [&config = around.config] {
        return source::dos_writer::stub_finder(
            source::dos_writer::options_for(toolchain::watcom::OpenWatcom::from_settings(config.text("openwatcom")), config.state() / "assembly_probes.json"));
    };
    commands.set("le-source", [&config = around.config, say](std::span<const std::string> args) -> int {
        source::le_writer::Environment environment;
        environment.state = config.state();
        return source::le_writer::command(args, environment, say);
    });
    commands.set("pe-source", [&config = around.config, say, stub_finder](std::span<const std::string> args) -> int {
        return source::pe_writer::command(args, source::pe_writer::Environment{config.state(), stub_finder()}, say);
    });
    commands.set("ne-source", [&config = around.config, say, stub_finder](std::span<const std::string> args) -> int {
        return source::ne_writer::command(args, source::ne_writer::Environment{config.state(), stub_finder()}, say);
    });
    formats::xex::Tools xex;
    xex.unpacked_dir = around.config.state() / "unpacked" / "xex";
    commands.set(source::xex_edit::command({xex}));
}

}  // namespace

extern const Part Source;
const Part Source{"Source", kDocs, introduce};

}  // namespace cb::parts
