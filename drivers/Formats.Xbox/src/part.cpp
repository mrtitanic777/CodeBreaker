// part.cpp -- what Formats.Xbox brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include <vector>

#include "base/part.hpp"
#include "core/error.hpp"
#include "core/log.hpp"
#include "formats/xbox/crypto/tools.hpp"
#include "formats/xbox/disc_command.hpp"
#include "formats/xbox/heavyiron.hpp"
#include "formats/xbox/nand360/command.hpp"
#include "formats/xbox/system_ui.hpp"
#include "formats/xex.hpp"
#include "formats/xex_imports.hpp"
#include "knowledge/package.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"xex", "xex <command> <file.xex> ...", "an Xbox 360 executable: info, list, extract the basefile, convert, patch, re-sign (any command takes a .xex: it is read as its basefile)"},
    {"heavyiron", "heavyiron <cmd> <file.ho> ...", "Heavy Iron GoodEngine archives (Up, WALL-E, SpongeBob): list, extract, replace an asset, textures as PNG"},
    {"xex-imports", "xex-imports <module.xex>", "its imports: library, ordinal, name, function or variable, slot, thunk"},
    {"xbox-disc", "xbox-disc files|read|unpack <image> ...", "an Xbox 360 disc image's files: listed, one read, all unpacked"},
    {"x360-nand", "x360-nand identify|health|bad-blocks|strip|add-spares|synth|simulate|pico ...", "Xbox 360 NAND images (kind, spares and ECC, bad blocks, health) and the PicoFlasher programmer, with a virtual one for testing"},
    {"system-ui", "system-ui <update package> <dir>", "the Xbox 360 runtime's system UI assets from the owner's system update"},
    {"crypto", "crypto <tool> [args]", "Xbox 360 console crypto (XeCrypt, keyvaults, boot chain, NAND, shadowboots)"},
};

void introduce(Commands& commands, const Surroundings& around) {
    // the console's crypto and flash tools (keys from the xbox360_* settings)
    commands.later("crypto", [&config = around.config] {
        formats::xbox::crypto::Environment environment;
        if (const auto keys = config.path("xbox360_keys")) environment.keys = formats::xbox::crypto::keystore::KeyStore(*keys);
        if (const auto bin = config.path("xbox360_crypto_bin")) environment.bin_dir = *bin;
        if (const auto sdk = config.path("xbox360_sdk")) environment.sdk_bin_dir = *sdk / "bin" / "win32";
        return formats::xbox::crypto::command(environment);
    });
    commands.set("xex", [&config = around.config](std::span<const std::string> args) -> int {
        flush_out();
        try {
            (void)formats::xex::use_signing_key(config.path("xbox360_keys").value_or(config.checkout_root() / "keys"));
        } catch (const Error& e) {   // only signing needs the key
            log::warn(std::string("devkit files will not be signed: ") + e.what());
        }
        return formats::xex::run(std::vector<std::string>(args.begin(), args.end()));
    });
    // a module's imports, named from the console's ordinals (config/knowledge/xbox360/ordinals.json)
    formats::xex::Tools xex;
    xex.unpacked_dir = around.config.state() / "unpacked" / "xex";
    commands.set(formats::xex_imports::command({xex, [](std::string_view library, std::uint32_t ordinal) -> std::optional<std::string> {
        return knowledge::standard().export_name("xbox360", library, ordinal);
    }}));
    commands.set(formats::xbox::disc_command::command());
    commands.set(formats::xbox::nand360::command());   // (docs/xbox360/formats.md)
    commands.set(formats::xbox::system_ui::command({}));
    commands.set("heavyiron", [](std::span<const std::string> args) -> int { return formats::xbox::heavyiron::command(std::vector<std::string>(args.begin(), args.end())); });
}

}  // namespace

extern const Part Formats_Xbox;
const Part Formats_Xbox{"Formats.Xbox", kDocs, introduce};

}  // namespace cb::parts
