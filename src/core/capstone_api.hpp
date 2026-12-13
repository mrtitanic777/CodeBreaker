// core/capstone_api.hpp -- the Capstone disassembler's C API, called through the prebuilt capstone.dll.
//
// `cb::disasm::capstone::api()` loads capstone.dll (beside the executable, see dynlib.hpp) on first use and
// returns a table of typed function pointers; the types come from the real <capstone/capstone.h>
// (src/third_party/include, Capstone 5.0.7). Includes the Capstone headers: for the disassembly wrapper in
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

// The loaded library's function table; loads capstone.dll on the first call. Throws NotFoundError if the DLL or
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
