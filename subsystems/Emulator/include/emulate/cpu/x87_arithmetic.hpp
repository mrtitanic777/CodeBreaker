// emulate/cpu/x87_arithmetic.hpp -- what the x87 computes, bit for bit as the processor: 80-bit numbers, rounded as the control word says, with the exceptions in the
// status word. For own_x86.cpp: the processor's description computes in `double` and raises nothing.
//
// Every exception counts as masked, as the programs of Windows have them: the result is the one the processor goes on with.
#pragma once

#include <array>
#include <cstdint>

namespace cb::emulate::x87_arithmetic {

using Extended = std::array<std::uint8_t, 10>;   // a register of the x87, as memory holds it

// Of the status word.
inline constexpr std::uint16_t kInvalid = 1, kDenormal = 2, kByZero = 4, kOverflow = 8, kUnderflow = 0x10, kInexact = 0x20, kStackFault = 0x40;
inline constexpr std::uint16_t kC0 = 0x100, kC1 = 0x200, kC2 = 0x400, kC3 = 0x4000, kConditions = kC0 | kC1 | kC2 | kC3;

inline constexpr Extended kNoNumber = {0, 0, 0, 0, 0, 0, 0, 0xC0, 0xFF, 0xFF};   // what an invalid operation gives

struct Result {
    Extended value{};
    std::uint16_t status = 0;   // the exceptions, and C1 when the result was rounded up
};

// `control` is the control word: how to round, and add, subtract, multiply, divide and square_root to how many bits.
Result add(const Extended& a, const Extended& b, std::uint16_t control);
Result subtract(const Extended& a, const Extended& b, std::uint16_t control);
Result multiply(const Extended& a, const Extended& b, std::uint16_t control);
Result divide(const Extended& a, const Extended& b, std::uint16_t control);
Result square_root(const Extended& a, std::uint16_t control);
Result round_to_whole(const Extended& a, std::uint16_t control);   // FRNDINT

// C0, C2 and C3 as FCOM sets them for a beside b; quiet: FUCOM, for which a number that is none is no error.
std::uint16_t compare(const Extended& a, const Extended& b, bool is_quiet);
std::uint16_t examine(const Extended& a);   // FXAM

// A number of the program's memory as an operand of an instruction that computes: one that signals still does, and kDenormal is for the instruction to raise.
Result operand_of_single(std::uint32_t bits);
Result operand_of_double(std::uint64_t bits);
Result with_operand(Result computed, const Extended& a, const Result& operand);   // what came of a and it, with the operand's exception
Result loaded(const Result& operand);   // ... and as FLD loads it
Extended of_whole(std::int64_t number);
Extended of_decimal(const Extended& digits);   // FBLD
bool is_number(const Extended& a);             // neither infinite nor none

struct Stored {
    std::uint64_t bits = 0;
    std::uint16_t status = 0;
};
Stored to_single(const Extended& a, std::uint16_t control);
Stored to_double(const Extended& a, std::uint16_t control);
Stored to_whole(const Extended& a, unsigned bytes, std::uint16_t control);   // FIST; 2, 4 or 8 bytes
Result to_decimal(const Extended& a, std::uint16_t control);                 // FBSTP

enum class Constant : std::uint8_t { One, Log2Of10, Log2OfE, Pi, Log10Of2, LnOf2, Zero };   // in the order of FLD1, FLDL2T ... FLDZ
Extended constant(Constant which, std::uint16_t control);

struct Parts {   // FXTRACT
    Extended exponent{}, significand{};
    std::uint16_t status = 0;
};
Parts parts_of(const Extended& a);

}  // namespace cb::emulate::x87_arithmetic
