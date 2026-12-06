// recompile/driver.hpp -- the one recompiler: a title's program as C++ on the runtime's PPCContext, from what CodeBreaker finds in it.
//
//     const driver::Written w = driver::write_program(title, dis, {.switches = tables, .context_header = text}, translate, decode);
//     for (const emit::File& f : w.files) ...     // ppc_config.h, ppc_context.h, ppc_recomp_shared.h, ppc_func_mapping.cpp, ppc_recomp.N.cpp
//
// What XenonRecomp did with the TOML configuration recompile/config wrote for it, the driver does with config::Title itself
// (docs/xbox360/recompiler.md, step 4): the image as the program loads it (its import thunks as the runtime calls them), the configuration's
// facts (config::configure: the save/restore helpers, setjmp/longjmp, the functions .pdata leaves out) and the register settings
// (config::kRegisterSettings), the function list (recompile/discover's port of XenonRecomp's analysis), then each function by the
// function writer (recompile/emit) and the instruction translator it is handed, and the program's files.
//
// A word the translator declines is an error (ToolError): nothing else writes instructions. A title configuration in XenonRecomp's
// TOML (recompile/title_config: the Dashboard's modules, `xenon-recompile`) brings its own facts, register settings, mid-assembly hooks
// and relocatable code through Options.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "recompile/config.hpp"
#include "recompile/discover.hpp"
#include "recompile/emit.hpp"
#include "recompile/pcode_emit.hpp"

namespace cb::recompile::driver {

// One word of the code, decoded for the function writer: its comment's text, whether it is an instruction, whether it ends the flow.
using WordDecoder = std::function<emit::Word(std::uint32_t address, std::uint32_t word)>;

// The words as CodeBreaker's disassembler reads them (SLEIGH, the description `translator` reads: its mnemonic and operands for the
// comment, no instruction where it reads none), and whether one ends the flow as the writer means it: `b`, `blr` and `bctr` (the
// unconditional branch, return and branch through CTR, without link). `translator` must outlive what this returns.
WordDecoder sleigh_words(const pcode_emit::Translator& translator);

struct Options {
    std::vector<config::SwitchEntry> switches;   // the switch tables, each with its index register; the first at a base is the one kept
    std::string context_header;                  // the runtime's ppc_context.h, copied into the program's
    std::string symbol_suffix;                   // on the fixed symbols (_xstart, the helpers, PPCFuncMappings): one module of several
    bool suffix_function_names = false;          // ... and on sub_<address> (modules that share a load address)
    std::optional<std::size_t> limit;            // only the first N functions (`recompile --limit`); the project paths never set it
    std::optional<emit::Settings> settings;      // the register settings; default: register_settings() (the runtime's)
    std::optional<config::Configuration> facts;  // the helpers, setjmp/longjmp and extra functions as a configuration states them;
                                                 // default: config::configure finds them
    std::map<std::uint32_t, emit::MidAsmHook> hooks;   // mid-assembly hooks, by address
    bool relocatable = false;                    // relocatable code (emit::Program::relocatable)
    std::map<std::uint32_t, std::uint32_t> invalid_words;   // a word in the code that is no instruction -> the bytes to step over
};

struct Written {
    std::vector<emit::File> files;
    std::size_t functions = 0;                   // the functions written (ppc_func_mapping.cpp also maps the imports)
    std::vector<std::string> log;                // what the analysis and the writer had to say (a branch to no known function ...)
};

// The register settings the program's ppc_config.h states (config::kRegisterSettings).
emit::Settings register_settings();

// The image as the program loads it: the title's memory with its import records as XenonRecomp's loader left them (each record's
// word byte-reversed, each function's thunk `nop; nop; nop; blr`), and its sections (executable: code, or IMAGE_SCN_MEM_EXECUTE).
discover::Memory loaded_memory(const config::Title& title);

// The program's files. ToolError when the translator declines a word.
Written write_program(const config::Title& title, disassemble::Disassembler& dis, const Options& options, const emit::Translator& translate,
                      const WordDecoder& decode);

// What one thread writes functions with: its own translator and decoder (a SLEIGH reader reads one instruction at a time), and what is
// done when all are written (its counts into the caller's: on the calling thread, once).
struct Worker {
    emit::Translator translate;
    WordDecoder decode;
    std::function<void()> finish;
};
using Workers = std::function<Worker()>;

// The same, the functions written side by side (parallel::workers() threads, a worker each, made by `make` as a thread first needs
// one): the same files and log as one thread writes, in the same order.
Written write_program(const config::Title& title, disassemble::Disassembler& dis, const Options& options, const Workers& make);

}  // namespace cb::recompile::driver
