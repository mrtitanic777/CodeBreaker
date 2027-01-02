// symbols/cpp_eh.hpp -- the try blocks and catch handlers of a Visual C++ program, from the exception handling tables its compiler wrote
// (docs/guides/cpp-output.md, "What comes back": the way back to `try { } catch (T& e) { }`).
//
//     const cpp_eh::Functions f = cpp_eh::x86::find(image);
//     f.functions     every function with a FuncInfo that has try blocks: its state count and its try blocks, each with the handlers
//
// A 32-bit program (__CxxFrameHandler3) keeps one FuncInfo per function that has handlers or unwinding. Here the tables are found as
// the records they are: a FuncInfo starts with one of the magic numbers 0x19930520..0x19930522 and says how many try blocks it has and
// where they are; a try block is { first state, last state, last state of its handlers, number of handlers, the handlers }; a handler is
// { adjectives (1 const, 2 volatile, 8 reference, 0x40 catch(...)), the type descriptor, where the exception object is kept in the frame,
// the address of the code that is the handler }. A handler's code is a funclet: a piece of the function that is entered and returns the
// address to go on at. The x64 form (__CxxFrameHandler4) is x64::find.
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "formats/pe.hpp"

namespace cb::symbols::cpp_eh {

struct Handler {
    std::uint32_t adjectives = 0;      // 1 const, 2 volatile, 8 reference (by reference), 0x40 `...`
    std::string decorated;             // the caught type's name as the type descriptor spells it (".?AVFault@@", ".H" for an int)
    std::string type;                  // the caught type as C++ writes it ("std::invalid_argument"); empty for `...`
    std::int32_t object = 0;           // where the exception object is, in the frame
    std::uint64_t handler = 0;         // the address of the handler's code (a funclet; an RVA on x64)
    std::uint64_t continuation = 0;    // where the function goes on after the handler (x64; 0: not said)
    bool catch_all() const { return (adjectives & 0x40) != 0 || type.empty(); }
};

struct TryBlock {
    std::int32_t low = 0, high = 0;    // the states in which an exception it catches can be thrown
    std::int32_t catch_high = 0;       // the highest state of its handlers
    std::vector<Handler> handlers;
};

struct Function {
    std::uint64_t begin = 0, end = 0;  // the function's code (x64: RVAs; x86: not known here)
    std::vector<std::pair<std::uint64_t, std::int32_t>> ip_states;   // from this address (RVA on x64, address on x86) the unwinding state is that (-1: none)
    std::uint64_t info = 0;            // the address of its FuncInfo
    std::int32_t states = 0;           // the unwinding states it has
    std::vector<TryBlock> tries;
};

struct Functions {
    std::vector<Function> functions;
    std::size_t try_blocks() const {
        std::size_t n = 0;
        for (const Function& f : functions) n += f.tries.size();
        return n;
    }
    std::size_t handlers() const {
        std::size_t n = 0;
        for (const Function& f : functions)
            for (const TryBlock& t : f.tries) n += t.handlers.size();
        return n;
    }
};

namespace x86 {
// The FuncInfos of a 32-bit image that have try blocks. Empty for an image that is not 32-bit x86 or has none.
Functions find(const formats::pe::Image& image);

// Where the pieces of code begin that destroy a function's objects when an exception goes through it (the actions of every FuncInfo's unwind map; addresses).
// The compiler makes them of the destructors its source needs: they are nobody's functions.
std::set<std::uint64_t> cleanups(const formats::pe::Image& image);

// The destructor each of those pieces ends in a jump to, by the piece's address: `lea ecx, [ebp-18h] / jmp ~CString`. A program may call a destructor
// from nowhere else (CB32 of Windows 95 has 248 such jumps to ~CString and no call), and nothing but these jumps says that a function begins there.
// Or a call and a return, in code built without optimisation.
std::map<std::uint64_t, std::uint64_t> destructors(const formats::pe::Image& image);
}  // namespace x86

namespace x64 {
// The functions of an x64 image whose unwind information names a FuncInfo of __CxxFrameHandler4 (the compressed form: a one-byte header, then
// the offsets of the maps, each number 1 to 5 bytes with their count in its low bits) and that have try blocks. A function is the code its
// .pdata entry covers (`begin`..`end`, RVAs); a handler's `handler` is the RVA of its funclet, which has a .pdata entry of its own. Empty for
// an image that is not x64 or has none.
Functions find(const formats::pe::Image& image);
}  // namespace x64

}  // namespace cb::symbols::cpp_eh
