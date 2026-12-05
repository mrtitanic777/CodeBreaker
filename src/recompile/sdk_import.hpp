// recompile/sdk_import.hpp -- the XDK converter: facts read from the Xbox 360 SDK the user installed, written on the user's
// machine only (docs/xbox360/runtime.md, section 3).
//
//     codebreaker xbox sdk-import [--sdk DIR] [--out DIR] [--force]
//
// It reads the SDK in place (the setting "xbox360_sdk", found through %XEDK%) and writes, into
// <state>/xbox360/sdk-<version>/ (or --out):
//
//     manifest.json    the SDK version (_XDK_VER), a fingerprint of every file read (name, size, time), how many of each
//     exports.json     {module: {ordinal: name}}: each import library's import-by-number members (lib\xbox\*.lib)
//     constants.json   {name: value}: every object-like #define with an integer value, and every enumerator (include\xbox)
//     structs.json     {name: {size, align, fields: {name: offset}}}: every struct and union laid out for the console
//                      (big-endian PowerPC, 4-byte pointers, natural alignment, #pragma pack, MSVC bit-field units)
//
// Nothing of the SDK's text is kept: names and numbers only, in CodeBreaker's own format, and never in the checkout or a
// release. A run whose fingerprint matches the manifest's does nothing (--force runs anyway). Without an SDK it says so
// and stops with 1; the runtime keeps working on its clean-room tables (src/xbox360/runtime/tables).
//
// The header reader is not a C compiler: it evaluates #if on what it knows (the console's predefined macros, the
// headers' own #defines; an #if it cannot evaluate takes its first branch), expands object-like macros that are empty
// or name a type, and skips what it does not understand (C++ classes, templates, function-like macros). A struct with
// a member of a type it cannot size is left out rather than guessed.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/bytes.hpp"
#include "core/cli.hpp"
#include "recompile/command.hpp"

namespace cb::recompile::sdk_import {

// ---- import libraries ----

// {module in lower case ("xboxkrnl.exe", "xam.xex"): {ordinal: name}} of the import-by-number members of these libraries'
// bytes (the linker's "__imp_" taken off the name). A number two members name differently keeps the first name.
using Exports = std::map<std::string, std::map<std::uint32_t, std::string>>;
Exports read_exports(const std::vector<ByteView>& libraries);

// ---- headers ----

struct Field {
    std::string name;
    std::uint32_t offset = 0;
};
struct Layout {
    std::uint32_t size = 0;
    std::uint32_t align = 1;
    std::vector<Field> fields;    // named members in declaration order (an anonymous struct's or union's flattened in)
};
struct HeaderFacts {
    std::map<std::string, std::int64_t> constants;
    std::map<std::string, Layout> structs;   // by tag and by each typedef name
};
// The facts of these headers ({file name, text}), read in order as one translation unit would be.
HeaderFacts read_headers(const std::vector<std::pair<std::string, std::string>>& headers);

// All of an installed SDK, read in place (nothing written): its version, its import libraries' exports, its headers'
// facts. FormatError when `sdk` is not an Xbox 360 SDK (no include\xbox\xdk.h).
struct SdkFacts {
    std::string version;
    Exports exports;
    HeaderFacts headers;
};
SdkFacts read_sdk(const std::filesystem::path& sdk);

// ---- the command ----

struct Summary {
    std::string version;
    std::filesystem::path out;
    bool cached = false;
    std::size_t modules = 0, exports = 0, constants = 0, structs = 0;
};
// Reads `sdk` and writes the four files into `out` (out empty: <state>/xbox360/sdk-<version>). FormatError when `sdk`
// is not an Xbox 360 SDK (no include\xbox\xdk.h).
Summary run(const std::filesystem::path& sdk, std::filesystem::path out, const cb::config::Config& config, bool force);

cli::Command command(const command::Environment& environment);

}  // namespace cb::recompile::sdk_import
