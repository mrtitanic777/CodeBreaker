// translate/native_l2.cpp -- the typed client of the back ends' entry points (see native_l2.hpp).
#include "translate/native_l2.hpp"

#include <algorithm>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>

#include "core/arena.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "translate/backends/c/entry.hpp"
#include "translate/backends/cpp17_tree/entry.hpp"
#include "translate/l2.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 3)   // (Python's value semantics: compiled under their own flags)
#endif
#include "translate/support/l2schema.hpp"
#include "translate/support/pyjson.hpp"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace cb::translate::native_l2 {
namespace {

[[noreturn]] void bad_answer(std::string_view fn, const std::string& what) {
    throw FormatError("native_l2", 0, std::string(fn) + ": " + what);
}

// An answer that is a list, a tuple ({"$t": [...]}) or a set ({"$s": [...]}): its items.
const Json& items(const Json& v) {
    if (v.is_array()) return v;
    if (v.is_object() && v.size() == 1) {
        for (const char* tag : {"$t", "$s"}) {
            const auto it = v.find(tag);
            if (it != v.end() && it->is_array()) return *it;
        }
    }
    throw FormatError("native_l2", 0, "an answer is not a list, tuple or set");
}

std::string text_of(const Json& v) {
    if (!v.is_string()) throw FormatError("native_l2", 0, "an answer is not text");
    return v.get<std::string>();
}

std::int64_t int_of(const Json& v) {
    if (!v.is_number_integer()) throw FormatError("native_l2", 0, "an answer is not an integer");
    return v.get<std::int64_t>();
}

std::set<std::string> string_set(const Json& v) {
    std::set<std::string> out;
    for (const Json& x : items(v)) out.insert(text_of(x));
    return out;
}

std::vector<std::string> string_list(const Json& v) {
    std::vector<std::string> out;
    for (const Json& x : items(v)) out.push_back(text_of(x));
    return out;
}

Json strings_json(std::span<const std::string> v) {
    Json out = Json::array();
    for (const std::string& s : v) out.push_back(s);
    return out;
}

// The text the entries read: ASCII only (every non-ASCII character escaped), as their own writer's.
std::string wire(const Json& arguments) { return arguments.dump(-1, ' ', true); }

// The arguments [doc] or [doc, text] written straight from the document (building an array of them copied the whole document first).
std::string wire_doc(const Json& doc, const std::string* extra = nullptr) {
    std::string text = "[";
    text += wire(doc);
    if (extra != nullptr) {
        text += ',';
        text += wire(Json(*extra));
    }
    text += ']';
    return text;
}

// ---- the L2 core's entry points: the round trip and the schema check ------------------------------------------------

// An error as the entry points answer one: {"type", "message", "facts"} (no facts: these entries have none).
std::string core_error(const std::string& type, const std::string& message) {
    py::V err = py::V::dict();
    err.set("type", py::V(type));
    err.set("message", py::V(message));
    err.set("facts", py::V::dict());
    return py::json_tagged(err);
}

std::mutex schema_lock;
std::shared_ptr<const l2schema::Schema> told_schema;   // what set_schema was last told

// roundtrip_text: the document read into the typed tree and written back, as text in Python's json.dumps form. set_schema: the schema
// the next checks are made by. validate: (whether the document is L2, why not). Anything else: no such entry.
std::pair<int, std::string> core_call(const std::string& fn, std::string_view arguments_json) {
    try {
        if (fn == "roundtrip_text") {
            const Json args = json::parse(arguments_json);
            Arena arena;
            const Json back = l2::to_json(*l2::from_json(arena, args.at(0)));
            return {0, py::json_tagged(py::V(py::json_dump(py::json_parse(back.dump(-1, ' ', true)))))};
        }
        if (fn == "set_schema" || fn == "validate") {
            const py::V args = py::json_parse(std::string(arguments_json), true);
            const py::V& doc = args.size() > 0 ? args[0] : py::NONE;
            if (fn == "set_schema") {
                auto schema = std::make_shared<const l2schema::Schema>(doc);
                std::lock_guard hold(schema_lock);
                told_schema = std::move(schema);
                return {0, py::json_tagged(py::V(true))};
            }
            std::shared_ptr<const l2schema::Schema> schema;
            {
                std::lock_guard hold(schema_lock);
                schema = told_schema;
            }
            if (!schema) return {1, core_error(std::string(fault::failed), "no schema: call set_schema first")};
            std::string why;
            const bool ok = schema->valid(doc, &why);
            return {0, py::json_tagged(py::V::tuple({py::V(ok), py::V(why)}))};
        }
        return {1, core_error(std::string(fault::no_entry), "cbl2 has no entry " + fn)};
    } catch (const py::PyError& e) {
        return {1, core_error(e.type, e.what())};
    } catch (const std::exception& e) {
        return {1, core_error(std::string(fault::failed), std::string("native: ") + e.what())};
    }
}

}  // namespace

