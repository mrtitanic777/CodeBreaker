#pragma once
// A translator of single instructions that the recompiler asks first (CodeBreaker's p-code translator: src/recompile/pcode_emit).
// The recompiler keeps everything around an instruction: functions, labels, branches, calls, switch tables, the flush mode, the
// local variables. For any other instruction it asks the translator; when it declines (no value), its own translation is written.
//
// Set it for the runs of one thread (the in-process engine runs one recompile at a time); unset, nothing changes.
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "recompile/function_list.hpp"
#include "recompile/emit.hpp"

namespace xenon_translate {

// How the recompiler names each register in the function being written: a context field or a local, as its configuration says.
struct Names {
    std::function<std::string(std::size_t)> r, f, v, cr;      // "ctx.r3" or "r3" ... (the field's members are the translator's)
    std::function<std::string()> ctr, xer, lr;                // lr: empty when the configuration does not keep LR
    std::function<std::string()> msr, reserved;               // msr: empty when the configuration does not keep MSR

    // The ways out of an instruction, as the recompiler writes them (each a statement or several, lines that start with a tab):
    //   jump(target)           an unconditional branch: a goto inside the function, else a tail call and return
    //   call(target)           a call (the function by name, setjmp/longjmp, the save/restore helpers, an unknown address through
    //                          the indirect-call table)
    //   call_indirect(value)   a call through a register (its 32-bit value, a C++ expression)
    //   jump_indirect(value)   a branch through a register: the switch of this bctr's table when there is one, else a tail call
    //                          through the indirect-call table and return
    std::function<std::string(std::uint32_t)> jump, call;
    std::function<std::string(const std::string&)> call_indirect, jump_indirect;
};

struct Translated {
    std::string text;      // the statements, each line starting with a tab and ending with a newline
    bool fpu = false;      // it computes with the floating-point unit: the recompiler sets the FPU's flush mode first
    bool vmx = false;      // it computes with the vector unit's floating point: the recompiler sets the VMX flush mode first
};

using Translator = std::function<std::optional<Translated>(std::uint32_t address, std::uint32_t word, std::uint32_t next_word, const Names& names)>;

// The translator asked for every instruction from now on, on this thread; an empty one switches it off.
void set(Translator translator);
const Translator& current();

// A writer of whole functions that the recompiler asks first (CodeBreaker's function writer: src/recompile/emit), given the
// function and the program as plain data; when it declines (no value), the recompiler writes the function itself. Set for the runs
// of one thread, like the translator; unset, nothing changes.
using FunctionWriter = std::function<std::optional<std::string>(const cb::recompile::emit::Function&, const cb::recompile::emit::Program&)>;
void set_function_writer(FunctionWriter writer);
const FunctionWriter& function_writer();

// ... and of the program's files (CodeBreaker's emit::write_files: the configuration header, the context, the shared header, the
// function table, the functions 256 to a file), which the recompiler then saves; the function at an index is the function writer's
// or, where it declines, the recompiler's.
using FilesWriter = std::function<std::vector<cb::recompile::emit::File>(const cb::recompile::emit::Settings&, const cb::recompile::emit::Layout&,
                                                                         std::size_t count, const std::function<std::string(std::size_t)>& function,
                                                                         const std::function<void(const std::string&)>& progress)>;
void set_files_writer(FilesWriter writer);
const FilesWriter& files_writer();

// ... and of the program's functions (CodeBreaker's discover::function_list: XenonRecomp's analysis, ported), asked after the
// recompiler's own analysis with the same image and configuration. Its list is compared with the recompiler's (the log says whether
// they agree) and is the one the recompiler then writes. Set for the runs of one thread; unset, nothing changes.
using FunctionLister = std::function<cb::recompile::discover::FunctionList(const cb::recompile::discover::Memory&, cb::recompile::discover::Symbols,
                                                                           const cb::recompile::discover::ListOptions&)>;
void set_function_lister(FunctionLister lister);
const FunctionLister& function_lister();

// How many instructions the translator wrote and declined since the last reset.
struct Counts {
    std::size_t translated = 0;
    std::size_t declined = 0;
};
Counts& counts();

}  // namespace xenon_translate
