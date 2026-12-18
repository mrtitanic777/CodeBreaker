// recompile/title_config.hpp -- a title configuration in XenonRecomp's TOML, as the one recompiler takes it.
//
//     const title_config::TitleConfig c = title_config::read(path);   // [main] and [[midasm_hook]]
//     driver::Options options = title_config::options(c, switches, context_header);
//
// The Xbox 360 Dashboard's modules (and any project kept in this form) state everything about a module in one file: the XEX
// (`file_path`), the output folder, the switch-table file, the symbol suffix, the register settings, the save/restore helpers,
// setjmp/longjmp, the functions .pdata leaves out, `relocatable_code` and the mid-assembly hooks. Relative paths are the file's
// folder's. `patch_file_path` names a delta patch (.xexp) applied to the module first (formats/xex's patcher), `patched_file_path`
// where the patched module is kept (and read instead, once it is there); `invalid_instructions` the words in the code that are no
// instructions, with the bytes to step over. A key or table the form does not have is refused (ParseError), so a configuration never
// quietly means less than it says.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "core/bytes.hpp"
#include "recompile/config.hpp"
#include "recompile/driver.hpp"
#include "recompile/emit.hpp"

namespace cb::recompile::title_config {

struct TitleConfig {
    std::filesystem::path file;                          // the module (file_path)
    std::optional<std::filesystem::path> patch;          // patch_file_path: a .xexp applied to it
    std::optional<std::filesystem::path> patched;        // patched_file_path: the patched module, written once and then read
    std::map<std::uint32_t, std::uint32_t> invalid_words;   // invalid_instructions: word -> bytes to step over
    std::filesystem::path out_directory;                 // out_directory_path
    std::optional<std::filesystem::path> switch_tables;  // switch_table_file_path
    std::string symbol_suffix;
    bool suffix_function_names = false;
    emit::Settings settings;                             // XenonRecomp's defaults: every setting false
    config::Configuration facts;                         // the helpers, setjmp/longjmp (by their config keys) and the extra functions
    std::map<std::uint32_t, emit::MidAsmHook> hooks;
    bool relocatable = false;
};

// The configuration in `text`; `folder` is where its relative paths start, `name` names it in errors.
TitleConfig parse(std::string_view text, const std::filesystem::path& folder, std::string_view name = "<toml>");

// The configuration file at `path`.
TitleConfig read(const std::filesystem::path& path);

// The module's bytes as the recompiler reads them: the patched module when `patched` names one that is there, else the module with
// the patch applied (written to `patched` when it is named), else the module. ToolError when the patch does not apply.
Bytes module_bytes(const TitleConfig& c);

// The driver's options for the configuration: its suffix, settings, facts, hooks and relocatable code, with the switch tables
// and the runtime's context header given.
driver::Options options(const TitleConfig& c, std::vector<config::SwitchEntry> switches, std::string context_header);

}  // namespace cb::recompile::title_config
