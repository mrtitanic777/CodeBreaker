// exact/emu/dpmi.hpp -- what the arena functions of dos.hpp need of an emulated machine: its registers and its linear
// memory. The DPMI host itself is exact/emu/dosexec/dpmi.cc, inside the executive.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/bytes.hpp"

namespace cb::exact::emu::dpmi {

// The registers an engine reads and writes. A 16-bit register's write leaves the rest of the 32-bit one as it was; the 32-bit
// ones are written whole.
enum class Reg { Ax, Bx, Cx, Dx, Si, Di, Sp, Ip, Cs, Ds, Es, Ss, Eax, Ebx, Ecx, Edx, Esi, Edi, Ebp, Esp, Eip, Eflags, Cr0 };
enum class TableReg { Gdtr, Ldtr };

class Engine {
public:
    virtual ~Engine() = default;
    virtual std::uint32_t reg(Reg r) = 0;
    virtual void set_reg(Reg r, std::uint32_t value) = 0;
    // GDTR and LDTR: selector (LDTR), base, limit, and the descriptor flags/access Unicorn takes.
    virtual void set_table(TableReg r, std::uint16_t selector, std::uint32_t base, std::uint32_t limit, std::uint32_t flags) = 0;
    // Linear memory. A read or write of what is not mapped throws EmulationError.
    virtual Bytes read(std::uint32_t address, std::size_t size) = 0;
    virtual void write(std::uint32_t address, ByteView data) = 0;
    // Map [address, address + size) as read/write/execute RAM; mapping what is already mapped is not an error.
    virtual void map_ram(std::uint32_t address, std::uint64_t size) = 0;
    // Stop the current emu_start.
    virtual void stop() = 0;
};

}  // namespace cb::exact::emu::dpmi
