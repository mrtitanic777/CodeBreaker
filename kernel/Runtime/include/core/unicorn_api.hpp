// core/unicorn_api.hpp -- the Unicorn emulator's C API, called through the prebuilt unicorn.dll.
//
// `cb::emu::unicorn::api()` loads unicorn.dll (beside the executable, see dynlib.hpp) on first use and returns a
// table of typed function pointers, one per function CodeBreaker calls. The types come from the real
// <unicorn/unicorn.h> (src/third_party/include, Unicorn 2.1.4), so a call through the table is checked
// against the C declaration. This header pulls in the Unicorn headers: it is included only by the emulator
// wrapper in emulate, never by a module's public header (docs/development/cpp-guide.md, section 13).
//
//     const auto& uc = cb::emu::unicorn::api();
//     uc_engine* engine = nullptr;
//     cb::emu::unicorn::check(uc.uc_open(UC_ARCH_X86, UC_MODE_32, &engine), "uc_open");
#pragma once

// Third-party header: warnings are theirs, not ours (the one justified #pragma warning of the core).
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <unicorn/unicorn.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <string>
#include <string_view>

#include "core/dynlib.hpp"

namespace cb::emu::unicorn {

// Every function CodeBreaker calls. Adding one is one line here.
#define CB_UNICORN_FUNCTIONS(X)                                                                     \
    X(uc_version) X(uc_arch_supported) X(uc_open) X(uc_close) X(uc_query) X(uc_errno) X(uc_strerror) \
    X(uc_reg_write) X(uc_reg_read) X(uc_reg_write_batch) X(uc_reg_read_batch)                        \
    X(uc_mem_write) X(uc_mem_read) X(uc_mem_map) X(uc_mem_map_ptr) X(uc_mem_unmap) X(uc_mem_protect)  \
    X(uc_mem_regions) X(uc_free) X(uc_emu_start) X(uc_emu_stop) X(uc_hook_add) X(uc_hook_del)          \
    X(uc_context_alloc) X(uc_context_save) X(uc_context_restore) X(uc_context_free)                   \
    X(uc_context_size) X(uc_context_reg_read) X(uc_context_reg_write) X(uc_ctl)

struct Api {
#define CB_X(name) decltype(&::name) name = nullptr;
    CB_UNICORN_FUNCTIONS(CB_X)
#undef CB_X
};

// The loaded library's function table; loads unicorn.dll on the first call. Throws NotFoundError if the DLL or
// one of the functions is missing. Thread-safe. This is the one binding of Unicorn in the program: the DOS executive, the
// emulators, the tests and the tools all call it through this table, never through a library or table of their own.
//
// Unicorn keeps global state (the translator's code buffer and its page of exception handling) that opening and closing an engine and mapping
// memory into one touch, and the gate runs machines on several threads. So uc_open, uc_close, uc_mem_map, uc_mem_map_ptr, uc_mem_unmap and uc_mem_protect in
// this table are the library's own, each taken under one program-wide lock: a caller never has to remember it. The lock guards the library,
// not any engine; an engine itself still belongs to one thread.
//
// uc_emu_start is ours too: Unicorn's FPREM and FPREM1 are wrong, and x87_remainder.hpp's stand in for them, which must know the machine that runs. A program that starts
// machines through anything but this table gets no right remainder.
const Api& api();
// Why the loaded library still computes FPREM and FPREM1 itself; empty when it does not. (The program says it once, on the error output, when the library is loaded.)
const std::string& remainders_not_corrected();
// CodeBreaker's own answer to the table, for where the library cannot be loaded (it is 64-bit; the program may be the 32-bit one) or CB_UNICORN_DLL is "none":
// the emulators offer theirs (emulate/cpu/own_x86.hpp), before the first call of api().
void offer_own(const Api& (*table)());
// Whether the table in force is CodeBreaker's own, not the library's.
bool is_own();
// The library, for its path (messages, the third-party report). NotFoundError when the table is CodeBreaker's own.
const DynLib& library();

// An open engine for one scope: opened under the lock, closed under it. UC_ERR is thrown as EmulationError (check below).
//
//     emu::unicorn::Handle engine(UC_ARCH_X86, UC_MODE_32);
//     api().uc_mem_map(engine.get(), 0x1000, 0x1000, UC_PROT_ALL);
class Handle {
public:
    Handle(uc_arch arch, uc_mode mode);
    ~Handle();
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    uc_engine* get() const { return engine_; }

private:
    uc_engine* engine_ = nullptr;
};

// Unicorn 2.1.4 on Windows reserves its translator's code buffer and commits it 4 MB at a time from an exception handler. Within 4 MB of
// the buffer's end that request runs past the reservation and fails, and the write crashes the process. Called once a library is loaded:
// a handler that runs first commits what is left instead. Does nothing elsewhere.
void commit_code_buffer_to_its_end();

// Turn a uc_err into an EmulationError carrying Unicorn's own text; does nothing for UC_ERR_OK.
void check(uc_err code, std::string_view what);

// Unicorn's version as "major.minor".
std::string version_string();

}  // namespace cb::emu::unicorn
