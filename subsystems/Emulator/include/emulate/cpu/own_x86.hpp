// emulate/cpu/own_x86.hpp -- CodeBreaker's own x86 machine behind Unicorn's interface, for where unicorn.dll cannot be loaded (the 32-bit program: Windows XP).
//
// The recorders, the shadows and the lanes talk to an engine through the table of core/unicorn_api.hpp. With this offered to it (offer()), the table is answered by CodeBreaker when
// the library is not there, or when CB_UNICORN_DLL is "none" (to compare the two): the same calls, registers, hooks and error numbers.
//
// The 16-bit and 32-bit machines are own_x86.cpp's. What computes is the processor's description on the one emulator (decompile/engine/pcode_emulator); what is the machine's own is
// done there by hand: segments and their descriptors, the stack, control transfers, string instructions, interrupts, the integer arithmetic whose flags the description leaves open.
// The 64-bit machine is pcode_cpu_x86.cpp's.
//
// Not there: memory of the caller's (uc_mem_map_ptr) in the 64-bit machine, and processors other than x86: uc_open says UC_ERR_ARCH.
#pragma once



#include <cstddef>
#include <cstdint>
#include <memory>

#include "core/unicorn_api.hpp"

namespace cb::emulate::own_x86 {

// One engine, as the functions of the table see it. A function gives a uc_err, as Unicorn's does.
class Engine {
public:
    virtual ~Engine() = default;
    // `host`: the memory is the caller's, as uc_mem_map_ptr; null: the engine's own.
    virtual uc_err map(std::uint64_t address, std::uint64_t size, void* host) = 0;
    virtual uc_err unmap(std::uint64_t address, std::uint64_t size) = 0;
    virtual uc_err read(std::uint64_t address, void* out, std::size_t size) = 0;
    virtual uc_err write(std::uint64_t address, const void* data, std::size_t size) = 0;
    virtual uc_err reg_read(int id, void* out) = 0;
    virtual uc_err reg_write(int id, const void* value) = 0;
    virtual uc_err start(std::uint64_t begin, std::uint64_t until, std::uint64_t timeout_us, std::size_t count) = 0;
    virtual void stop() = 0;
    // `insn` counts for UC_HOOK_INSN only.
    virtual uc_err hook_add(uc_hook* handle, int types, void* callback, void* user, std::uint64_t begin, std::uint64_t end, int insn) = 0;
    virtual uc_err hook_del(uc_hook handle) = 0;
    struct Saved {
        virtual ~Saved() = default;
    };
    virtual std::unique_ptr<Saved> save() = 0;
    virtual void restore(const Saved& saved) = 0;
    virtual void forget_code() = 0;
};

// A 16-bit (real mode) or 32-bit (protected mode, flat) machine; own_x86.cpp.
std::unique_ptr<Engine> open_machine(int bits);
// The 64-bit machine, on the engine of pcode_cpu_x86.hpp; own_unicorn.cpp.
std::unique_ptr<Engine> open_machine_64();

// The functions, whether or not the program runs on them.
const emu::unicorn::Api& table();
// Offers the table to core/unicorn_api.hpp. Called once by what opens engines (unicorn_uc.cpp does when it is loaded).
void offer();

}  // namespace cb::emulate::own_x86