struct Library::Impl {
    CallFn call = nullptr;         // a stand-in's (a test's); null: the back ends in this program
    FreeFn release = nullptr;
    std::shared_ptr<const StandIn> typed;   // a stand-in's typed entries
    std::mutex lock;
    std::string schema;            // the schema set_schema was last told
};

Library::Library(CallFn call, FreeFn release, std::shared_ptr<const StandIn> typed) : impl_(std::make_shared<Impl>()) {
    impl_->typed = std::move(typed);
    impl_->call = call;
    impl_->release = release;
}

Library Library::builtin() { return Library(nullptr, nullptr); }

std::pair<int, std::string> Library::call_raw(std::string_view name, std::string_view arguments_json) const {
    const std::string fn(name);
    if (impl_->call == nullptr) {
        // The C back end's entry points (translate/backends/c), the C++17 back end's (cpp17_unit, cpp17_program:
        // translate/backends/cpp17_tree), both on the typed tree, and the L2 core's, all in-process.
        std::pair<int, std::string> r = ctree::handles(fn)       ? ctree::call(fn, arguments_json)
                                        : cpp17tree::handles(fn) ? cpp17tree::call(fn, arguments_json)
                                                                 : core_call(fn, arguments_json);
        record(fn, arguments_json, r.first, r.second);
        return r;
    }
    std::lock_guard hold(impl_->lock);
    char* out = nullptr;
    std::size_t length = 0;
    const int status = impl_->call(fn.c_str(), arguments_json.data(), arguments_json.size(), &out, &length);
    std::string answer = out != nullptr ? std::string(out, length) : std::string();
    if (out != nullptr) impl_->release(out);
    record(fn, arguments_json, status, answer);
    return {status, std::move(answer)};
}

// With CB_L2_RECORD naming a folder, every call and its answer is kept there as a line of JSON ({"fn", "args", "status", "answer"}, the
// arguments and the answer as the text that crossed), one file per process: what the entries answer on a corpus, for a new back end
// to be held to (docs/design/engines.md, item 1).
void Library::record(std::string_view fn, std::string_view arguments, int status, std::string_view answer) {
    static const std::optional<std::string> folder = [] {
        const std::optional<std::string> v = env::get("CB_L2_RECORD");
        return v && !v->empty() ? v : std::nullopt;
    }();
    if (!folder) return;
    static std::mutex lock;
    static std::ofstream file;
    std::lock_guard hold(lock);
    if (!file.is_open()) {
        file.open(fs::from_text(*folder) / ("calls-" + std::to_string(fs::process_id()) + ".jsonl"), std::ios::binary | std::ios::app);
        if (!file) return;
    }
    Json line = Json::object();
    line["fn"] = std::string(fn);
    line["args"] = std::string(arguments);
    line["status"] = status;
    line["answer"] = std::string(answer);
    file << line.dump() << '\n';
    file.flush();
}

Json Library::call(std::string_view name, const Json& arguments, Json* facts) const {
    return answer_of(name, call_raw(name, wire(arguments)), facts);
}

std::string fault_word(std::string_view word) {
    static const std::pair<std::string_view, std::string_view> words[] = {
        {"KeyError", fault::missing},          {"ValueError", fault::bad_value}, {"TypeError", fault::wrong_type},
        {"IndexError", fault::out_of_range},   {"AttributeError", fault::no_entry}, {"RuntimeError", fault::failed},
    };
    for (const auto& [theirs, ours] : words)
        if (word == theirs) return std::string(ours);
    return std::string(word);
}

