// translate/native_l2.hpp -- the back ends on the typed tree (the C back end, translate/backends/c; the C++17 back end,
// translate/backends/cpp17_tree) and the L2 core's round trip and schema check, as one typed client.
//
// Each entry point takes its arguments as a JSON array and answers a JSON value, in-process; `Library::builtin()` is the
// program's own, and a test may stand in its own two functions (`Library(call, free)`). This is the one place that knows the
// wire form. Everything else is typed: each entry point is a method, its arguments are what the entry reads, its result a
// struct, its failure an exception.
//
//     const Library lib = Library::builtin();
//     std::string c = lib.function(doc, moved);                   // C text of one L2 function document
//     ModuleNames names = lib.module_names32(doc);
//
// A document is L2 JSON (translate/l2.hpp writes and reads it as typed nodes; the entry points take it as the `Json` it
// is). What JSON has no word for, the entries say tagged: a tuple as {"$t": [...]}, a set as {"$s": [...]}, a dict with keys
// that are not text as {"$d": [[key, value], ...]}, a float that is not finite as {"$f": "nan"}. The facts a function is
// written with and the plans the module planners answer are made of those (a record of text, numbers, tuples and dicts of
// other keys per entry): they are passed and returned as `Json` with the tags as they are; everything with a fixed shape is
// typed. An integer above the 64-bit range is not kept whole.
//
// Errors. A failure an entry reports is a LibraryError carrying its word for it (`type()`, one of `fault`'s: "missing", "bad
// value", "wrong type", "out of range", "no such entry", "failed"); a node the C back end does not write is Declined (and
// Cpp17Declined for the C++17 back end's), so a caller that tries a back end and falls back to another catches those.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/arena.hpp"
#include "core/error.hpp"
#include "core/json_fwd.hpp"
#include "core/ordered_map.hpp"
#include "translate/backends/c/facts.hpp"

namespace cb::translate::ir {
struct Node;
}

