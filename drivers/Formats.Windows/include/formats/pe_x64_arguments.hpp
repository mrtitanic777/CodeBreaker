// formats/pe_x64_arguments.hpp -- what each function of an x64 image reads of what its caller gave it: the argument registers and the stack.
//
// Windows' x64 convention passes the first four arguments in RCX, RDX, R8 and R9 (XMM0 to XMM3 for floating point) and the rest from [rsp + 28h] of the
// function's entry. Nothing in the image says how many a function takes, but its code does: a register it reads before it writes it holds an argument.
// A function that hands a register on untouched to another that reads it takes it too, so the facts go from callee to caller until nothing changes.
//
// What is given here is what the code is seen to read, never a guess: a call through a pointer may read more.
//
// An image without a table of its functions' frames (.pdata) need not be Windows' own: a compiler for another system passes arguments as Unix does (the
// System V convention: RDI, RSI, RDX, RCX, R8, R9, XMM0 to XMM7, then the stack right above the return address, and results of two words in RAX and RDX). Its
// functions may be mixed with ones of Windows' convention, so each says which is its own.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <string_view>

#include "formats/pe.hpp"

namespace cb::formats::pe_x64_arguments {

enum class Convention : std::uint8_t { Windows, SystemV };
// The registers of the integer arguments in their order (4 or 6, as their 64-bit names), how many floating-point ones there are, and where the first
// argument on the stack is, from RSP at the entry.
std::span<const std::string_view> integer_registers(Convention convention);
constexpr std::size_t floating_registers(Convention convention) { return convention == Convention::SystemV ? 8 : 4; }
constexpr std::int64_t first_on_stack(Convention convention) { return convention == Convention::SystemV ? 8 : 0x28; }

struct Arguments {
    Convention convention = Convention::Windows;
    std::array<std::uint8_t, 6> integer{};        // RCX, RDX, R8, R9 (System V: RDI, RSI, RDX, RCX, R8, R9): the low bytes read (1, 2, 4 or 8; 0: not read)
    std::array<std::uint8_t, 8> floating{};       // XMM0 to XMM3 (XMM7): the bytes read (4, 8 or 16; 0: not read)
    std::map<std::uint32_t, std::uint8_t> stack;  // the fifth argument (4; System V: the seventh, 6) and on, by its number: the bytes read
    bool pair = false;                            // System V: its result is two words, RAX and RDX (a caller reads RDX after it, or it sets RDX last)
    std::set<std::uint32_t> pair_calls;           // ... and the calls it makes through a pointer whose result is so, by their RVA
    bool variadic = false;                        // it stores the registers after its named arguments for `va_arg`: those are not among `integer`
    std::uint8_t named = 0;                       // ... and how many named ones there are

    std::uint8_t result = 8;                      // the low bytes of RAX it has set wherever it returns: 1 after a lone `setle al` (the rest is left over), 8 after `xor eax, eax`
    bool zero_above = false;                      // ... and the last it does to RAX, wherever it returns, is to write EAX: what is above is zero, whatever its type
    bool result_read = false;                     // one of its callers reads RAX after it: it has a result, though it only hands on that of what it calls
    bool no_result = false;                       // it gives nothing back: on some path RAX is at the `ret` what its caller left there, or what such a function did; or many call it and
                                                  // none reads what it leaves
    std::uint8_t float_result = 0;                // its callers read XMM0 after it, and never RAX: a floating-point number of so many bytes (4 or 8)
    bool returns = true;                          // false: no path of it comes back to its caller (`abort`): what stands after a call of it is another function's, or padding
    bool calls = false;                           // it calls another function, or goes on to one
    bool handed = false;                          // a system call's stub (`mov r10, rcx ; mov eax, n ; syscall ; ret`), whose code does not say what the kernel reads:
                                                  // its arguments are those every call of it in the image gives, so at most as many as these
    bool own_convention = false;                  // it reads RAX, R10 or R11 as its caller left it (`__chkstk`): its callers are not C's

    std::uint8_t maybe_integer = 0;               // a bit for each of `integer` that is as its caller left it where it calls, or goes on, through a pointer: what is there may read it
    std::uint8_t maybe_floating = 0;              // ... and of `floating`

    bool none() const;   // no argument read
    friend bool operator==(const Arguments&, const Arguments&) = default;
};

// By the function's RVA, for each of `starts`.
std::map<std::uint32_t, Arguments> read(const pe::Image& image, const std::set<std::uint32_t>& starts);

}  // namespace cb::formats::pe_x64_arguments
