// translate/backends/c/entry.hpp -- the C back end on the typed tree, answering its entry points in-process: the arguments as JSON
// text, the answer as JSON text in the tagged form with its status; native_l2::Library hands such a call here. `function` and
// `flags` also take the module's facts typed (facts.hpp) in place of their JSON argument, and `function` then answers typed.
//
//     if (ctree::handles(fn)) auto [status, answer] = ctree::call(fn, arguments_json);
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/json_fwd.hpp"
#include "translate/backends/c/facts.hpp"

namespace cb::translate::ctree {

// Whether `fn` is one of the C back end's entry points (function, flags, the module planners, the type queries, module, fragment,
// expr, condition ...), not the C++17 back end's or the L2 core's.
bool handles(std::string_view fn);

// What the writer wrote otherwise than the tree spells it: at the `at`th node of the body's walk (native_l2::Handed).
struct Handed {
    std::size_t at = 0;
    std::string what, node, text;
};

// The facts of a `function` or `flags` call given typed (their argument in the JSON is then null), and where `function`'s answer
// goes: its C text, the facts it left, and (when its arguments ask) what it handed.
struct Typed {
    const Given* given = nullptr;
    std::string* text = nullptr;
    Left* left = nullptr;
    std::vector<Handed>* handed = nullptr;
};

// An entry's failure, as the library names it ("Decline", "missing" ...): native_l2 throws it as its own (Declined, LibraryError).
struct Fault : std::runtime_error {
    std::string type;
    Fault(std::string t, const std::string& message) : std::runtime_error(message), type(std::move(t)) {}
};

// The 16-bit module's planners, typed (a Fault when they fail):
// the fields of a segment's structure laid out as its declaration's lines (none when they overlap);
std::optional<std::vector<std::string>> seg_layout(const std::vector<std::pair<std::int64_t, std::string>>& fields);
// the declarations the module's functions agree on, from each one's heading (null: none), in the module's order;
OrderedMap<std::string, std::string> prototypes(const std::vector<std::pair<std::string, const HeadingFacts*>>& headings);
// what each function is given of the module's segments as values: the plans by function, the back end's own documents (as text).
Plans segment_plan(const SegmentPlanInput& in);
// helpers that work in their caller's frame: from each function's "frame" report (its text; null: none) and whether it keeps a frame.
Plans caller_frame_plan(const OrderedMap<std::string, std::optional<std::string>>& reports, const OrderedMap<std::string, bool>& frames);

// The questions asked of one function's document, typed (a Fault when they fail). `doc` is the document's JSON text as the
// library writes it: its tree is made once and kept while later calls bring the same text, as `call` keeps it.
std::string signature(std::string_view doc);
ModuleNames module_names32(std::string_view doc);
std::set<std::string> type_names(std::string_view doc);
std::vector<std::string> parameter_names(std::string_view doc);
std::vector<StructAccess> struct_accesses(std::string_view doc, const std::string& param);
// the function's flags in the module, from the facts it was given (null: none);
std::set<std::string> flags(std::string_view doc, const Given* given);
// the arguments a 32-bit definition with this heading takes (none: it does not say).
std::optional<std::int64_t> takes_of(const std::string& heading);

// The C text of a node, a type and a module, typed (a Fault when they fail; `node`, `type`, `doc` as L2's JSON):
std::string expression(const Json& node);                       // an expression (expr)
std::string branch_condition(const Json& node, bool inner);     // a branch's condition, bracketed (condition)
std::string fragment_of(const Json& node);                      // a MachineFragment as its module's C holds it (fragment)
std::string type_of(const Json& type, const std::string& name, bool far);   // a declaration of `name`, or the type alone (type_text)
ModuleText module_of(const Json& doc, std::span<const std::string> moved);  // a Module document (module)
// ... and of C text (call_arguments: arguments_at; stack_words: words; definition_of: parameters; argument_stack_words:
// argument_words, `types` {name: its C type}).
ArgumentList call_arguments(const std::string& text, std::int64_t open_paren);
std::optional<std::int64_t> stack_words(const std::string& type);
std::optional<Definition> definition_of(const std::string& text);
std::optional<std::int64_t> argument_stack_words(const std::string& argument, const Json& types);

// The call answered: {0, the answer} or {1, the error ({"type", "message", "facts"})}, the answer JSON in the tagged form. With
// `typed`, a `function` call's answer on success is in *typed (the answer's text is then empty).
std::pair<int, std::string> call(std::string_view fn, std::string_view arguments_json, const Typed* typed = nullptr);

}  // namespace cb::translate::ctree