namespace cb::translate::native_l2 {

// What the C back end wrote otherwise than a function's tree spells it, one node at a time (Library::function's `handed`): its
// passes mark nodes and give them text rather than change the tree, and a caller that compiles the tree itself (build/l2cc) builds
// those nodes from that text. `at` is the node's place in handed_order; `what`: "text" (the expression written as `text`), "cast"
// (the cast's type written as `text`), "gone" (the statement not written), "before" / "after" (a line written before or after the
// statement); `node` the node's kind, as a check that the place is the same node.
struct Handed {
    std::size_t at = 0;
    std::string what, node, text;
};

// A function's tree as the C back end wrote it, and what it wrote otherwise than the tree spells it.
struct Written {
    std::shared_ptr<Arena> arena;   // (the tree's)
    translate::ir::Node* tree = nullptr;
    std::vector<Handed> handed;
};

// A function's nodes in the order Handed::at counts them: the C back end's walk of its body (a node, then its children as its
// document writes them).
std::vector<translate::ir::Node*> handed_order(translate::ir::Node* function);

// The words a LibraryError's type() says (answer_of puts the back ends' own words for them into these).
namespace fault {
inline constexpr std::string_view missing = "missing";            // a key or name the document should have had
inline constexpr std::string_view bad_value = "bad value";        // a value of the right kind but not one it can take
inline constexpr std::string_view wrong_type = "wrong type";      // a value of another kind than the one expected
inline constexpr std::string_view out_of_range = "out of range";  // an index past the end
inline constexpr std::string_view no_entry = "no such entry";     // an entry point the library does not have
inline constexpr std::string_view failed = "failed";              // anything else that stopped the entry
}  // namespace fault

// A back end's own word for an error (the shim of translate/support raises Python's: KeyError, ValueError ...) as fault's.
// A word fault has no counterpart for is kept.
std::string fault_word(std::string_view word);

// An error an entry point reports. `type()` is its word for the kind (fault's, or "Decline" / "Cpp17Decline").
class LibraryError : public Error {
public:
    LibraryError(std::string type, const std::string& message) : Error(message), type_(std::move(type)) {}
    const std::string& type() const { return type_; }
    CB_ERROR_BOILERPLATE(LibraryError)

private:
    std::string type_;
};

// The C back end does not write a node (the caller tries another way).
class Declined : public LibraryError {
public:
    explicit Declined(const std::string& message) : LibraryError("Decline", message) {}
    CB_ERROR_BOILERPLATE(Declined)
};

// The C++17 back end does not write a node.
class Cpp17Declined : public LibraryError {
public:
    explicit Cpp17Declined(const std::string& message) : LibraryError("Cpp17Decline", message) {}
    CB_ERROR_BOILERPLATE(Cpp17Declined)
};

// ---- what the entry points answer -----------------------------------------------------------------------------------

// A module written by the C++17 back end: its header and source, and where each function's body is in the source: {function
// name: (first line, last line)}, so a compiler's error can be pinned on it.
struct Cpp17Unit {
    std::string header;
    std::string source;
    OrderedMap<std::string, std::pair<std::int64_t, std::int64_t>> spans;
};

// A module's C text, and the assembly of what stayed assembly: {function name: its assembly}.
struct ModuleText {
    std::string text;
    OrderedMap<std::string, std::string> assembly;
};

// What a 32-bit function's document names, and one read through a parameter (translate/backends/c/facts.hpp).
using ModuleNames = ctree::ModuleNames;
using StructAccess = ctree::StructAccess;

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

// The schema check: whether the document is L2, and if not why.
struct Validation {
    bool valid = false;
    std::string why;
};

// ---- the entry points -----------------------------------------------------------------------------------------------

// A stand-in's entry point (a test's): the entry's name, its arguments; the answer in `out` (freed with FreeFn), 0 for success.
using CallFn = int (*)(const char* name, const char* arguments, std::size_t length, char** out, std::size_t* out_length);
using FreeFn = void (*)(char* result);
// A stand-in's typed entries (a test's): the C back end's entries that take and answer typed values. Each it does not stand in
// for is refused (LibraryError "no such entry"); an error is thrown as the library throws one (Declined, LibraryError).
struct StandIn {
    virtual ~StandIn() = default;
    virtual std::string function(const Json& doc, const ctree::Given& given, ctree::Left* left) const;
    virtual OrderedMap<std::string, std::string> prototypes(const std::vector<std::pair<std::string, const ctree::HeadingFacts*>>& headings) const;
    virtual ctree::Plans segment_plan(const ctree::SegmentPlanInput& in) const;
    virtual ctree::Plans caller_frame_plan(const OrderedMap<std::string, std::optional<std::string>>& reports,
                                           const OrderedMap<std::string, bool>& frames) const;
    virtual std::optional<std::vector<std::string>> seg_layout(const OrderedMap<std::int64_t, std::string>& fields) const;
    virtual std::string signature(const Json& doc) const;
    virtual std::optional<std::int64_t> takes32(std::string_view heading) const;
    virtual ModuleNames module_names32(const Json& doc) const;
    virtual std::set<std::string> type_names(const Json& doc) const;
    virtual std::vector<std::string> parameter_names(const Json& doc) const;
    virtual std::vector<StructAccess> struct_accesses(const Json& doc, std::string_view param) const;
    virtual std::set<std::string> flags(const Json& doc, const ctree::Given* given) const;
};

// A handle on the entry points; copies share it. A stand-in's calls are serialised.
class Library {
public:
    Library(CallFn call, FreeFn release, std::shared_ptr<const StandIn> typed = nullptr);

    // The program's own: the back ends and the L2 core, in-process.
    static Library builtin();

    // One entry point, arguments already a JSON array and its answer as text: (status, text). Status 0 is success; any other
    // is an error whose text is the JSON {"type", "message", "facts"?}.
    std::pair<int, std::string> call_raw(std::string_view name, std::string_view arguments_json) const;
    // (CB_L2_RECORD: each call kept with its answer; native_l2.cpp)
    static void record(std::string_view fn, std::string_view arguments, int status, std::string_view answer);
    // One entry point with its arguments -> the answer. LibraryError (or its subtypes) for an error status; when `facts` is
    // given, the keys the entry wrote to it (also when it fails) are put in it.
    Json call(std::string_view name, const Json& arguments, Json* facts = nullptr) const;
    Json answer_of(std::string_view name, const std::pair<int, std::string>& raw, Json* facts) const;   // (call_raw's answer, read as call reads it)

    // ---- the C back end (backends/c) ----

