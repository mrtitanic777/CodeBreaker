// decompile/structs16.hpp -- a 16-bit module's structure behind a table of handles, once for the module.
//
//     structs16::Uses uses;
//     for (const Json& doc : functions) structs16::collect(doc, import_names, uses);   // each locked pointer's fields, by its table
//     const structs16::Structs s = structs16::decide(uses);                           // one structure per table whose fields agree
//     structs16::name(doc, import_names, s);   // `*(WORD __far *)((BYTE __far *)lpMem + 5)` -> `lpMem->f_5`, in place
//
// A module keeps blocks of memory by their handles in a table of its data segment (LZEXPAND's g_0010: a handle per open file) and
// reaches a block's fields through the far pointer GlobalLock gives for a handle. The block is one structure for the module however
// many functions reach it: a pointer is the table's structure where it is assigned once, from GlobalLock of a local that is assigned
// once from the table (h = g_0010[i]) or that the function stores into the table (g_0010[i] = h). Its fields are the bytes the
// module's functions read and write at an offset from such pointers (`*(WORD __far *)((BYTE __far *)p + 5)`, `*p` at 0): each offset
// one type, of one size, no two overlapping, or the table has no structure. A pointer used otherwise than through its fields --
// stepped, added to -- keeps its type.
//
// The structure is s_<table offset> (s_0010), packed, its gaps bytes; the module's header declares it. Fields change no code: a field
// is the same place as the offset was. A pass on each function's L2 tree before the C back end writes it, after farptr16's join.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "core/json_fwd.hpp"

namespace cb::decompile::structs16 {

using ImportNames = std::map<std::string, std::string>;   // {import symbol: its real name}

// The name the SDK's own spelling gives a value of a handle type (the Hungarian of windows.h: HFILE hf, HWND hwnd ...), or "".
std::string handle_name(std::string_view sdk_type);

// {table: {offset: {(size, type as L2 JSON text): uses}}}; a table whose fields cannot be told is kept as "conflict"
struct Uses {
    std::map<std::string, std::map<std::int64_t, std::map<std::pair<int, std::string>, std::int64_t>>> fields;
    // {table: {offset: {element type as L2 JSON text: uses}}}: a byte array inside the block, indexed (p + i + k)
    std::map<std::string, std::map<std::int64_t, std::map<std::string, std::int64_t>>> arrays;
    // {table: {offset: {size: stores}}}: of `fields`, the uses that store into the place. A store wider than the reads at its offset is
    // the narrower field stored through a cast of its address (`*(WORD __far *)&p->f_3 = 0`) where it overlaps no other field.
    std::map<std::string, std::map<std::int64_t, std::map<int, std::int64_t>>> stores;
    // {table: {offset: {SDK parameter type: passes}}}: a field passed to a Windows function, as the prototype's parameter of that type
    // (_lclose(p->f_0): HFILE). A field passed only as one type the SDK's own names give a name to is named so (HFILE: hf).
    std::map<std::string, std::map<std::int64_t, std::map<std::string, std::int64_t>>> passed;
    std::map<std::string, bool> conflict;
};
// {import symbol: its prototype's parameter types, in the header's order}: the calls are then in that order (calls16).
using ParamTypes = std::map<std::string, std::vector<std::string>>;
void collect(const Json& doc, const ImportNames& imports, Uses& uses, const ParamTypes* params = nullptr);

struct Struct {
    std::string name;   // s_0010
    Json type;          // the L2 record
};
using Structs = std::map<std::string, Struct>;   // table -> its structure
Structs decide(const Uses& uses);
// The header's declaration of a structure (the decompiler's spelling of its fields' types).
std::string declaration(const Struct& s);

int name(Json& doc, const ImportNames& imports, const Structs& structs);

}  // namespace cb::decompile::structs16
