// decompile/c_text_internal.hpp -- what the parts of c_text (c_text_text.cpp, c_text_flat.cpp, c_text_win16.cpp,
// c_text_code_data.cpp) share. Not an interface: the module's is c_text.hpp.
#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/bytes.hpp"
#include "core/json_fwd.hpp"
#include "decompile/c_text.hpp"

namespace cb::decompile::c_text::internal {

// Is `part` in `s`?
inline bool has(std::string_view s, std::string_view part) { return s.find(part) != std::string_view::npos; }

// ---- the C text of the headers (c_text_text.cpp) -------------------------------------------------------------------------
std::string_view types_text();      // the 32-bit module's types
std::string_view helpers_text();    // ... and the helpers it defines
std::string_view float_bits_text(); // the same bits as a float and as a number
std::string_view powerpc_text();    // ... and what the PowerPC path adds
// The joins, pieces and widenings the core writes for every pair of sizes up to 8 bytes beyond the ones in helpers_text, and the
// processor's floating-point operations it writes by name.
const std::string& x86_helpers();
// The C library functions the x86 helpers declare (a module of its own with a function of such a name drops the declaration).
std::span<const std::string_view> libm_names();

// The C type `uint<size>` for 1, 2, 4 and 8 bytes; `fallback` for another size.
std::string by_size(std::int64_t size, std::string_view fallback = "uint4");
bool is_by_size_type(std::string_view type);

// The structures declared: every name first (`typedef struct s_f_p s_f_p;`, so one may point at another), then each at its exact
// layout -- its fields at their offsets with filler between, the whole its full size, packed (the 32-bit header packs everything;
// a 16-bit structure says so itself). A field type `header` does not know is the bytes it takes.
// `arrays`: a field of some other width than a number's (a vector register's sixteen bytes) is an array of bytes; else its first byte, and the rest room.
std::vector<std::string> struct_decls(const std::vector<StructNote>& structs, std::string_view header, bool far16 = false, bool arrays = false);
// The fields of 9 to 16 bytes: `structure.f_10`, and how many.
std::map<std::string, int> wide_fields(const std::vector<StructNote>& structs);
// {structure name: its bytes}; the first of a name is kept.
std::map<std::string, std::int64_t> struct_sizes(const std::vector<StructNote>& structs);

// A function's x64 C with its statements on values of 9 to 16 bytes (`axVar3 = axVar1 & axVar2;`) made calls of the functions wide_header()
// has, as C has no such numbers; a statement it does not know is left as it is. Before partial_access: a part of up to 8 bytes stays `v._4_4_`.
// `fields`: as wide_fields gives them; `products`: every product and quotient of such values too, whichever half is taken.
std::string wide_values(const std::string& text, const std::map<std::string, int>& fields = {}, bool products = false);
// The same of a function of Windows' convention with `named` named arguments: its list a `va_start`'s (c_text_variadic.cpp).
std::string windows_variadic_body(const std::string& text, int named);
// A call of one of `signed_results` (functions that give back an int4) kept in a variable of eight bytes: zeros above the number, as the register has (c_text_x64.cpp).
std::string four_bytes_kept_in_eight(const std::string& body, const std::set<std::string>& signed_results);
// The decompiler's C of a System V function that takes any number of arguments (its heading ends `, ...)`) with its first part -- the registers stored
// for `va_arg` -- made a `sysv_va_start`; the text as it is for any other (c_text_variadic.cpp).
std::string variadic_body(const std::string& text);
// Where a stack variable is, from its name: `xStack_30` at -0x30 from where the stack was at entry.
std::optional<std::int64_t> stack_place(std::string_view name);
std::string_view wide_header();
std::string_view aes_header();   // (after it, where a text has `__cb_w_aes...`)
// Each text followed by a line break.
std::string lines_of(const std::vector<std::string>& v);

// `<prefix>Ram<8 hex digits>`, whole: (prefix, digits).
std::optional<std::pair<std::string, std::string>> parse_ram_name(std::string_view name);

// The variables of other modules a 32-bit module uses (`_adjust_fdiv` of the C runtime, `KeTickCount` of the kernel). The decompiler has each at a made-up
// address: read whole it is `_KeTickCount`, behind its beginning `iRame3a50274`, and one of a byte is compared as `KdDebuggerEnabled == (code)0x0`.
struct ImportedVariables {
    std::set<std::string> names;
    std::set<std::string> arrays;   // those of them that are tables: the name is the address
    std::map<std::string, std::int64_t> bytes;
    std::vector<std::string> declarations() const;
    // `#define iRame3a50274 (*(int4 *)0xe3a50274)`: the place in the variable
    std::string placed(const std::string& macro, std::span<const std::string> places) const;
    // a function's C with them called by their names
    std::string named(std::string_view text) const;
};
ImportedVariables imported_variables(std::span<const std::string> places, const std::set<std::string>& names, const std::set<std::string>& not_these,
                                     const std::map<Va, std::set<std::int64_t>>& sizes, std::span<const std::string* const> texts);
// ... with each function that is only a jump to an import called by the import's name, as the source had it.
std::string without_stubs(std::string_view text, const std::map<std::string, std::string>& stubs);
// What the texts call of the helpers that are declared only where they are used: the ports (_inp ..), an interrupt (swi), a text stored piece by piece.
std::string helpers_used(std::span<const std::string* const> texts);
// Whether a name stands alone as a value in one of the texts: `x = DefWindowProcA;`, `f(a,DefWindowProcA)`.
bool handed_on(std::string_view name, std::span<const std::string* const> texts);
// Whether one of the texts has the name as a word at all: called, handed on, or its address taken under a cast (`p = (code *)V86TrapDRecovery;`).
bool named_in(std::string_view name, std::span<const std::string* const> texts);
// A function whose callers give it more arguments or fewer, and that takes only the address of the one from which they differ, was written with an open list:
// `int4 __cdecl put(int4 id,xunknown1 a2) { .. = &a2; }` is `put(int4 id,...)`. -> its heading, and `text` with it, or nullopt.
// Whether every call of `name` in the texts has `count` arguments (true where nothing calls it).
bool called_with(std::string_view name, std::size_t count, std::span<const std::string* const> texts);
// What a pointer's variable holds, handed to a parameter that is a fraction of four bytes, is that fraction: `f(*(float4 *)&p)`. {function: which of its parameters are ones}
std::string with_fractions_kept_in_pointers(std::string text, const std::map<std::string, std::vector<bool>, std::less<>>& fractions);
// {which of a heading's parameters are `float4`}; empty where none is
std::vector<bool> fractions_taken(std::string_view heading);
std::optional<std::string> open_list(const std::string& name, const std::string& heading, std::string& text, std::span<const std::string* const> texts);
// Two things of a number of 80 bits that C has no words for: the part of it that is so many bits up (`(uint2)((unkuint10)x >> 0x40)`, its exponent) and its eight
// bytes stored as a double's (`(BADTYPE)x`). (OLEAUT32's ConvFloatToAscii and its dates)
std::string with_parts_of_wide_numbers(std::string text);
// A structure given the 64 bits one of `wide` gives back (`when = (s_time)AddDelta(a,b);`, as C has no such cast): the number stored where it is.
std::string with_numbers_as_structures(std::string text, const std::set<std::string, std::less<>>& wide);
// A function whose blocks lie more than 32 deep in one another has fewer: `if (a) { ... }` with nothing behind it but the ends of blocks and a label is
// `if (!(a)) goto label;`. (Visual C++ of the 1990s takes no more than about fifty; Windows NT 4's AUTOCHK has a Create of 43 checks, each within the last)
std::string with_shallow_blocks(std::string text);
// A text whose calls of the functions given, each with how many arguments it has, have them all: those left out are zeros. (A C function that reads the last of its
// arguments for some values of the first is called without them for the others: `ScsiPortNotification(0,extension,request)`. C takes no such call behind the definition.)
std::string with_all_arguments(std::string text, const std::map<std::string, std::size_t, std::less<>>& parameters);
// `_<prefix>Ram<8 hex digits>`: the core's name for the same place read at another width.
bool is_underscored_ram_name(std::string_view name);
// The C type of a 32-bit/PowerPC global from the decompiler's name prefix (p = pointer to what follows).
std::string ram_type(std::string_view prefix, std::int64_t size, bool called);
// A global type for a 16-bit module.
std::string global_type16(std::string_view prefix, std::int64_t size, std::optional<std::int64_t> elem);
// `(.+)_(\d+)`, whole: an import symbol and its ordinal.
std::optional<std::pair<std::string, std::int64_t>> split_import_symbol(std::string_view symbol);

// ---- the library's documents (c_text_flat.cpp) ---------------------------------------------------------------------------
// A function's L2 document as the library takes it: exactly as written when the notes keep the text (a constant past 64 bits),
// else the tree as JSON.
Json document_json(const FunctionNotes& notes);

// ---- 16-bit (c_text_code_data.cpp, c_text_win16.cpp) --------------------------------------------------------------------
struct CodeData {
    std::vector<std::string> decls;
    std::map<std::int64_t, std::string> defs;
    std::map<std::int64_t, CodeSegmentReport> report;
    std::vector<std::pair<std::string, std::map<std::int64_t, std::string>>> plan;   // {function: {node: "(uint2)member"}}: its code_places
};
// Each number in the C that is a place in a code segment's data, read through CS, written as that place in the segment's
// codebreaker_code_<n>: from what writing each function found (`reports` {function: what the back end found of its reads through CS (null: nothing)},
// in address order; `where` {function: (segment, offset)}).
CodeData code_segment_data(const std::vector<std::pair<std::string, const CodeReads*>>& reports,
                           const std::map<std::string, std::optional<SegOff>>& where, const describe::NeDescription& d,
                           const std::filesystem::path& module);
// {segment: [(offset, segment whose selector the loader puts there)]}: the module's own selector fix-ups (a selector, or the
// selector half of a far pointer), chains followed.
std::map<std::int64_t, std::vector<std::pair<std::int64_t, std::int64_t>>> selector_sites(const std::filesystem::path& module);
// The offsets from BP of the argument words the function at [start, end) of `code` loads as far pointers (`les bx, [bp+6]`).
std::set<std::int64_t> far_loads16(ByteView code, std::int64_t start, std::int64_t end);
// Whether the function at `off` loads DS with the data segment `dgroup` in its prologue.
bool loads_dgroup16(ByteView code, std::int64_t off, std::int64_t dgroup);

}  // namespace cb::decompile::c_text::internal