Json Library::answer_of(std::string_view name, const std::pair<int, std::string>& raw, Json* facts) const {
    const auto& [status, text] = raw;
    Json answer;
    if (!json::try_parse(text, answer)) bad_answer(name, "the answer is not JSON");
    if (status == 0) return answer;
    if (facts != nullptr && answer.is_object() && answer.contains("facts") && answer["facts"].is_object()) {
        if (!facts->is_object()) *facts = Json::object();
        for (const auto& [k, v] : answer["facts"].items()) (*facts)[k] = v;
    }
    const std::string type = answer.is_object() && answer.contains("type") && answer["type"].is_string() ? answer["type"].get<std::string>() : "None";
    const std::string message = answer.is_object() && answer.contains("message") && answer["message"].is_string() ? answer["message"].get<std::string>() : "";
    if (type == "Decline") throw Declined(message);
    if (type == "Cpp17Decline") throw Cpp17Declined(message);
    throw LibraryError(fault_word(type), message);
}

// ---- the C back end -------------------------------------------------------------------------------------------------

std::vector<ir::Node*> handed_order(ir::Node* function) {
    std::vector<ir::Node*> out;
    auto* m = function != nullptr ? ir::get<ir::MethodDecl>(function) : nullptr;
    if (m == nullptr) return out;
    auto into = [&out](auto& self, ir::Node* x) -> void {   // (translate/backends/c's walk_into)
        out.push_back(x);
        ir::visit(*x, [&](auto& k) { k.each_child([&](ir::Node*& c) { self(self, c); }); });
    };
    for (ir::Node* n : ir::statements(m->body))
        if (n != nullptr) into(into, n);
    return out;
}

std::string Library::function(const Json& doc, std::span<const std::string> moved, const std::optional<std::set<std::string>>& far,
                              Json* facts, std::vector<Handed>* handed) const {
    Json far_json(nullptr);
    if (far) {
        far_json = Json::array();
        for (const std::string& name : *far) far_json.push_back(name);   // (a set: already in order)
    }
    // The module's facts are most of what a function's call carries (every function name, every global ...): they go into the
    // arguments by swap, not by copy, and come back out before the answer is merged into them.
    Json arguments = Json::array({doc, strings_json(moved), far_json, Json(nullptr)});
    if (handed != nullptr) arguments.push_back(true);
    if (facts != nullptr) arguments[3].swap(*facts);
    const std::string text = wire(arguments);
    if (facts != nullptr) arguments[3].swap(*facts);
    const Json r = answer_of("function", call_raw("function", text), facts);
    if (facts != nullptr && items(r).size() > 1 && items(r)[1].is_object()) {
        if (!facts->is_object()) *facts = Json::object();
        for (const auto& [k, v] : items(r)[1].items()) (*facts)[k] = v;
    }
    if (handed != nullptr && items(r).size() > 2) {
        for (const Json& h : items(items(r)[2])) {
            const Json& e = items(h);
            handed->push_back(Handed{static_cast<std::size_t>(int_of(e.at(0))), text_of(e.at(1)), text_of(e.at(2)), text_of(e.at(3))});
        }
    }
    return text_of(items(r).at(0));
}

std::string Library::function(const Json& doc, std::span<const std::string> moved, const ctree::Given& given, ctree::Left* left,
                              std::vector<Handed>* handed) const {
    if (impl_->typed) return impl_->typed->function(doc, given, left);
    if (impl_->call != nullptr) throw LibraryError(std::string(fault::failed), "the module's facts typed are for the back ends in this program");
    // [doc, moved, null, null(, true)] as `function` writes it, the facts given typed beside the text
    std::string text = "[";
    text += wire(doc);
    text += ',';
    text += wire(strings_json(moved));
    text += ",null,null";
    if (handed != nullptr) text += ",true";
    text += ']';
    std::string written;
    std::vector<ctree::Handed> handed_typed;
    const ctree::Typed typed{&given, &written, left, handed != nullptr ? &handed_typed : nullptr};
    const std::pair<int, std::string> r = ctree::call("function", text, &typed);
    if (r.first != 0) answer_of("function", r, nullptr);   // (an error: thrown as the library throws it)
    if (handed != nullptr)
        for (ctree::Handed& h : handed_typed) handed->push_back(Handed{h.at, std::move(h.what), std::move(h.node), std::move(h.text)});
    return written;
}

ModuleText Library::module(const Json& doc, std::span<const std::string> moved) const {
    const Json r = call("module", Json::array({doc, strings_json(moved)}));
    ModuleText out;
    out.text = text_of(items(r).at(0));
    for (const auto& [name, assembly] : items(r).at(1).items()) out.assembly.insert_or_assign(name, text_of(assembly));
    return out;
}

