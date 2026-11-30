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
#include <set>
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

// A far pointer local the function sets only to one address of the data segment (`piVar1 = (int2 near DS *)0x27c`: the decompiler's
// far conversion of it, which C writes with DS), and uses only through `*`, is that place: each `*piVar1` is `*(int2 near DS *)0x27c`
// (the global g_027c, once named), the assignments and the local go -- the curated `g_getlen -= 0x400` for `*piVar1 = *piVar1 - 0x400`.
// Not where the function assigns DS (the far address is DS as it was then) or the local has a frame slot. How many uses. (collect folds
// a copy first, so the module's globals are decided from the function as it will be written.)
int fold_pointers(Json& doc);
void collect(const Json& doc, Uses& uses);
// The offsets below `data_size` read and written as one scalar or pointer type.
Table decide(const Uses& uses, std::int64_t data_size);
// How the module's header writes a global's type (the decompiler's own spelling: int2, uint1, xunknown4, a pointer `T __far *`).
std::string c_type(const Json& type);
// The function's reads and writes of the table's globals as their names; how many.
int name(Json& doc, const Table& table);

// ---- tables: `*(T *)(i * sizeof(T) + 0x10)` is g_0010[i] ----------------------------------------------------------------------
//
// An array of the data segment the code indexes: a place `*(T near DS *)(E * n + B)` with n the size of T. Each base B inside the
// segment read as one type of that size is an array g_<B> of it, declared in the header as the place it is (`#define g_0010
// ((int2 *)0x10)`: the same address, the same code), its uses g_0010[E]. A base outside the segment is the same array indexed from a
// bias -- the code indexes it by a handle that starts past 0 (LZEXPAND's g_0010[hf - 0x400], the decompiler's `hf * 2 + -0x7f0`) --
// where exactly one array of that element size lies at a whole number of elements from it: g_0010[E - 0x400].
using TableUses = std::map<std::pair<int, std::int64_t>, std::map<std::string, std::int64_t>>;   // (element size, base) -> {type: uses}
struct Array {
    std::string name;
    std::string elem;   // L2 JSON text
    int size = 2;
};
using Arrays = std::map<std::int64_t, Array>;   // base -> array
void collect_tables(const Json& doc, TableUses& uses);
// The bases in the segment indexed as one type, not a global of `scalars` by that name.
Arrays decide_tables(const TableUses& uses, std::int64_t data_size, const Table& scalars);
int name_tables(Json& doc, const Arrays& arrays, std::int64_t data_size);

// ---- addresses: MK_FP(DS, k) is the data at k ------------------------------------------------------------------------------------
//
// A far pointer to the data segment put together from DS (the register on entry, never assigned: the module's data segment) and an
// offset inside it, passed to an import called by its prototype (calls16: lstrcpy(MK_FP(unaff_DS, 0x1e0), lpszFile)), is the data
// there by name, `lstrcpy(g_01e0, lpszFile)`, where no global or array has that offset: each added to `bytes`, and the header declares
// it as the far address it is (`#define g_01e0 ((uint1 __far *)MK_FP(codebreaker_ds(), 0x1e0))`, the same code). (A near place's far
// conversion is not that: Watcom folds `(void __far *)(BYTE *)0x110` to 0:0x110.) How many.
int name_addresses(Json& doc, const Table& globals, const Arrays& arrays, std::int64_t data_size, const std::set<std::string>& prototyped,
                   std::set<std::int64_t>& bytes);

}  // namespace cb::decompile::globals16
