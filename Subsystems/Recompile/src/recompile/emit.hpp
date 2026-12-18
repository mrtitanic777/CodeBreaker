// recompile/emit.hpp -- one recompiled function of an Xbox 360 title, as C++ on the runtime's PPCContext (docs/xbox360/recompiler.md, step 4).
//
//     const std::optional<std::string> text = emit::write_function(fn, program);   // nullopt: a word the translator declines
//
// The function writer of the one recompiler: the function's labels, its instructions in order (each a comment with its
// disassembly, then what the instruction translator writes), the ways out the translator hands back (a branch is a goto inside
// the function and a tail call outside it, a call is the function by name, setjmp/longjmp and the save/restore helpers as the
// runtime has them, a bctr with a switch table is a switch), the flush mode the floating-point and vector instructions need,
// the fall-through into the next function, and the locals the function's registers became.
//
// It began as XenonRecomp's Recompiler::Recompile(const Function&), byte for byte on the same translator; XenonRecomp was retired on
// 2026-12-06. Its input is plain data, the `Program` and `Function` below, which CodeBreaker's own analysis (recompile/discover,
// recompile/switches) fills through recompile/driver.
//
// Relocatable code (the Dashboard's system modules: one function's text shared by several versions of a module loaded at other
// addresses) and mid-assembly hooks (a call into the runtime at an address, a title's or a module's `[[midasm_hook]]`) are the
// writer's too: see Program.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace cb::recompile::emit {

// How the registers of a function are kept: a context field, or a local variable of the function (the configuration's settings).
struct Registers {
    bool non_argument_as_local = false;   // r0, r2, r11, r12, f0, v32-v63
    bool non_volatile_as_local = false;   // r14-r31, f14-f31, v14-v31, v64-v127 (for this function: the program's setting, unless the
                                          // function is one that keeps them in the context, an SEH parent or funclet)
    bool cr_as_local = false;
    bool ctr_as_local = false;
    bool xer_as_local = false;
    bool reserved_as_local = false;
    bool skip_lr = false;                 // the context keeps no LR
    bool skip_msr = false;                // ... no MSR
};

// One word of the function, decoded.
struct Word {
    std::uint32_t word = 0;
    bool decoded = false;      // false: the decoder reads no instruction there (the comment is its text alone)
    std::string mnemonic;      // the decoder's name ("addi", "bctr")
    std::string operands;      // and operands, as the comment shows them
    bool ends_flow = false;    // b, bctr or blr: the processor cannot step past it into the next function
};

// A switch table: the register holding the case index and the case targets, in table order.
struct SwitchTable {
    std::uint32_t index_register = 0;
    std::vector<std::uint32_t> labels;
};

// The ways the translator is asked to write an instruction (the recompiler's names and ways out), and what it gives back.
struct Names {
    std::function<std::string(std::size_t)> r, f, v, cr;
    std::function<std::string()> ctr, xer, lr, msr, reserved;
    std::function<std::string(std::uint32_t)> jump, call;
    std::function<std::string(const std::string&)> call_indirect, jump_indirect;
};
struct Translated {
    std::string text;      // the statements, each line starting with a tab and ending with a newline
    bool fpu = false;      // the floating-point unit's flush mode first
    bool vmx = false;      // the vector unit's flush mode first
};
using Translator = std::function<std::optional<Translated>(std::uint32_t address, std::uint32_t word, std::uint32_t next_word, const Names&)>;

// A call into the runtime at one address of the code (a configuration's `[[midasm_hook]]`): the function `name` with the registers
// named (r3, f1, v5, cr6, ctr, xer, reserved, fpscr), before the instruction there (or after it), then a return or a jump; a hook
// with a return or a jump on true or false returns a bool.
struct MidAsmHook {
    std::string name;
    std::vector<std::string> registers;
    bool ret = false, return_on_true = false, return_on_false = false, after_instruction = false;
    std::uint32_t jump_address = 0, jump_address_on_true = 0, jump_address_on_false = 0;   // 0: none

    bool returns_bool() const { return return_on_true || return_on_false || jump_address_on_true != 0 || jump_address_on_false != 0; }
};

// What every function of the program shares.
struct Program {
    std::map<std::uint32_t, std::string> functions;          // every function's entry -> its name
    std::map<std::uint32_t, SwitchTable> switch_tables;      // by the address the table's sequence starts at
    std::uint32_t setjmp = 0, longjmp = 0;                  // 0: none
    Translator translate;
    std::function<void(const std::string&)> warn;            // a line for the log (a branch to no known function ...)
    std::map<std::uint32_t, MidAsmHook> hooks;               // by address
    // Relocatable code: no address in a function's text. Labels are loc_<offset in the function>; a call is through the runtime's
    // table (PPC_LOOKUP_FUNC); every immediate that may depend on the layout (lis/addis, ori/oris, addi and D-form offsets off a
    // register other than r1, a call's return address) is PPC_RI(k) or PPC_RL(k), the k-th of the values the line `//@R v0 v1 ...`
    // after the function lists, which PPC_RELOC_PROLOGUE() makes readable. Functions with one text then share one host function
    // across versions of a module, each version with its own values.
    bool relocatable = false;
};

// One function.
struct Function {
    std::uint32_t base = 0;
    std::uint32_t size = 0;
    std::string name;
    std::vector<Word> words;              // size / 4 of them, from base
    std::uint32_t word_after = 0;         // the word after the function (the last instruction's next word: eieio after a store)
    Registers registers;
};

// The function as C++, or nullopt when the translator declines one of its words (the caller then writes it another way);
// `declined`, when given, is then the address of that word.
std::optional<std::string> write_function(const Function& fn, const Program& program, std::uint32_t* declined = nullptr);

// The register settings, which the runtime's ppc_config.h must match (they change PPCContext's layout).
struct Settings {
    bool skip_lr = false, ctr_as_local = false, xer_as_local = false, reserved_as_local = false, skip_msr = false, cr_as_local = false,
         non_argument_as_local = false, non_volatile_as_local = false;
};

// What the program's files say besides its functions.
struct Layout {
    std::uint64_t image_base = 0, image_size = 0;
    std::uint64_t code_begin = 0, code_end = 0;                        // the code sections, [begin, end)
    std::vector<std::pair<std::uint32_t, std::string>> symbols;      // every function, in address order: address, name
    std::string symbol_suffix;                                        // PPCFuncMappings<suffix> (several modules in one program)
    std::string context_header;                                       // the runtime's ppc_context.h, as it is copied
};

// One generated file: its name in the output folder and its text.
struct File {
    std::string name;
    std::string text;
};

// The program's files: ppc_config.h, ppc_context.h, ppc_recomp_shared.h, ppc_func_mapping.cpp, then the functions 256 to a file
// (ppc_recomp.0.cpp ...). `function(i)` is the text of the i-th function, in address order, of `count`.
std::vector<File> write_files(const Settings& settings, const Layout& layout, std::size_t count, const std::function<std::string(std::size_t)>& function,
                              const std::function<void(const std::string&)>& progress = {});

}  // namespace cb::recompile::emit