Cpp17Unit Library::cpp17_unit(const Json& unit, std::string_view api_maps) const {
    const Json r = call("cpp17_unit", Json::array({unit, std::string(api_maps)}));
    Cpp17Unit out;
    out.header = text_of(items(r).at(0));
    out.source = text_of(items(r).at(1));
    for (const auto& [name, span] : items(r).at(2).items()) {
        out.spans.insert_or_assign(name, std::make_pair(int_of(items(span).at(0)), int_of(items(span).at(1))));
    }
    return out;
}

std::string Library::cpp17_program(std::span<const Json> units, const std::optional<std::string>& main) const {
    Json docs = Json::array();
    for (const Json& u : units) docs.push_back(u);
    return text_of(call("cpp17_program", Json::array({docs, main ? Json(*main) : Json(nullptr)})));
}

std::string Library::fragment(const Json& node) const { return text_of(call("fragment", Json::array({node}))); }

std::string Library::type_text(const Json& type, std::string_view name, bool far) const {
    return text_of(call("type_text", Json::array({type, std::string(name), far})));
}

std::string Library::expr(const Json& expression) const { return text_of(call("expr", Json::array({expression}))); }

std::string Library::condition(const Json& expression, bool inner) const {
    return text_of(call("condition", Json::array({expression, inner})));
}



// ---- a stand-in's typed entries, and the planners typed ---------------------------------------------------------------------

namespace {
[[noreturn]] void not_stood_in(std::string_view entry) {
    throw LibraryError(std::string(fault::no_entry), "the stand-in has no entry " + std::string(entry));
}

// The back end's planner called, its failure thrown as the library's (Declined, LibraryError).
template <class F>
auto planner(F&& f) -> decltype(f()) {
    try {
        return f();
    } catch (const ctree::Fault& e) {
        if (e.type == "Decline") throw Declined(e.what());
        throw LibraryError(fault_word(e.type), e.what());
    }
}
}  // namespace

std::string StandIn::function(const Json&, const ctree::Given&, ctree::Left*) const { not_stood_in("function"); }
OrderedMap<std::string, std::string> StandIn::prototypes(const std::vector<std::pair<std::string, const ctree::HeadingFacts*>>&) const {
    not_stood_in("prototypes");
}
ctree::Plans StandIn::segment_plan(const ctree::SegmentPlanInput&) const { not_stood_in("segment_plan"); }
ctree::Plans StandIn::caller_frame_plan(const OrderedMap<std::string, std::optional<std::string>>&, const OrderedMap<std::string, bool>&) const {
    not_stood_in("caller_frame_plan");
}
std::optional<std::vector<std::string>> StandIn::seg_layout(const OrderedMap<std::int64_t, std::string>&) const { not_stood_in("seg_layout"); }
std::string StandIn::signature(const Json&) const { not_stood_in("signature"); }
std::optional<std::int64_t> StandIn::takes32(std::string_view) const { not_stood_in("takes32"); }
ModuleNames StandIn::module_names32(const Json&) const { not_stood_in("module_names32"); }
std::set<std::string> StandIn::type_names(const Json&) const { not_stood_in("type_names"); }
std::vector<std::string> StandIn::parameter_names(const Json&) const { not_stood_in("parameter_names"); }
std::vector<StructAccess> StandIn::struct_accesses(const Json&, std::string_view) const { not_stood_in("struct_accesses"); }
std::set<std::string> StandIn::flags(const Json&, const ctree::Given*) const { not_stood_in("flags"); }

OrderedMap<std::string, std::string> Library::prototypes(const std::vector<std::pair<std::string, const ctree::HeadingFacts*>>& headings) const {
    if (impl_->typed) return impl_->typed->prototypes(headings);
    if (impl_->call != nullptr) not_stood_in("prototypes");
    return planner([&] { return ctree::prototypes(headings); });
}

ctree::Plans Library::segment_plan(const ctree::SegmentPlanInput& in) const {
    if (impl_->typed) return impl_->typed->segment_plan(in);
    if (impl_->call != nullptr) not_stood_in("segment_plan");
    return planner([&] { return ctree::segment_plan(in); });
}

ctree::Plans Library::caller_frame_plan(const OrderedMap<std::string, std::optional<std::string>>& reports, const OrderedMap<std::string, bool>& frames) const {
    if (impl_->typed) return impl_->typed->caller_frame_plan(reports, frames);
    if (impl_->call != nullptr) not_stood_in("caller_frame_plan");
    return planner([&] { return ctree::caller_frame_plan(reports, frames); });
}

