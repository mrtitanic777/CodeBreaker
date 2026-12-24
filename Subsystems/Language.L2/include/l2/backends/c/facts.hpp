// translate/backends/c/facts.hpp -- what a module knows of one function when the C back end writes it (Given), and what writing it
// reported (Left), as typed values: the decompiler fills Given from its module facts and reads Left back (decompile/c_text.hpp's
// ModuleFacts). The back end's passes still read them as its own values (entry.cpp makes those).
//
//     ctree::Given g;  g.lane = ctree::Lane::flat32;  g.functions = &names;
//     ctree::Left left;
//     std::string c = library.function(doc, moved, g, &left);
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/ordered_map.hpp"

namespace cb::translate::ctree {

// An interrupt a module takes: the vector and the registers its call sets. Ordered: the header sorts them.
struct Interrupt {
    std::uint32_t vector = 0;
    std::vector<std::string> registers;
    friend auto operator<=>(const Interrupt&, const Interrupt&) = default;
};
using Interrupts = std::set<Interrupt>;

// A function's heading as the back end reports one: its parameters (the heading text, [(name, type)]) when it parsed, the types it
// names, its calls (callee, arguments as written), its declaration with the argument list left open, and whether it is __fastcall16.
struct HeadingFacts {
    struct Params {
        std::string text;
        std::vector<std::pair<std::string, std::string>> list;
    };
    std::optional<Params> params;
    OrderedMap<std::string, std::string> types;
    std::vector<std::pair<std::string, std::vector<std::string>>> calls;
    std::string declaration;   // `head();`
    bool fastcall = false;
};

// What a function's tree names, as the back end reports it.
struct NamesUsed {
    std::set<std::string> called;           // functions and imports it calls
    std::set<std::string> called_through;   // globals it calls through (they hold function pointers)
    std::set<std::pair<std::string, std::string>> globals;   // (prefix, 8 hex digits of the address) of `<prefix>Ram<addr>`
    std::set<std::int64_t> segments;        // the module's own segments used as values
    bool mk_fp = false;                     // it builds far pointers with MK_FP
};

// A structure field a parameter's accesses were planned as (decompile/struct_text.hpp's FieldType).
struct PlannedField {
    std::string type;
    std::uint32_t size = 0;
};
struct PlannedStruct {
    std::string structure;
    std::map<std::int64_t, PlannedField> fields;   // {offset: field}
};

// What writing a 16-bit function found of its reads through CS: how many, the places its numbers stand for ({k: v}), the calls through
// them ((kind, (k, v))), the names it could not follow, the (k, v) pairs each read came to, and why some are unsafe.
struct CodeReads {
    std::int64_t reads = 0;
    std::vector<std::pair<std::int64_t, std::int64_t>> places;
    std::vector<std::pair<std::string, std::pair<std::int64_t, std::int64_t>>> events;
    std::vector<std::string> unknown;
    std::vector<std::vector<std::pair<std::int64_t, std::int64_t>>> each;
    std::vector<std::string> unsafe;
};

// What a 32-bit function's document names: its own names, the functions it calls, those called through a pointer, and how
// many arguments each call passes.
struct ModuleNames {
    std::set<std::string> names;
    std::set<std::string> calls;
    std::set<std::string> called_through;
    std::vector<std::pair<std::string, std::int64_t>> arity;
};

// One read through a parameter: `base` type, the pointer stars, the byte offset.
struct StructAccess {
    std::string base;
    std::string stars;
    std::int64_t offset = 0;
};

// What the writer wrote otherwise than the tree spells it: at the `at`th node of the body's walk (native_l2::Handed).
struct Handed {
    std::size_t at = 0;
    std::string what, node, text;
};

// A module's C text, and the assembly of what stayed assembly: {function name: its assembly}.
struct ModuleText {
    std::string text;
    OrderedMap<std::string, std::string> assembly;
};

// An older-style definition: its heading and its parameters as (name, type).
struct Definition {
    std::string heading;
    std::vector<std::pair<std::string, std::string>> parameters;
};

// The arguments of a call as written, and the index just after its `)`.
struct ArgumentList {
    std::vector<std::string> arguments;
    std::int64_t end = 0;
};

enum class Lane { flat32, win16, powerpc };

// What the module says of the function. The pointers are the module's (held by the caller for the call): its names and the
// arguments its definitions take, shared by every function of a 32-bit module.
struct Given {
    Lane lane = Lane::flat32;

