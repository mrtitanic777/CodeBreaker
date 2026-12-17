// core/capstone_api.hpp -- the Capstone disassembler's C API: x86 answered by CodeBreaker's own disassembler, the other architectures
// (PowerPC, ARM, AArch64) by the prebuilt capstone.dll until they are moved the same way.
//
// `cb::disasm::capstone::api()` returns a table of typed function pointers; the types come from the real <capstone/capstone.h>
// (src/third_party/include, Capstone 5.0.7). x86 is read by the SLEIGH reader printing as Capstone does
// (decompile/capstone_x86_provider.hpp installs it: the programs' main() does); before that, and with CB_X86_CAPSTONE set, x86 is
// capstone.dll's too, which is loaded (beside the executable, see dynlib.hpp) on first use. Includes the Capstone headers: for the disassembly wrapper in
// analyze or decompile only, never for a module's public header.
//
//     const auto& cs = cb::disasm::capstone::api();
//     const cb::disasm::capstone::Engine engine(CS_ARCH_X86, CS_MODE_32, {.detail = true, .slot = true});
//     cs.cs_disasm_iter(engine.handle(), &code, &size, &address, engine.slot());
#pragma once

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <capstone/capstone.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "core/dynlib.hpp"

namespace cb::disasm::capstone {

#define CB_CAPSTONE_FUNCTIONS(X)                                                                    \
    X(cs_version) X(cs_support) X(cs_open) X(cs_close) X(cs_option) X(cs_errno) X(cs_strerror)       \
    X(cs_disasm) X(cs_free) X(cs_malloc) X(cs_disasm_iter) X(cs_reg_name) X(cs_insn_name)            \
    X(cs_group_name) X(cs_insn_group) X(cs_reg_read) X(cs_reg_write) X(cs_op_count) X(cs_op_index)   \
    X(cs_regs_access)

struct Api {
#define CB_X(name) decltype(&::name) name = nullptr;
    CB_CAPSTONE_FUNCTIONS(CB_X)
#undef CB_X
};

// x86 from CodeBreaker's own disassembler, installed from above (core does not know the decompiler): decode one instruction into
// `insn` (its detail too when `detail`), as Capstone fills it; the names of Capstone's numbers; every register an instruction reads and
// writes. `ready` says whether the description for 16, 32 or 64 bits can be read.
struct X86Provider {
    bool (*ready)(unsigned bits) = nullptr;
    bool (*decode)(unsigned bits, bool detail, const std::uint8_t* code, std::size_t size, std::uint64_t address, cs_insn* insn) = nullptr;
    const char* (*register_name)(unsigned bits, unsigned id) = nullptr;
    const char* (*instruction_name)(unsigned id) = nullptr;
    void (*registers_accessed)(const cs_detail& detail, std::uint16_t* read, std::uint8_t* read_count, std::uint16_t* written,
                               std::uint8_t* written_count) = nullptr;
};
// From then on, an x86 handle opened (cs_open) without CB_X86_CAPSTONE reads with `provider`.
void install_x86(const X86Provider& provider);

// The function table (x86 by the provider once installed); loads capstone.dll on the first call. Throws NotFoundError if the DLL or
// one of the functions is missing. Thread-safe.
const Api& api();
const DynLib& library();

// Turn a cs_err into an Error carrying Capstone's own text; does nothing for CS_ERR_OK.
void check(cs_err code, std::string_view what);

// An open Capstone engine, closed (its instruction slot freed) when it goes. Error when it cannot open.
struct EngineOptions {
    bool detail = false;   // CS_OPT_DETAIL on: the instructions' operands and registers
    bool slot = false;     // an instruction of its own (cs_malloc) for cs_disasm_iter
};
class Engine {
public:
    Engine(cs_arch arch, cs_mode mode, EngineOptions options = {});
    Engine(Engine&& other) noexcept;
    Engine& operator=(Engine&& other) noexcept;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    ~Engine();

    csh handle() const { return handle_; }
    cs_insn* slot() const { return slot_; }   // null unless asked for

private:
    void close() noexcept;
    csh handle_ = 0;
    cs_insn* slot_ = nullptr;
};

// Capstone's version as "major.minor".
std::string version_string();

}  // namespace cb::disasm::capstone
