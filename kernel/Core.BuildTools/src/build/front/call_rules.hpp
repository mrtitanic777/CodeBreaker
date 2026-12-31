// What `#pragma aux` says of a function: the registers of its arguments and of its result, those it changes, its name in the object file, or code
// that is done in the place of a call. Microsoft's compilers do not have it; the C of rebuilt modules does.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "build/front/target.hpp"
#include "build/front/tree.hpp"

namespace cb::build::front {

// Registers by their numbers for the generators: AX CX DX BX SP BP SI DI, ES CS SS DS (with 32 bits EAX and so on).
class RegisterSet {
public:
    static constexpr int kAX = 0, kCX = 1, kDX = 2, kBX = 3, kSP = 4, kBP = 5, kSI = 6, kDI = 7, kES = 8, kCS = 9, kSS = 10, kDS = 11;

    constexpr RegisterSet() = default;
    static constexpr RegisterSet whole(int r) { return RegisterSet((1U << r) | (r <= kBX ? kUpper << r : 0)); }
    static constexpr RegisterSet lower_byte(int r) { return RegisterSet(1U << r); }
    static constexpr RegisterSet upper_byte(int r) { return RegisterSet(kUpper << r); }
    static constexpr RegisterSet all_32(int r) { return RegisterSet(whole(r).bits_ | kExtended << r); }      // EAX, of which `whole` is AX
    // `ax`, `__ax`, `al`; with 32 bits `eax` too, and no segment's register.
    static std::optional<RegisterSet> named(std::string_view name, bool is_16);

    constexpr bool empty() const { return bits_ == 0; }
    constexpr bool has(RegisterSet all) const { return (bits_ & all.bits_) == all.bits_; }
    constexpr bool touches(RegisterSet other) const { return (bits_ & other.bits_) != 0; }
    constexpr bool touches(int r) const { return touches(whole(r)); }
    constexpr void add(RegisterSet other) { bits_ |= other.bits_; }
    constexpr bool operator==(const RegisterSet&) const = default;

private:
    static constexpr std::uint32_t kUpper = 1U << 16, kExtended = 1U << 20;
    constexpr explicit RegisterSet(std::uint32_t bits) : bits_(bits) {}
    std::uint32_t bits_ = 0;        // from bit 16 on: the upper bytes of AX, CX, DX and BX; from bit 20 on: the upper halves of EAX and so on
};

// Where a value is: its words from the lowest on, or one half of a word for a byte.
struct RegisterPlaces {
    std::vector<int> words;
    bool upper_half = false;
};
// The place in `set` for a value of `size` bytes, beside what `used` holds, which it is added to; none: it has no room there. Of several the first in
// Open Watcom's order. Of 4 bytes only a pointer (`is_pointer`) has its upper half in a segment's register; 8 bytes are a floating number's.
std::optional<RegisterPlaces> place_in_registers(RegisterSet set, int size, bool is_pointer, RegisterSet& used);

struct CallRules {
    std::string name_pattern;                           // `_*`: the name in the object file, * being the one in C; empty: as its convention has it
    bool has_code = false;                              // nothing is called: these bytes, or these lines of assembly, are done there
    std::vector<std::uint8_t> bytes;
    std::vector<AssemblyLine> lines;
    std::optional<std::vector<RegisterSet>> arguments;  // each argument is in the next of them that has room for it, and then they are on the stack
    std::optional<bool> callee_pops;
    std::optional<RegisterSet> result;
    std::optional<RegisterSet> changes;
    bool changes_exactly = false;                       // ... and not those of the arguments and the result too
    std::string not_understood;                         // the word that was not: no function that uses this one is compiled

    // Whether it says more than the name.
    bool says_how() const { return has_code || arguments || callee_pops || result || changes || !not_understood.empty(); }
    RegisterSet all_changes() const;                    // of 16 bits
};

// 32 bits: rules that _fastcall or _cdecl are another name of. `in_registers`: how many arguments ECX and EDX have.
struct PlainRules {
    int in_registers = 0;
    std::optional<bool> callee_pops;
};
std::optional<PlainRules> as_plain(const CallRules& rules);

// Whether nothing says who takes the arguments of this call off the stack: it goes through a pointer to a function without a prototype, as those of a
// rebuilt module do where the decompiler does not know what is called. The convention of its type is then only the one that is usual.
bool is_convention_unknown(const CallExpression& call, const FunctionType& type);

}  // namespace cb::build::front