    // --- 16-bit
    std::optional<std::string> distance;                 // "far" | "near"
    std::optional<std::string> model;                    // "__stdcall16far" ...
    bool far_return = false;
    std::optional<std::int64_t> selector;                // the made-up selector of its code segment
    bool have_widths = false;                            // the segment's bytes were known: the widths are said
    std::map<std::string, std::int64_t> widths_far;      // {a<n>: bytes read through far pointer argument n}, as a far function
    std::map<std::string, std::int64_t> widths_near;     //   ... as a near function
    std::set<std::int64_t> loads;                        // BP offsets of the argument words loaded as far pointers
    bool exported = false;
    bool loadds = false;
    std::vector<std::int64_t> ss_stores;
    std::vector<std::int64_t> ds_stores;
    bool selector_structs = false;
    bool callee_pops = false;
    std::set<std::string> register_callees;              // the module's functions that take arguments in registers
    bool stack_apart = false;                            // SS is not DS (a library runs on its caller's stack)
    std::map<std::int64_t, std::pair<std::string, std::string>> selector_values;   // {made-up value: (import, "segment" | "offset")}
    std::map<std::int64_t, std::string> code_places;     // {node: the code segment's member written there, "(uint2)member"}

    // --- both
    bool without_notes = false;

    // --- 32-bit and PowerPC
    const std::set<std::string>* functions = nullptr;
    const std::map<std::string, std::int64_t>* struct_sizes = nullptr;
    const std::set<std::string>* called_through = nullptr;
    const std::map<std::string, std::string>* aliases = nullptr;
    const std::set<std::string>* pointer_globals = nullptr;
    const std::map<std::string, std::int64_t>* takes = nullptr;
    std::optional<std::map<std::string, PlannedStruct>> struct_fields;   // {parameter: the structure it points at}

    // The plans the module carries from one pass to the next ("frame", "frame_slots", "segment_values" ...): the back end's own
    // documents, as the text it wrote them (not on the PowerPC lane).
    const OrderedMap<std::string, std::string>* plans = nullptr;
};

// What writing the function reported.
// What the module decides for its functions from what writing them all found: {function: {key ("frame_slots", "segment_values"
// ...): the back end's own document, as the text it wrote}}.
using Plans = OrderedMap<std::string, OrderedMap<std::string, std::string>>;

// What a 16-bit module's segment plan is made from (segment_plan): its functions (address, name), those that are near, where each
// address is (segment, offset), the loader's selector fix-ups in each segment ((offset, target segment)), its code segments, its data
// segment, its other data segments, and the first made-up selector.
struct SegmentPlanInput {
    std::vector<std::pair<std::int64_t, std::string>> functions;
    std::set<std::string> near;
    std::map<std::int64_t, std::pair<std::int64_t, std::int64_t>> where;
    std::map<std::int64_t, std::vector<std::pair<std::int64_t, std::int64_t>>> sites;
    std::vector<std::int64_t> code;
    std::int64_t data_segment = 0;
    std::set<std::int64_t> data_as_value;   // functions (by address) that take the data segment's selector as a number and do not set DS to it
    std::set<std::int64_t> other_data;
    std::int64_t first_selector = 0;
};

struct Left {
    std::optional<std::string> declared;                 // 32-bit and PowerPC: its heading as written
    std::optional<std::string> registers;                // "ecx" | "edx": where its first argument(s) travel
    std::set<std::string> structs_used;
    bool novalue = false;
    Interrupts interrupts;
    std::vector<std::string> selector_decls;
    std::map<std::string, std::map<std::string, std::map<std::int64_t, std::string>>> selector_shared;   // {structure: {function: {offset: type}}}
    std::map<std::string, std::string> selector_imports; // import -> "segment" | "offset"
    std::optional<NamesUsed> names;
    std::optional<HeadingFacts> heading;
    std::optional<CodeReads> code_reads;                 // 16-bit
    OrderedMap<std::string, std::string> plans;          // "frame": the back end's documents, as text
};

}  // namespace cb::translate::ctree
