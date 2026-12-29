// emulate/exception_run.hpp -- a function of a 32-bit Windows module run with memory that is not there, so that its `__try` is put to use.
//
// The recorder (emulator.hpp) gives a function a page of zeros wherever it reads or writes: nothing ever faults, and an exception's handler never
// runs. Here such an access is an access violation, as Windows makes it: the frames FS:[0] leads to are asked one after the other, by calling the
// handler each names -- the module's own code, the runtime library's in it -- until one takes it. RtlUnwind is done here; imports are answered with a
// number, and one of them can be made to raise the exception itself.
//
//     const Image original = Image::of(pe::Image::open("kernel32.dll")), rebuilt = Image::of(pe::Image::open("m.dll")).beside(original);
//     for (How how : ways()) {
//         how.own = {{va, end}};
//         const Outcome a = run(original, va, how);
//         how.own = {rebuilt.own};
//         if (!alike(a, run(rebuilt, entry, how))) ...
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/bytes.hpp"
#include "formats/pe.hpp"

namespace cb::emulate::exceptions {

inline constexpr std::uint32_t kScratch = 0x200000, kScratchBytes = 0x4000;   // memory that is there, for a pointer argument
inline constexpr std::uint32_t kNowhere = 0x66600000;                         // ... and an address where there is none

// A module as it lies in memory.
struct Image {
    struct Part {
        std::uint32_t at = 0;
        Bytes bytes;
        bool compared = false;                             // what a function leaves changed here is part of what it does (a data section)
    };
    std::uint32_t low = 0, high = 0;                       // its first address, and the one behind it
    std::vector<Part> parts;
    std::map<std::uint32_t, std::string> imports;          // the slot of each import, and its name
    std::pair<std::uint32_t, std::uint32_t> own;           // beside an original: where this one is
    std::map<std::uint32_t, std::uint32_t> originals;      // ... and where the functions in it start -> where the original's do
    std::optional<std::uint32_t> unwind;                   // the module's own RtlUnwind (KERNEL32's)

    static Image of(const formats::pe::Image& image);
    // The dword at an address; nothing where the module has none.
    std::optional<std::uint32_t> dword(std::uint32_t at) const;
    // This module, which refers to `original` by address, with it in memory; what it leaves changed is compared in the original's data.
    Image beside(const Image& original) const;
};

// The code of the function at `function` whose exceptions _except_handler3 handles: with its filters and handlers, which its scope table names and which
// are often taken for functions of their own. `end_of`: where what is known as a function there ends. Nothing for a function without such a frame.
std::optional<std::pair<std::uint32_t, std::uint32_t>> code_with_handlers(const Image& image, std::uint32_t function, const std::function<std::uint32_t(std::uint32_t)>& end_of);

struct How {
    std::vector<std::uint32_t> arguments;                  // the first dwords on the stack; numbers of no meaning follow
    std::uint32_t answer = 0;                              // what every import returns
    std::optional<std::uint32_t> ecx, edx;                 // arguments in registers
    std::vector<std::pair<std::uint32_t, std::uint32_t>> own;   // [from, to): the function's own code, and its compiler's
    int raises = 0;                                        // the call out of its own code (the first: 1) that raises the exception; 0: none
    std::function<std::optional<std::int64_t>(std::string_view import)> argument_bytes;   // what an import takes off the stack (none: nothing)
    // What a function of the module takes off the stack: given, those the function calls are not run but answered, as imports are (none: run it).
    std::function<std::optional<std::int64_t>(std::uint32_t function)> stand_in;
    std::uint32_t held = 0;                                // what each dword of the scratch memory holds
    std::uint32_t before = 0;                              // ... and of the stack nothing was written to yet
    std::uint64_t steps = 200000;                          // the most instructions between two exceptions
};

struct Outcome {
    enum class End { Returned, Unhandled, Endless, Lost };   // (Lost: something here does not know went on: a handler that is imported)
    End end = End::Lost;
    std::uint32_t result = 0;                              // EAX
    std::int32_t taken = 0;                                // what it took off the stack, its return address with it
    bool leftover = false;                                 // the result is what FS:[0] was: it returns nothing, and that is how it ended
    bool kept = false;                                     // EBX, ESI, EDI, EBP are the caller's
    int raised = 0, handled = 0;                           // exceptions, and those a handler of the function took
    std::vector<std::string> calls;                        // the imports it called
    std::string memory;                                    // a digest of what it left changed
    bool points = false;                                   // the result is an address on the stack or in a rebuilt module (another in another build)

    // All of it that two builds of one function have in common, as text; `with_result`: and what it returned.
    std::string said(bool with_result = true) const;
};

Outcome run(const Image& image, std::uint32_t function, const How& how);

// Whether a rebuilt function did what the original did. `result`: whether it returns anything.
bool alike(const Outcome& original, const Outcome& rebuilt, bool result = true);

// The ways a function is tried: arguments that point nowhere, at memory that is there, and a mixture; functions it calls that fail, succeed and raise.
// `stand_in`: How's, for the ways that have the functions it calls answered.
std::vector<How> ways(const std::function<std::optional<std::int64_t>(std::uint32_t function)>& stand_in = {});

// A function and its rebuild, tried in every way.
struct Tried {
    int ways = 0, handled = 0;      // how many there were, and in how many the original handled an exception
    std::string difference;         // the first way in which the rebuild does something else, as text; empty: none
};
struct Side {
    const Image& image;
    std::uint32_t function = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> own;   // How's
};
// (A way in which the original's doing depends on what the stack held before says nothing, and is left out.)
Tried compare(const Side& original, const Side& rebuilt, const std::vector<How>& ways, bool result = true);

}  // namespace cb::emulate::exceptions
