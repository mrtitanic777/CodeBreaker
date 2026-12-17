// decompile/engine/capstone_risc_parts.hh -- the printers behind capstone_risc.hh, one file per architecture: capstone_ppc.cc,
// capstone_arm.cc (ARM and Thumb), capstone_a64.cc. capstone_risc.cc picks one by the Isa.
#pragma once

#include "decompile/engine/capstone_risc.hh"

namespace cb::decompile::sleigh::capstone_risc {

namespace ppc {
Printed print(const Detail& d, const std::uint8_t* bytes, std::uint64_t address, bool is64);
void fill_detail(const Detail& d, const Printed& p, const std::uint8_t* bytes, std::uint64_t address, bool is64, cs_detail* out);
const char* instruction_name(unsigned id);
const char* register_name(unsigned id);
const char* group_name(unsigned id);
}  // namespace ppc

namespace arm {
Printed print(const Detail& d, const std::uint8_t* bytes, std::uint64_t address, bool thumb);
void fill_detail(const Detail& d, const Printed& p, const std::uint8_t* bytes, std::uint64_t address, bool thumb, cs_detail* out);
const char* instruction_name(unsigned id);
const char* register_name(unsigned id);
const char* group_name(unsigned id);
}  // namespace arm

namespace a64 {
Printed print(const Detail& d, const std::uint8_t* bytes, std::uint64_t address);
void fill_detail(const Detail& d, const Printed& p, const std::uint8_t* bytes, std::uint64_t address, cs_detail* out);
const char* instruction_name(unsigned id);
const char* register_name(unsigned id);
const char* group_name(unsigned id);
}  // namespace a64

}  // namespace cb::decompile::sleigh::capstone_risc