    // C text of one function's L2 document. `moved`: the passes of the module's C text done on the tree; `far`: the names of
    // the far pointers, when the decompiler's notes say; `facts`: what the function is written with, changed in place.
    // `handed` (when given): what the writer wrote otherwise than the tree spells it, by node (Handed).
    std::string function(const Json& doc, std::span<const std::string> moved = {},
                         const std::optional<std::set<std::string>>& far = std::nullopt, Json* facts = nullptr,
                         std::vector<Handed>* handed = nullptr) const;
    // The same with the module's facts typed (translate/backends/c/facts.hpp): `left` (when given) receives what writing it left in
    // them (the keys it wrote), typed. In-process only (not a stand-in's library); not kept by CB_L2_RECORD.
    std::string function(const Json& doc, std::span<const std::string> moved, const ctree::Given& given, ctree::Left* left,
                         std::vector<Handed>* handed = nullptr) const;
    // A Module document: its functions as C, and what stayed assembly.
    ModuleText module(const Json& doc, std::span<const std::string> moved) const;
    // A MachineFragment as the C of its module holds it.
    std::string fragment(const Json& node) const;
    // A declaration of `name` of type `type` (an L2 type), or the type alone when `name` is empty. `far`: written __far.
    std::string type_text(const Json& type, std::string_view name = {}, bool far = false) const;
    std::string expr(const Json& expression) const;
    // A branch's condition, bracketed as the decompiler's printer does; `inner`: a loop's (comma separated).
    std::string condition(const Json& expression, bool inner = false) const;
    // The function's flags in the module, as its document and the facts it was given (null: none) say.
    std::set<std::string> flags(const Json& doc, const ctree::Given* given) const;
    // `int2 __cdecl16far sub_1_0000(void)`
    std::string signature(const Json& doc) const;

    // ---- the C++17 back end (backends/cpp17) ----

    // A Unit document of the Python front end as a C++17 module; `api_maps` is the folder of the Java API maps. Cpp17Declined for
    // what it does not write.
    Cpp17Unit cpp17_unit(const Json& unit, std::string_view api_maps) const;
    // A whole Java program (its Unit documents) as C++17 text; `main` names the main class. Cpp17Declined for what it does not write.
    std::string cpp17_program(std::span<const Json> units, const std::optional<std::string>& main) const;
    // The arguments a 32-bit definition with this heading takes; nullopt for a __cdecl one.
    std::optional<std::int64_t> takes32(std::string_view heading) const;
    ModuleNames module_names32(const Json& doc) const;
    // The decompiler's own type names a function's tree uses.
    std::set<std::string> type_names(const Json& doc) const;
    // The parameters' names as the function's heading writes them.
    std::vector<std::string> parameter_names(const Json& doc) const;
    // Every read through `param`.
    std::vector<StructAccess> struct_accesses(const Json& doc, std::string_view param) const;
    // {name: a declaration with its parameters}, in the order of `headings`: (name, the heading of the function's writing; null: none).
    OrderedMap<std::string, std::string> prototypes(const std::vector<std::pair<std::string, const ctree::HeadingFacts*>>& headings) const;
    // The module planners (translate/backends/c/entry.hpp): what each function is given, by function and key.
    ctree::Plans segment_plan(const ctree::SegmentPlanInput& in) const;
    ctree::Plans caller_frame_plan(const OrderedMap<std::string, std::optional<std::string>>& reports, const OrderedMap<std::string, bool>& frames) const;
    // A selector's structure as a declaration's body, from {offset: type}; nullopt when the fields overlap.
    std::optional<std::vector<std::string>> seg_layout(const OrderedMap<std::int64_t, std::string>& fields) const;
    // The arguments of the call whose `(` is at `open_paren` in `text`.
    ArgumentList arguments_at(std::string_view text, std::int64_t open_paren) const;
    // The words a value of C type `type` takes on the stack; nullopt when it does not say.
    std::optional<std::int64_t> words(std::string_view type) const;
    // An older-style definition's heading and parameters; nullopt when `text` is none.
    std::optional<Definition> parameters(std::string_view text) const;
    // The words an argument takes on the stack, given the types of the names in it ({name: type}); nullopt when unknown.
    std::optional<std::int64_t> argument_words(std::string_view argument, const Json& types) const;

    // ---- the L2 core ----

    // The document the typed tree's reader and writer make of `doc` (l2::from_json, l2::to_json), as text in Python's json.dumps form.
    std::string roundtrip_text(const Json& doc) const;
    // Whether `doc` is L2, by the schema (l2.schema.json's text; translate/support/l2schema) -- told the schema once.
    Validation validate(const Json& doc, std::string_view schema_text) const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace cb::translate::native_l2
