// part.cpp -- what Formats.Media brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "formats/capture/capture_command.hpp"
#include "formats/fonts.hpp"
#include "formats/gfx.hpp"
#include "formats/media.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"capture", "capture <program> [args] [--out FILE] [--wait MS] [--oep RVA] | capture --pid N", "a program that decrypts its code at run time (a protected or self-unpacking Windows exe): run it, read its decrypted image back, and write a PE to decompile (Windows only)"},
    {"fonts", "fonts FILE [--show TEXT]", "list and draw the raster fonts in a .FON/.FNT"},
    {"gfx", "gfx <cmd> <file> ...", "Scaleform GFx menus: movies, images, fonts, placements; a font as TTF"},
    {"media", "media list|extract <image>", "files of a floppy, hard-disk or CD image"},
};

void introduce(Commands& commands, const Surroundings& around) {
    // a program run and its decrypted image read back as a PE (for protected and self-unpacking programs)
    commands.set("capture", [](std::span<const std::string> args) -> int { return formats::capture::run_command(args); });
    commands.set(formats::media::command());
    commands.set(formats::gfx::command());
    commands.set(formats::fonts::command(formats::fonts::Environment{around.retail()}));
}

}  // namespace

extern const Part Formats_Media;
const Part Formats_Media{"Formats.Media", kDocs, introduce};

}  // namespace cb::parts
