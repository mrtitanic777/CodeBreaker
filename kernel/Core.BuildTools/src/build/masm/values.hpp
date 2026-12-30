// What an expression says: a number, a register, or a place in memory.
#pragma once

#include <cstdint>
#include <string>

#include "build/masm/program.hpp"

namespace cb::build::own_masm {

struct Value {
    enum class Kind : std::uint8_t { Number, Real, Register, Address, Type };
    // What is asked of an address: `Offset` is the place as a number, `Frame` its segment.
    enum class Part : std::uint8_t { Place, Offset, Frame, Low, High, LowWord, HighWord };

    Kind kind = Kind::Number;
    Part part = Part::Place;
    std::int64_t number = 0;                // of an address: from its segment's start, or behind the external name
    std::int64_t origin = 0;                // ... and how much of that is the place of the name it began with
    std::string real{};                     // as it is written

    // An address leads to one of these, or (none) is a bare offset.
    Segment* segment = nullptr;
    const Symbol* external = nullptr;
    const Group* group = nullptr;           // only with Part::Frame
    bool is_segment_itself = false;         // the name of a segment, not of something in it

    int reg = 0;                            // x86asm's number
    int base = 0, index = 0, scale = 1;
    bool is_memory = false;                 // written in brackets, or a variable's name
    bool is_unknown = false;                // it needs a name that comes later (only in the first pass)
    bool is_late = false;                   // ... or was one when the first pass came by: MASM took the longest form then, and keeps it
    bool is_difference = false;             // the distance of two places is in it: MASM writes such a number as wide as the instruction
    bool is_short = false;                  // SHORT
    bool has_own_type = false;              // PTR: not the name's

    const Type* type = nullptr;
    const Symbol* symbol = nullptr;         // the name it began with (LENGTHOF)
    int frame_register = 0;                 // es:
    const Group* frame_group = nullptr;     // DGROUP:
    const Segment* frame_segment = nullptr;
    bool is_flat = false;                   // FLAT:

    bool leads_somewhere() const { return segment != nullptr || external != nullptr || group != nullptr; }
    bool is_number() const { return kind == Kind::Number; }
    bool has_registers() const { return base != 0 || index != 0; }
};

}  // namespace cb::build::own_masm
