// decompile/calls16.hpp -- a 16-bit module's calls to Windows functions in the SDK's argument order.
//
//     const calls16::Signatures known = calls16::signatures(declared);   // {import symbol: its SDK prototype's parameters}
//     calls16::Uses uses;
//     for (const Json& doc : functions) calls16::collect(doc, known, uses);   // does every call fit its prototype?
//     const calls16::Signatures pascal = calls16::decide(known, uses);        // the imports called the SDK's way
//     calls16::order(doc, pascal);   // `KERNEL_15(0x1080,0,0x2040)` -> `KERNEL_15(0x2040, 0x1080)`, in place
//     calls16::declaration("KERNEL_15", pascal.at("KERNEL_15"))   // "extern uint4 __far __pascal KERNEL_15(uint2, uint4);"
//
// Windows' functions are Pascal: the caller pushes the arguments first to last and the callee removes them. The decompiler lists a
// call's arguments as they lie on the stack, word by word -- the last argument first, a DWORD or a far pointer as two words, low
// first -- and the build declares the import __stdcall with an open argument list, which lays them out again as they were pushed. Where
// the SDK's headers declare the function, its arguments are put back in the header's order, each two words of a DWORD or a far pointer
// made one (MAKELONG(lo, hi), MK_FP(seg, off), a number of both), and the import is declared __pascal with the prototype's sizes: the
// same words pushed in the same order. An import is written so only where every call of the module fits its prototype (as many words,
// a parameter's words never split); the others stay as they were.
//
// Watcom's __pascal names the symbol in capitals without the underscore (KERNEL_15; the source form's GlobalAlloc is GLOBALALLOC), so
// the link imports it by that name (build/module_build16, build/functions, build/source_form).
//
// A pass on each function's L2 tree before the C back end writes it (decompiler.c_from_l2), after globals16.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/json_fwd.hpp"

namespace cb::decompile::calls16 {

// One parameter as the call passes it.
struct Param {
    int words = 1;          // 1 or 2
    bool pointer = false;   // a far pointer (two words), else a number
    bool is_signed = false;
    friend bool operator==(const Param&, const Param&) = default;
};
using Signature = std::vector<Param>;              // in the header's order
using Signatures = std::map<std::string, Signature>;   // {import symbol (KERNEL_15): its parameters}

// The words a 16-bit SDK type takes on the stack (1, or 2 for a DWORD, a LONG, a far pointer), or nullopt for one not known.
std::optional<int> sdk_words(std::string_view type);
// A prototype's parameters ((type, name) in the header's order) as a Signature, or nullopt when a type's size is not known.
std::optional<Signature> signature(const std::vector<std::pair<std::string, std::string>>& parameters);

// {import symbol: does every call so far fit its signature}
using Uses = std::map<std::string, bool>;
void collect(const Json& doc, const Signatures& known, Uses& uses);
// The imports called at least once, every call fitting.
Signatures decide(const Signatures& known, const Uses& uses);
// The function's calls of the table's imports in the header's order; how many. A call that does not fit (the tree changed since
// collect saw it) is left as it was and its import added to `misfits`: the module must then not declare that one __pascal.
//
// `constants` names a number passed where the SDK names the parameter's values (GlobalAlloc(0x2040, n) -> GlobalAlloc(GMEM_SHARE |
// GMEM_ZEROINIT, n)): the literal is written so, its value unchanged; each constant written is added to `named` (the header defines it).
using ConstantName = std::function<std::optional<std::string>(const std::string& symbol, std::size_t index, std::size_t count, std::int64_t value)>;
int order(Json& doc, const Signatures& in_sdk_order, std::set<std::string>* misfits = nullptr, const ConstantName* constants = nullptr,
          std::set<std::string>* named = nullptr);

// A function's returns of a number its header names (LZSeek's `return -6` -> `return LZERROR_GLOBLOCK`): the literal written so, its
// value unchanged; each name added to `named`. `name_of` is asked with the value as it is returned; how many.
using ResultName = std::function<std::optional<std::string>(std::int64_t value)>;
int name_results(Json& doc, const ResultName& name_of, std::set<std::string>* named = nullptr);

// The header's declaration of an import called the SDK's way.
std::string declaration(const std::string& symbol, const Signature& signature);
// The symbol Watcom's __pascal gives a C name (capitals, no underscore).
std::string pascal_symbol(std::string_view c_name);

}  // namespace cb::decompile::calls16