std::optional<std::vector<std::string>> Library::seg_layout(const OrderedMap<std::int64_t, std::string>& fields) const {
    if (impl_->typed) return impl_->typed->seg_layout(fields);
    if (impl_->call != nullptr) not_stood_in("seg_layout");
    std::vector<std::pair<std::int64_t, std::string>> pairs;
    for (const auto& [offset, type] : fields) pairs.emplace_back(offset, type);
    return planner([&] { return ctree::seg_layout(pairs); });
}

ArgumentList Library::arguments_at(std::string_view text, std::int64_t open_paren) const {
    const Json r = call("arguments_at", Json::array({std::string(text), open_paren}));
    return {string_list(items(r).at(0)), int_of(items(r).at(1))};
}

std::optional<std::int64_t> Library::words(std::string_view type) const {
    const Json r = call("words", Json::array({std::string(type)}));
    if (r.is_null()) return std::nullopt;
    return int_of(r);
}

std::optional<Definition> Library::parameters(std::string_view text) const {
    const Json r = call("parameters", Json::array({std::string(text)}));
    if (r.is_null()) return std::nullopt;
    Definition out;
    out.heading = text_of(items(r).at(0));
    for (const Json& p : items(items(r).at(1))) out.parameters.emplace_back(text_of(items(p).at(0)), text_of(items(p).at(1)));
    return out;
}

std::optional<std::int64_t> Library::argument_words(std::string_view argument, const Json& types) const {
    const Json r = call("argument_words", Json::array({std::string(argument), types}));
    if (r.is_null()) return std::nullopt;
    return int_of(r);
}

// ---- the L2 core ----------------------------------------------------------------------------------------------------

std::string Library::roundtrip_text(const Json& doc) const { return text_of(answer_of("roundtrip_text", call_raw("roundtrip_text", wire_doc(doc)), nullptr)); }

Validation Library::validate(const Json& doc, std::string_view schema_text) const {
    bool told = false;
    {
        std::lock_guard hold(impl_->lock);
        told = impl_->schema == schema_text;
    }
    if (!told) {
        const auto [status, answer] = call_raw("set_schema", "[" + std::string(schema_text) + "]");
        if (status != 0) bad_answer("set_schema", answer);
        std::lock_guard hold(impl_->lock);
        impl_->schema = std::string(schema_text);
    }
    const Json r = answer_of("validate", call_raw("validate", wire_doc(doc)), nullptr);
    const Json& pair = items(r);
    return {pair.at(0).is_boolean() ? pair.at(0).get<bool>() : !pair.at(0).is_null(), text_of(pair.at(1))};
}

std::string Library::signature(const Json& doc) const {
    if (impl_->typed) return impl_->typed->signature(doc);
    if (impl_->call != nullptr) not_stood_in("signature");
    return planner([&] { return ctree::signature(wire(doc)); });
}

std::optional<std::int64_t> Library::takes32(std::string_view heading) const {
    if (impl_->typed) return impl_->typed->takes32(heading);
    if (impl_->call != nullptr) not_stood_in("takes32");
    return planner([&] { return ctree::takes_of(std::string(heading)); });
}

ModuleNames Library::module_names32(const Json& doc) const {
    if (impl_->typed) return impl_->typed->module_names32(doc);
    if (impl_->call != nullptr) not_stood_in("module_names32");
    return planner([&] { return ctree::module_names32(wire(doc)); });
}

std::set<std::string> Library::type_names(const Json& doc) const {
    if (impl_->typed) return impl_->typed->type_names(doc);
    if (impl_->call != nullptr) not_stood_in("type_names");
    return planner([&] { return ctree::type_names(wire(doc)); });
}

std::vector<std::string> Library::parameter_names(const Json& doc) const {
    if (impl_->typed) return impl_->typed->parameter_names(doc);
    if (impl_->call != nullptr) not_stood_in("parameter_names");
    return planner([&] { return ctree::parameter_names(wire(doc)); });
}

std::vector<StructAccess> Library::struct_accesses(const Json& doc, std::string_view param) const {
    if (impl_->typed) return impl_->typed->struct_accesses(doc, param);
    if (impl_->call != nullptr) not_stood_in("struct_accesses");
    return planner([&] { return ctree::struct_accesses(wire(doc), std::string(param)); });
}

std::set<std::string> Library::flags(const Json& doc, const ctree::Given* given) const {
    if (impl_->typed) return impl_->typed->flags(doc, given);
    if (impl_->call != nullptr) not_stood_in("flags");
    return planner([&] { return ctree::flags(wire(doc), given); });
}

}  // namespace cb::translate::native_l2
