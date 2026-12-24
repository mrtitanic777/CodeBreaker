// decompile/engine/capstone_risc.cc -- see capstone_risc.hh: which description reads each architecture, and the printer for it
// (capstone_risc_parts.hh).
#include "decompile/engine/capstone_risc.hh"

#include "decompile/engine/capstone_risc_parts.hh"

namespace cb::decompile::sleigh::capstone_risc {

const char* sla_name(Isa isa) {
    switch (isa) {
        case Isa::Ppc32:
        case Isa::Ppc64: return "ppc_64_isa_altivec_be.sla";
        case Isa::Arm:
        case Isa::Thumb: return "ARM7_le.sla";
        case Isa::A64: return "AARCH64.sla";
    }
    return "";
}

std::vector<std::pair<std::string, int>> context(Isa isa) {
    if (isa == Isa::Thumb) return {{"TMode", 1}};
    return {};
}

Printed print(Isa isa, const Detail& d, const std::uint8_t* bytes, std::uint64_t address) {
    switch (isa) {
        case Isa::Ppc32: return ppc::print(d, bytes, address, false);
        case Isa::Ppc64: return ppc::print(d, bytes, address, true);
        case Isa::Arm: return arm::print(d, bytes, address, false);
        case Isa::Thumb: return arm::print(d, bytes, address, true);
        case Isa::A64: return a64::print(d, bytes, address);
    }
    return {};
}

void fill_detail(Isa isa, const Detail& d, const Printed& p, const std::uint8_t* bytes, std::uint64_t address, cs_detail* out) {
    switch (isa) {
        case Isa::Ppc32: ppc::fill_detail(d, p, bytes, address, false, out); break;
        case Isa::Ppc64: ppc::fill_detail(d, p, bytes, address, true, out); break;
        case Isa::Arm: arm::fill_detail(d, p, bytes, address, false, out); break;
        case Isa::Thumb: arm::fill_detail(d, p, bytes, address, true, out); break;
        case Isa::A64: a64::fill_detail(d, p, bytes, address, out); break;
    }
}

const char* instruction_name(Isa isa, unsigned id) {
    switch (isa) {
        case Isa::Ppc32:
        case Isa::Ppc64: return ppc::instruction_name(id);
        case Isa::Arm:
        case Isa::Thumb: return arm::instruction_name(id);
        case Isa::A64: return a64::instruction_name(id);
    }
    return nullptr;
}

const char* register_name(Isa isa, unsigned id) {
    switch (isa) {
        case Isa::Ppc32:
        case Isa::Ppc64: return ppc::register_name(id);
        case Isa::Arm:
        case Isa::Thumb: return arm::register_name(id);
        case Isa::A64: return a64::register_name(id);
    }
    return nullptr;
}

const char* group_name(Isa isa, unsigned id) {
    switch (isa) {
        case Isa::Ppc32:
        case Isa::Ppc64: return ppc::group_name(id);
        case Isa::Arm:
        case Isa::Thumb: return arm::group_name(id);
        case Isa::A64: return a64::group_name(id);
    }
    return nullptr;
}

}  // namespace cb::decompile::sleigh::capstone_risc
