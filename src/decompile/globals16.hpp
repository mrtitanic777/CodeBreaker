// decompile/globals16.hpp -- a 16-bit module's globals in its data segment, by name instead of by address.
//
//     globals16::Uses uses;
//     for (const Json& doc : functions) globals16::collect(doc, uses);      // every read and write of DS:<offset>, by its type
//     const globals16::Table table = globals16::decide(uses, data_size);   // the offsets every function reads alike: g_0030
//     globals16::name(doc, table);                                          // `*(int2 *)0x30` -> `g_0030`, in place
//
// The decompiler writes a global of the automatic data segment as the place it is: a near pointer through DS to a number,
// dereferenced (`*(int2 *)0x30`). A global is a variable of the module: each offset that every function of the module reads and
// writes as one type becomes a variable of that type, named for its offset (g_0030: the binary gives no names), declared in the
// module's header as the place it is (`#define g_0030 (*(int2 *)0x30)`), so the code is the same code. An offset read as two types
// (a word and the long it is half of) stays a place: which type the variable has is not known.
//
// A pass on each function's L2 tree before the C back end writes it (decompiler.c_from_l2), after frame16 and shape16.
#pragma once

#include <cstdint>
#include <map>
#include <string>

#include "core/json_fwd.hpp"

namespace cb::decompile::globals16 {

// {offset: {the type, as its L2 JSON text: how many reads and writes}}
using Uses = std::map<std::int64_t, std::map<std::string, std::int64_t>>;
struct Global {
    std::string name;
    std::string type;   // L2 JSON text
};
using Table = std::map<std::int64_t, Global>;

void collect(const Json& doc, Uses& uses);
// The offsets below `data_size` read and written as one scalar or pointer type.
Table decide(const Uses& uses, std::int64_t data_size);
// How the module's header writes a global's type (the decompiler's own spelling: int2, uint1, xunknown4, a pointer `T __far *`).
std::string c_type(const Json& type);
// The function's reads and writes of the table's globals as their names; how many.
int name(Json& doc, const Table& table);

}  // namespace cb::decompile::globals16
