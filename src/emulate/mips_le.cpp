// cb-unity: alone (file-local names that other files in a batch also use)
// emulate/mips_le.cpp -- the R5900's and the Allegrex's faults (mips_le.hpp); their instructions are the p-code adapter's (emulate/cpu/pcode_ops_mipsle).

#include "emulate/mips_le.hpp"

#include <format>

namespace cb::emulate::mipsle {

std::string Fault::text() const {
    switch (kind) {
        case Kind::NoInstruction: return std::format("no instruction at {:08X}", pc);
        case Kind::NotRun: return "not run: " + mnemonic;
        case Kind::AddressError: return std::format("address error at {:08X}", address);
        case Kind::BusError: return std::format("bus error at {:08X}", address);
        case Kind::Overflow: return "arithmetic overflow";
        case Kind::Trap: return "trap";
        case Kind::Break: return std::format("break {}", code);
        case Kind::Syscall: return mnemonic.empty() ? std::string("syscall") : "syscall " + mnemonic;
    }
    return {};
}

}  // namespace cb::emulate::mipsle
