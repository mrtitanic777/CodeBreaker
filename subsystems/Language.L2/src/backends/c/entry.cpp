// translate/backends/c/entry.cpp -- the C back end on the typed tree called typed (entry.hpp): the facts given and left converted to
// and from the values its passes read, each document made a tree (l2::from_json), a failure thrown as a Fault; and its JSON entry for
// the case corpus's replay.
#include "l2/backends/c/entry.hpp"

#include <chrono>
#include <exception>
#include <optional>
#include <cstdlib>
#include <list>
#include <set>
#include <memory>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/big_stack.hpp"
#include "core/json.hpp"
#include "l2/backends/c/ctree.hpp"
#include "l2/l2.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 3)
#endif
#include "l2/support/pyjson.hpp"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace cb::translate::ctree {

namespace {

// the keys of the facts backends/c.function writes (handed back; the others it only reads)
const char* FACT_OUT[] = {"novalue", "registers", "declared", "selector_decls", "selector_shared", "interrupts", "frame",
                          "selector_imports", "code_reads", "names", "heading", "structs_used"};

V facts_out(const V& facts) {
    V out = V::dict();
    if (!facts.is_dict()) return out;
    for (auto k : FACT_OUT)
        if (facts.has(k)) out.set(k, facts.get(k));
    return out;
}

// ---- the facts typed (facts.hpp) as the passes read them, and back -----------------------------------------------------------

std::string text_or_empty(const V& v) { return v.is_str() ? v.str() : std::string(); }
// A document's tree, made once from its text and kept while later calls bring the same text: a module's functions are written in
// turn and asked of again (flags, function, the module's questions, the next pass over the module ...). The writer only reads the
// tree (what it makes is its own), so one tree serves them all. Kept by its text, the least recently used let go past a budget.
struct Held {
    std::string text;
    std::unique_ptr<Arena> arena;
    ir::Node* tree = nullptr;
};
constexpr std::size_t kHeldBytes = 8u << 20;    // (of documents' text, a thread; their trees are some times that)
struct HeldTrees {
    std::list<Held> order;                                                  // the most recently used first
    std::unordered_map<std::string_view, std::list<Held>::iterator> by_text;   // (the key is the held text's own)
    std::size_t bytes = 0;

    ir::Node* find(std::string_view text) {
        const auto it = by_text.find(text);
        if (it == by_text.end()) return nullptr;
        order.splice(order.begin(), order, it->second);
        return it->second->tree;
    }
    ir::Node* add(Held h) {
        bytes += h.text.size();
        order.push_front(std::move(h));
        by_text[order.front().text] = order.begin();
        while (bytes > kHeldBytes && order.size() > 1) {
            by_text.erase(order.back().text);
            bytes -= order.back().text.size();
            order.pop_back();
        }
        return order.front().tree;
    }
};
thread_local HeldTrees held_trees;

ir::Node* held_tree(std::string_view text) { return held_trees.find(text); }

// L2's JSON as the tree's reader wants it: the JSON as written by hand may say less (an inline
// fragment's assembly given as its lines is the text, joined; a function type written by hand without its parameters or
// result says them).
Json said(const Json& j) {
    if (j.is_array()) {
        Json out = Json::array();
        for (const Json& x : j) out.push_back(said(x));
        return out;
    }
    if (!j.is_object()) return j;
    Json out = Json::object();
    for (const auto& [k, x] : j.items()) out[k] = said(x);
    const auto node = j.find("node");
    const bool has_node = node != j.end();
    if (has_node && *node == "MachineFragment" && j.contains("asm") && j["asm"].is_array()) {
        std::string text;
        for (const Json& line : j["asm"]) {
            if (!text.empty()) text += "\n";
            text += line.is_string() ? line.get<std::string>() : line.dump();
        }
        out["asm"] = text;
    }
    if (!has_node && j.value("kind", "") == "fn") {
        if (!out.contains("params")) out["params"] = Json::array();
        if (!out.contains("result")) out["result"] = Json::object();
    }
    return out;
}

}  // namespace

// ---- what the passes left (Wrote), typed and as values ----------------------------------------------------------------------------

namespace {
V text_set(const std::set<std::string>& texts) {
    V out = V::set();
    for (const std::string& t : texts) py::set_add(out, V(t));
    return out;
}
V text_list(const std::vector<std::string>& texts) {
    V out = V::list();
    for (const std::string& t : texts) out.append(V(t));
    return out;
}
V pair_value(const std::pair<std::int64_t, std::int64_t>& p) { return V::tuple({V(p.first), V(p.second)}); }
}  // namespace

HeadingFacts heading_of(const V& x) {
    HeadingFacts h;
    if (py::truthy(x.get("params"))) {
        const V& params = x.get("params");
        HeadingFacts::Params p;
        p.text = text_or_empty(params.seq().at(0));
        for (const V& pair : params.seq().at(1).seq())
            if (pair.is_seq() && pair.seq().size() >= 2) p.list.emplace_back(text_or_empty(pair.seq()[0]), text_or_empty(pair.seq()[1]));
        h.params = std::move(p);
    }
    if (x.get("types").is_dict())
        for (const auto& [name, type] : x.get("types").items()) h.types.insert_or_assign(text_or_empty(name), text_or_empty(type));
    if (x.get("calls").is_seq())
        for (const V& c : x.get("calls").seq()) {
            if (!c.is_seq() || c.seq().size() < 2) continue;
            std::vector<std::string> args;
            for (const V& a : c.seq()[1].seq()) args.push_back(text_or_empty(a));
            h.calls.emplace_back(text_or_empty(c.seq()[0]), std::move(args));
        }
    h.declaration = text_or_empty(x.get("declaration"));
    h.fastcall = py::truthy(x.get("fastcall"));
    return h;
}

Left left_from(const Wrote& w) {
    Left out;
    out.declared = w.declared;
    out.registers = w.registers;
    if (w.structs_used) out.structs_used = *w.structs_used;
    out.novalue = w.novalue;
    if (w.interrupts) out.interrupts = *w.interrupts;
    if (w.selector_decls) out.selector_decls = *w.selector_decls;
    if (w.selector_shared) out.selector_shared = *w.selector_shared;
    if (w.selector_imports) out.selector_imports = *w.selector_imports;
    out.names = w.names;
    out.heading = w.heading;
    out.code_reads = w.code_reads;
    // (the plan the back end made for the module to carry, in its own written form)
    if (w.frame) out.plans.insert_or_assign("frame", *w.frame);
    return out;
}

void write_into(const Wrote& w, const V& facts) {
    if (!facts.is_dict()) return;
    V f = facts;
    if (w.declared) f.set("declared", V(*w.declared));
    if (w.registers) f.set("registers", V(*w.registers));
    if (w.novalue) f.set("novalue", V(true));
    if (w.frame) f.set("frame", py::json_parse(*w.frame, true));
    if (w.structs_used) f.set("structs_used", text_set(*w.structs_used));
    if (w.interrupts) {
        V used = V::set();
        for (const Interrupt& i : *w.interrupts) {
            std::vector<V> r;
            for (const std::string& x : i.registers) r.push_back(V(x));
            py::set_add(used, V::tuple({V(static_cast<std::int64_t>(i.vector)), V::tuple(r)}));
        }
        f.set("interrupts", used);
    }
    if (w.selector_decls) f.set("selector_decls", text_list(*w.selector_decls));
    if (w.selector_shared) {
        V shared = V::dict();
        for (const auto& [structure, per] : *w.selector_shared) {
            V mine = V::dict();
            for (const auto& [function, fields] : per) {
                V fd = V::dict();
                for (const auto& [offset, type] : fields) fd.set(V(offset), V(type));
                mine.set(V(function), fd);
            }
            shared.set(V(structure), mine);
        }
        f.set("selector_shared", shared);
    }
    if (w.selector_imports) {
        V used = V::dict();
        for (const auto& [import, how] : *w.selector_imports) used.set(V(import), V(how));
        f.set("selector_imports", used);
    }
    if (w.code_reads) {
        const CodeReads& c = *w.code_reads;
        V places = V::dict(), events = V::list(), each = V::list();
        for (const auto& [k, v] : c.places) places.set(V(k), V(v));
        for (const auto& [kind, kv] : c.events) events.append(V::tuple({V(kind), pair_value(kv)}));
        for (const auto& got : c.each) {
            V l = V::list();
            for (const auto& kv : got) l.append(pair_value(kv));
            each.append(l);
        }
        V out = V::dict();
        out.set("reads", V(c.reads));
        out.set("places", places);
        out.set("events", events);
        out.set("unknown", text_list(c.unknown));
        out.set("each", each);
        out.set("unsafe", text_list(c.unsafe));
        f.set("code_reads", out);
    }
    if (w.names) {
        const NamesUsed& n = *w.names;
        V globals = V::set(), segments = V::set();
        for (const auto& [prefix, address] : n.globals) py::set_add(globals, V::tuple({V(prefix), V(address)}));
        for (const std::int64_t s : n.segments) py::set_add(segments, V(s));
        V out = V::dict();
        out.set("globals", globals);
        out.set("called_through", text_set(n.called_through));
        out.set("called", text_set(n.called));
        out.set("mk_fp", V(n.mk_fp));
        out.set("segments", segments);
        f.set("names", out);
    }
    if (w.heading) {
        const HeadingFacts& h = *w.heading;
        V params;
        if (h.params) {
            V ps = V::list();
            for (const auto& [name, type] : h.params->list) ps.append(V::tuple({V(name), V(type)}));
            params = V::tuple({V(h.params->text), ps});
        }
        V types = V::dict();
        for (const auto& [name, type] : h.types) types.set(V(name), V(type));
        V calls = V::list();
        for (const auto& [callee, args] : h.calls) calls.append(V::tuple({V(callee), text_list(args)}));
        V out = V::dict();
        out.set("params", params);
        out.set("types", types);
        out.set("calls", calls);
        out.set("declaration", V(h.declaration));
        out.set("fastcall", V(h.fastcall));
        f.set("heading", out);
    }
}


// ---- the 16-bit module's planners, typed ---------------------------------------------------------------------------------------

namespace {

// An entry run as dispatch runs it, its failure a Fault.
template <class F>
auto guarded(F&& f) -> decltype(f()) {
    try {
        Scope scope;
        return f();
    } catch (Fault&) {
        throw;
    } catch (Decline& e) {
        throw Fault("Decline", e.what());
    } catch (py::PyError& e) {
        throw Fault(e.type, e.what());
    } catch (std::exception& e) {
        throw Fault("failed", std::string("native: ") + e.what());
    }
}

}  // namespace

std::optional<std::vector<std::string>> seg_layout(const std::vector<std::pair<std::int64_t, std::string>>& fields) {
    return guarded([&]() -> std::optional<std::vector<std::string>> {
        bool ok = false;
        Strs body = seg_layout_text(fields, ok);
        if (!ok) return std::nullopt;
        return std::vector<std::string>(body.begin(), body.end());
    });
}

OrderedMap<std::string, std::string> prototypes(const std::vector<std::pair<std::string, const HeadingFacts*>>& headings) {
    return guarded([&] { return prototypes_of(headings); });
}

Plans segment_plan(const SegmentPlanInput& in) {
    return guarded([&] { return segment_plan_of(in); });
}

Plans caller_frame_plan(const OrderedMap<std::string, std::optional<std::string>>& reports, const OrderedMap<std::string, bool>& frames) {
    return guarded([&] { return caller_frame_plan_of(reports, frames); });
}

// ---- the questions asked of one function's document, typed ------------------------------------------------------------------

namespace {

// A document's tree from its text: the held one, or made as `call` makes it and held.
X tree_of(std::string_view text) {
    if (ir::Node* tree = held_tree(text)) return X::node(tree);
    Held h;
    h.text = std::string(text);
    h.arena = std::make_unique<Arena>();
    h.tree = l2::from_json(*h.arena, said(json::parse(h.text)));
    return X::node(held_trees.add(std::move(h)));
}

// An entry that recurses as the writer does: run guarded on a large stack (core/big_stack.hpp), its failure thrown here.
template <class F>
auto deep(F&& f) -> decltype(f()) {
    std::optional<decltype(f())> out;
    std::exception_ptr failed;
    run_on_big_stack([&] {
        try {
            out.emplace(guarded(f));
        } catch (...) {
            failed = std::current_exception();
        }
    });
    if (failed) std::rethrow_exception(failed);
    return std::move(*out);
}

}  // namespace

std::string signature(std::string_view doc) {
    return guarded([&] { return ctree::signature(tree_of(doc)); });
}
std::string signature(ir::Node& tree) {
    return guarded([&] { return ctree::signature(X::node(&tree)); });
}

namespace {

ModuleNames names_as_sets(const ModuleNames32& r) { return {r.names.as_set(), r.calls.as_set(), r.called_through.as_set(), r.arity}; }

}  // namespace

ModuleNames module_names32(std::string_view doc) {
    return guarded([&] { return names_as_sets(ctree::module_names32(tree_of(doc))); });
}
ModuleNames module_names32(ir::Node& tree) {
    return guarded([&] { return names_as_sets(ctree::module_names32(X::node(&tree))); });
}

std::set<std::string> type_names(std::string_view doc) {
    return guarded([&] { return ctree::type_names(tree_of(doc)).as_set(); });
}
std::set<std::string> type_names(ir::Node& tree) {
    return guarded([&] { return ctree::type_names(X::node(&tree)).as_set(); });
}

std::vector<std::string> parameter_names(std::string_view doc) {
    return guarded([&] { return ctree::parameter_names(tree_of(doc)); });
}
std::vector<std::string> parameter_names(ir::Node& tree) {
    return guarded([&] { return ctree::parameter_names(X::node(&tree)); });
}

std::vector<StructAccess> struct_accesses(std::string_view doc, const std::string& param) {
    return guarded([&] { return ctree::struct_accesses(tree_of(doc), param); });
}
std::vector<StructAccess> struct_accesses(ir::Node& tree, const std::string& param) {
    return guarded([&] { return ctree::struct_accesses(X::node(&tree), param); });
}

namespace {

// (as the writer is called: on a large stack, outside a Scope -- it makes its own; `tree` gives the function's tree there)
template <class Tree>
std::string text_of_tree(const Tree& tree_given, std::span<const std::string> moved, const std::optional<std::set<std::string>>& far, const Given* given,
                         Left* left, std::vector<Handed>* handed) {
    std::string out;
    std::exception_ptr failed;
    run_on_big_stack([&] {
        try {
            const X tree = tree_given();
            Facts facts;
            if (given != nullptr) facts_from(*given, facts);
            Wrote wrote;
            out = function(tree, std::vector<std::string>(moved.begin(), moved.end()), far, given != nullptr ? &facts : nullptr, handed, &wrote);
            if (left != nullptr) *left = left_from(wrote);
        } catch (Decline& e) {
            failed = std::make_exception_ptr(Fault("Decline", e.what()));
        } catch (py::PyError& e) {
            failed = std::make_exception_ptr(Fault(e.type, e.what()));
        } catch (std::exception& e) {
            failed = std::make_exception_ptr(Fault("failed", std::string("native: ") + e.what()));
        }
    });
    if (failed) std::rethrow_exception(failed);
    return out;
}

}  // namespace

std::string function_text(std::string_view doc, std::span<const std::string> moved, const std::optional<std::set<std::string>>& far,
                          const Given* given, Left* left, std::vector<Handed>* handed) {
    return text_of_tree([&] { return tree_of(doc); }, moved, far, given, left, handed);
}
std::string function_text(ir::Node& tree, std::span<const std::string> moved, const std::optional<std::set<std::string>>& far,
                          const Given* given, Left* left, std::vector<Handed>* handed) {
    return text_of_tree([&] { return X::node(&tree); }, moved, far, given, left, handed);
}

std::set<std::string> flags(std::string_view doc, const Given* given) {
    return deep([&] {
        Facts facts;
        if (given != nullptr) facts_from(*given, facts);
        return ctree::flags(tree_of(doc), facts).as_set();
    });
}

std::optional<std::int64_t> takes_of(const std::string& heading) {
    return guarded([&] { return ctree::takes32(heading); });
}

// ---- the C text of a node, a type and a module, and of C text, typed ----------------------------------------------------------

namespace {

// A node's text written by `write` from its tree, made here for the call.
template <class F>
std::string written(const Json& node, F&& write) {
    return deep([&] {
        Arena arena;
        return write(X::node(l2::from_json(arena, said(node))));
    });
}

}  // namespace

std::string expression(const Json& node) {
    return written(node, [](const X& e) { return ctree::expr(e); });
}

std::string branch_condition(const Json& node, bool inner) {
    return written(node, [inner](const X& e) { return ctree::condition(e, inner); });
}

std::string fragment_of(const Json& node) {
    return written(node, [](const X& e) { return ctree::fragment(e); });
}

std::string type_of(const Json& type, const std::string& name, bool far) {
    return guarded([&] {
        const ir::TypeP t = l2::type_from_json(said(type));
        return ctree::type_text(t.get(), name, far);
    });
}

ModuleText module_of(const Json& doc, std::span<const std::string> moved) {
    return deep([&] {
        Arena arena;
        const ModuleParts r = ctree::module(X::node(l2::from_json(arena, said(doc))), std::vector<std::string>(moved.begin(), moved.end()));
        ModuleText out;
        out.text = r.text;
        for (const auto& [name, assembly] : r.assembly) out.assembly.insert_or_assign(name.value_or(""), assembly);   // (unnamed: "")
        return out;
    });
}

ArgumentList call_arguments(const std::string& text, std::int64_t open_paren) {
    return guarded([&] { return ctree::arguments_at(text, open_paren); });
}

std::optional<std::int64_t> stack_words(const std::string& type) {
    return guarded([&] { return ctree::words_of(type); });
}

std::optional<Definition> definition_of(const std::string& text) {
    return guarded([&] { return ctree::parameters(text); });
}

std::optional<std::int64_t> argument_stack_words(const std::string& argument, const Json& types) {
    return guarded([&]() -> std::optional<std::int64_t> {
        std::map<std::string, std::string> given;
        if (types.is_object())
            for (const auto& [name, type] : types.items()) given[name] = type.is_string() ? type.get<std::string>() : type.dump();
        return ctree::argument_words(argument, [&](const std::string& n) -> const std::string* {
            const auto t = given.find(n);
            return t == given.end() ? nullptr : &t->second;
        });
    });
}


// ---- the case corpus's entry: the back end asked over JSON, as translate/testdata/c_backend_cases.json recorded it --------------

namespace {

const V& arg(const V& args, size_t n) { return n < args.size() ? args[n] : py::NONE; }

V err_of(const std::string& type, const std::string& msg) {
    V e = V::dict(), l = V::list();
    l.append(V(type));
    l.append(V(msg));
    e.set("$err", l);
    return e;
}

// A document as the JSON it was (the library's reader made it values; the tree's reader reads JSON).
Json json_of(const V& v) {
    switch (v.k) {
        case py::K::None: return Json(nullptr);
        case py::K::Bool: return Json(v.b);
        case py::K::Int: return v.u64 ? Json(static_cast<std::uint64_t>(v.i)) : Json(v.i);
        case py::K::Float: return Json(v.f);
        case py::K::Str: return Json(v.str());
        case py::K::List:
        case py::K::Tuple:
        case py::K::Set: {
            Json out = Json::array();
            auto& items = out.get_ref<Json::array_t&>();
            items.reserve(v.seq().size());
            for (const V& x : v.seq()) items.push_back(json_of(x));
            return out;
        }
        case py::K::Dict: {
            Json out = Json::object();
            auto& members = out.get_ref<Json::object_t&>();   // (the keys are a dict's: each once, in order -- no lookup)
            members.reserve(v.items().size());
            for (const auto& [k, x] : v.items()) members.emplace_back(k.is_str() ? k.str() : py::str_of(k), json_of(x));
            // (a function type written by hand may leave out its parameters and result: the back end read those as none, the
            // tree's reader wants them said)
            // (an inline fragment's assembly given as its lines: the tree holds the text, its lines joined)
            if (v.get("node") == "MachineFragment" && v.get("asm").is_list()) {
                Strs lines;
                for (const V& l : v.get("asm").seq()) lines.push_back(py::str_of(l));
                out["asm"] = py::join("\n", lines);
            }
            if (!v.has("node") && v.get("kind") == "fn") {
                if (!out.contains("params")) out["params"] = Json::array();
                if (!out.contains("result")) out["result"] = Json::object();
            }
            return out;
        }
    }
    return Json(nullptr);
}

// One call's documents: the trees of its arguments, kept while it is answered. The first argument, where it is a document, is the
// tree its text made (`first`, held for the next call: `keep`), the others' made from the values the arguments were read as.
struct Docs {
    Arena arena;
    std::vector<ir::TypeP> types;
    std::optional<X> first;
    std::string_view keep;       // the first document's text, when its tree is to be held
    X node(const V& doc) {
        if (first) return *first;
        if (doc.is_none()) return X();
        if (keep.empty()) return X::node(l2::from_json(arena, json_of(doc)));
        Held h;
        h.text = std::string(keep);
        h.arena = std::make_unique<Arena>();
        h.tree = l2::from_json(*h.arena, json_of(doc));
        first = X::node(held_trees.add(std::move(h)));
        return *first;
    }
    const ir::Type* type(const V& doc) {
        types.push_back(l2::type_from_json(json_of(doc)));
        return types.back().get();
    }
};
// ... and from the case corpus's facts (JSON read as values), each where it was said.
void facts_from(const V& w, Facts& f) {
    if (!w.is_dict()) return;
    f.said = py::truthy(w);
    for (const char* key : {"selector_renames", "frame_slots", "frame_calls", "frame_declare", "segment_values", "segment_of", "segment_places"})
        if (py::truthy(w.get(key))) plan_from(key, py::json_tagged(w.get(key)), f);
    auto names = [&](const char* key, std::set<std::string>& own, const std::set<std::string>*& to) {
        if (!w.has(key) || w.get(key).is_none()) return;
        for (const V& x : w.get(key).seq()) own.insert(py::str_of(x));
        to = &own;
    };
    auto numbers = [&](const char* key, std::map<std::string, std::int64_t>& own, const std::map<std::string, std::int64_t>*& to) {
        if (!w.has(key) || w.get(key).is_none()) return;
        for (const auto& [k, v] : w.get(key).items()) own[py::str_of(k)] = v.as_int();
        to = &own;
    };
    names("functions", f.own.functions, f.functions);
    names("called_through", f.own.called_through, f.called_through);
    names("pointer_globals", f.own.pointer_globals, f.pointer_globals);
    numbers("struct_sizes", f.own.struct_sizes, f.struct_sizes);
    numbers("takes", f.own.takes, f.takes);
    if (w.has("aliases") && !w.get("aliases").is_none()) {
        for (const auto& [k, v] : w.get("aliases").items()) f.own.aliases[py::str_of(k)] = py::str_of(v);
        f.aliases = &f.own.aliases;
    }
    if (w.has("struct_fields") && !w.get("struct_fields").is_none()) {
        for (const auto& [param, plan] : w.get("struct_fields").items()) {
            PlannedStruct s;
            s.structure = py::str_of(plan[0]);
            for (const auto& [offset, field] : plan[1].items())
                s.fields[offset.as_int()] = PlannedField{py::str_of(field[0]), static_cast<std::uint32_t>(field[1].as_int())};
            f.own.struct_fields[py::str_of(param)] = std::move(s);
        }
        f.struct_fields = &f.own.struct_fields;
    }
    if (w.has("lane") && w.get("lane").is_str()) f.lane = w.get("lane").str();
    if (w.has("without_notes")) f.without_notes = py::truthy(w.get("without_notes"));
    // --- 16-bit
    if (w.get("distance").is_str()) f.distance = w.get("distance").str();
    if (w.get("model").is_str()) f.model = w.get("model").str();
    f.far_return = py::truthy(w.get("far_return"));
    f.exported = py::truthy(w.get("export"));
    f.loadds = py::truthy(w.get("loadds"));
    f.selector_structs = py::truthy(w.get("selector_structs"));
    f.callee_pops = py::truthy(w.get("callee_pops"));
    f.stack_apart = py::truthy(w.get("stack_apart"));
    if (!w.get("selector").is_none()) f.selector = w.get("selector").as_int();
    if (w.get("widths").is_dict()) {
        const V& widths = w.get("widths");
        if (widths.get(V(true)).is_dict())
            for (const auto& [k, v] : widths.get(V(true)).items()) f.widths_far[py::str_of(k)] = v.as_int();
        if (widths.get(V(false)).is_dict())
            for (const auto& [k, v] : widths.get(V(false)).items()) f.widths_near[py::str_of(k)] = v.as_int();
    }
    if (py::truthy(w.get("loads")))
        for (const V& n : w.get("loads").seq()) f.loads.insert(n.as_int());
    if (py::truthy(w.get("ss_stores")))
        for (const V& n : w.get("ss_stores").seq()) f.ss_stores.push_back(n.as_int());
    if (py::truthy(w.get("ds_stores")))
        for (const V& n : w.get("ds_stores").seq()) f.ds_stores.push_back(n.as_int());
    if (py::truthy(w.get("selector_values")))
        for (const auto& [value, import] : w.get("selector_values").items())
            f.selector_values[value.as_int()] = {py::str_of(import[0]), py::str_of(import[1])};
    if (py::truthy(w.get("code_places")))
        for (const auto& [node, text] : w.get("code_places").items()) f.code_places[node.as_int()] = py::str_of(text);
}

std::vector<std::string> texts_of(const V& v) {
    std::vector<std::string> out;
    if (!v.is_none())
        for (const V& x : v.seq()) out.push_back(py::str_of(x));
    return out;
}

// A corpus function call: its facts as recorded (none: the module said nothing), what the passes left written back into them.
std::string corpus_function(const X& doc, const V& moved, const V& far, const V& facts, std::vector<Handed>* handed) {
    Facts f;
    facts_from(facts, f);
    std::optional<std::set<std::string>> far_names;
    if (!far.is_none()) {
        far_names.emplace();
        for (const V& n : far.seq()) far_names->insert(py::str_of(n));
    }
    Wrote wrote;
    std::string text = function(doc, texts_of(moved), far_names, facts.is_none() ? nullptr : &f, handed, &wrote);
    if (!facts.is_none()) write_into(wrote, facts);
    return text;
}

// The corpus's answers as values, from the back end's typed ones (sets in the order first said).
V texts_value(const std::vector<std::string>& texts, bool set) {
    V out = set ? V::set() : V::list();
    for (const std::string& t : texts)
        if (set) py::set_add(out, V(t));
        else out.append(V(t));
    return out;
}
V names32_value(const ModuleNames32& n) {
    V out = V::dict(), arity = V::list();
    out.set("names", texts_value(n.names.items, true));
    out.set("calls", texts_value(n.calls.items, true));
    out.set("called_through", texts_value(n.called_through.items, true));
    for (const auto& [name, count] : n.arity) arity.append(V::tuple({V(name), V(count)}));
    out.set("arity", arity);
    return out;
}
V takes_value(const std::optional<std::int64_t>& n) { return n ? V(*n) : V(); }

V dispatch(const std::string& fn, const V& args, V& facts_seen, Docs& docs) {
    if (fn == "function") {
        facts_seen = arg(args, 3);
        const X doc = docs.node(arg(args, 0));
        if (py::truthy(arg(args, 4))) {   // (and what the writer wrote otherwise than the tree spells it)
            std::vector<Handed> handed;
            std::string text = corpus_function(doc, arg(args, 1), arg(args, 2), facts_seen, &handed);
            V h = V::list();
            for (const Handed& x : handed) h.append(V::tuple({V(static_cast<long long>(x.at)), V(x.what), V(x.node), V(x.text)}));
            return V::tuple({V(text), facts_out(facts_seen), h});
        }
        std::string text = corpus_function(doc, arg(args, 1), arg(args, 2), facts_seen, nullptr);
        return V::tuple({V(text), facts_out(facts_seen)});
    }
    if (fn == "module") {
        const ModuleParts r = module(docs.node(arg(args, 0)), texts_of(arg(args, 1)));
        V assembly = V::dict();
        for (const auto& [name, text] : r.assembly) assembly.set(name ? V(*name) : V(static_cast<long long>(assembly.size())), V(text));
        return V::tuple({V(r.text), assembly});
    }
    if (fn == "describe") {
        // what a module asks of each function's document, loop after loop, in one call: each entry's value, or {"$err": [its
        // exception's name, message]}
        const X doc = docs.node(arg(args, 0));
        V out = V::dict();
        auto one = [&](const char* name, const std::function<V()>& f) {
            try {
                Scope s;
                out.set(name, f());
            } catch (Decline& e) {
                out.set(name, err_of("Decline", e.what()));
            } catch (py::PyError& e) {
                out.set(name, err_of(e.type, e.what()));
            }
        };
        one("module_names32", [&] { return names32_value(module_names32(doc)); });
        one("type_names", [&] { return texts_value(type_names(doc).items, true); });
        one("parameter_names", [&] { return texts_value(parameter_names(doc), false); });
        one("signature", [&] { return V(signature(doc)); });
        if (out.get("signature").is_str()) one("takes32", [&] { return takes_value(takes32(out.get("signature").str())); });
        return out;
    }
    Scope scope;
    if (fn == "flags") {
        Facts f;
        facts_from(arg(args, 1), f);
        return texts_value(flags(docs.node(arg(args, 0)), f).items, true);
    }
    if (fn == "signature") return V(signature(docs.node(arg(args, 0))));
    if (fn == "type_text")
        return V(type_text(docs.type(arg(args, 0)), py::truthy(arg(args, 1)) ? arg(args, 1).str() : std::string(), py::truthy(arg(args, 2))));
    if (fn == "expr") return V(expr(docs.node(arg(args, 0))));
    if (fn == "condition") return V(condition(docs.node(arg(args, 0)), py::truthy(arg(args, 1))));
    if (fn == "module_names32") return names32_value(module_names32(docs.node(arg(args, 0))));
    if (fn == "type_names") return texts_value(type_names(docs.node(arg(args, 0))).items, true);
    if (fn == "parameter_names") return texts_value(parameter_names(docs.node(arg(args, 0))), false);
    if (fn == "struct_accesses") {
        V out = V::list();
        for (const StructAccess& a : struct_accesses(docs.node(arg(args, 0)), py::str_of(arg(args, 1))))
            out.append(V::tuple({V(a.base), V(a.stars), V(a.offset)}));
        return out;
    }
    if (fn == "takes32") return takes_value(takes32(arg(args, 0).str()));
    if (fn == "prototypes") {
        std::map<std::string, HeadingFacts> held;
        std::vector<std::pair<std::string, const HeadingFacts*>> headings;
        for (const V& n : arg(args, 1).seq()) {
            const std::string name = py::str_of(n);
            const V& h = arg(args, 0).get(n);
            if (py::truthy(h) && !held.count(name)) held.emplace(name, heading_of(h));
            headings.emplace_back(name, held.count(name) ? &held.at(name) : nullptr);
        }
        V out = V::dict();
        for (const auto& [name, declaration] : prototypes_of(headings)) out.set(V(name), V(declaration));
        return out;
    }
    if (fn == "segment_plan") {
        SegmentPlanInput in;
        for (const V& f : arg(args, 0).seq()) in.functions.emplace_back(f[0].as_int(), py::str_of(f[1]));
        if (!arg(args, 1).is_none())
            for (const V& n : arg(args, 1).seq()) in.near.insert(py::str_of(n));
        for (const auto& [va, w] : arg(args, 2).items())
            if (py::truthy(w)) in.where[va.as_int()] = {w[0].as_int(), w[1].as_int()};
        for (const auto& [sg, list] : arg(args, 3).items())
            if (py::truthy(list))
                for (const V& ot : list.seq()) in.sites[sg.as_int()].emplace_back(ot[0].as_int(), ot[1].as_int());
        const V& code = arg(args, 4);
        if (code.is_dict())
            for (const auto& [sg, x] : code.items()) in.code.push_back(sg.as_int());
        else if (!code.is_none())
            for (const V& sg : code.seq()) in.code.push_back(sg.as_int());
        if (py::truthy(arg(args, 5))) in.data_segment = arg(args, 5).as_int();
        if (!arg(args, 6).is_none())
            for (const V& sg : arg(args, 6).seq()) in.other_data.insert(sg.as_int());
        in.first_selector = arg(args, 7).as_int();
        V out = V::dict();
        for (const auto& [name, keys] : segment_plan_of(in)) {
            V one = V::dict();
            for (const auto& [key, text] : keys) one.set(V(key), py::json_parse(text, true));
            out.set(V(name), one);
        }
        return out;
    }
    if (fn == "caller_frame_plan") {
        OrderedMap<std::string, std::optional<std::string>> reports;
        OrderedMap<std::string, bool> frames;
        for (const auto& [name, report] : arg(args, 0).items())
            reports.insert_or_assign(py::str_of(name), py::truthy(report) ? std::optional<std::string>(py::json_tagged(report)) : std::nullopt);
        for (const auto& [name, keeps] : arg(args, 1).items()) frames.insert_or_assign(py::str_of(name), py::truthy(keeps));
        V out = V::dict();
        for (const auto& [name, keys] : caller_frame_plan_of(reports, frames)) {
            V one = V::dict();
            for (const auto& [key, text] : keys) one.set(V(key), py::json_parse(text, true));
            out.set(V(name), one);
        }
        return out;
    }
    if (fn == "seg_layout") {
        std::vector<std::pair<std::int64_t, std::string>> fields;
        for (const auto& [offset, type] : arg(args, 0).items()) fields.emplace_back(offset.as_int(), py::str_of(type));
        bool ok = false;
        const Strs body = seg_layout_text(fields, ok);
        return ok ? texts_value(body, false) : V();
    }
    if (fn == "arguments_at") {
        const ArgumentList a = arguments_at(arg(args, 0).str(), arg(args, 1).as_int());
        V list = V::list();
        for (const std::string& x : a.arguments) list.append(V(x));
        return V::tuple({list, V(a.end)});
    }
    if (fn == "words") {
        const auto w = words_of(arg(args, 0).str());
        return w ? V(*w) : V();
    }
    if (fn == "parameters") {
        const std::optional<Definition> d = parameters(arg(args, 0).str());
        if (!d) return V();
        V ps = V::list();
        for (const auto& [p, t] : d->parameters) ps.append(V::tuple({V(p), V(t)}));
        return V::tuple({V(d->heading), ps});
    }
    if (fn == "argument_words") {
        const V& types = arg(args, 1);
        std::map<std::string, std::string> given;
        if (types.is_dict())
            for (const auto& [name, type] : types.items()) given[py::str_of(name)] = py::str_of(type);
        const auto w = argument_words(arg(args, 0).str(), [&](const std::string& n) -> const std::string* {
            const auto t = given.find(n);
            return t == given.end() ? nullptr : &t->second;
        });
        return w ? V(*w) : V();
    }
    if (fn == "fragment") return V(fragment(docs.node(arg(args, 0))));
    py::raise("no such entry", "the C back end has no entry " + fn);
}

// L2 documents handed over once and then by number ({"$put": n, "$v": doc}, then {"$doc": n}), as the library takes them: a function's
// document goes to several entry points in turn (module_names32, signature, function ...)
std::mutex docs_mu;
std::vector<std::pair<int64_t, V>> held;              // the latest few, newest last

void held_documents(V& args) {
    if (!args.is_list()) return;
    for (auto& a : args.seq()) {
        if (!a.is_dict() || a.size() > 2) continue;
        std::lock_guard<std::mutex> lock(docs_mu);
        if (a.has("$put")) {
            int64_t n = a.get("$put").as_int();
            V doc = a.get("$v");
            held.push_back({n, doc});
            if (held.size() > 2048) held.erase(held.begin());
            a = doc;
        } else if (a.has("$doc") && a.size() == 1) {
            int64_t n = a.get("$doc").as_int();
            bool found = false;
            for (auto& d : held)
                if (d.first == n) {
                    a = d.second;
                    found = true;
                }
            if (!found) py::raise("failed", "l2: document " + std::to_string(n) + " no longer held");
        }
    }
}

// The entries whose first argument is a node's document.
bool takes_document(const std::string& fn) {
    static const char* const names[] = {"function", "module", "describe", "flags", "signature", "expr", "condition",
                                        "module_names32", "type_names", "parameter_names", "struct_accesses", "fragment"};
    for (const char* n : names)
        if (fn == n) return true;
    return false;
}

// Where the first item of a JSON array ends, when it is an object other than a document handed over by number ({"$put" ...},
// {"$doc" ...}): the index just past its "}"; 0 otherwise.
std::size_t first_object_end(const std::string& text) {
    if (text.size() < 3 || text[0] != '[' || text[1] != '{') return 0;
    if (text.compare(2, 5, "\"$put") == 0 || text.compare(2, 5, "\"$doc") == 0) return 0;
    int depth = 0;
    bool in_string = false;
    for (std::size_t i = 1; i < text.size(); i++) {
        const char ch = text[i];
        if (in_string) {
            if (ch == '\\') i++;
            else if (ch == '"') in_string = false;
        } else if (ch == '"') {
            in_string = true;
        } else if (ch == '{' || ch == '[') {
            depth++;
        } else if (ch == '}' || ch == ']') {
            if (--depth == 0) return i + 1;
        }
    }
    return 0;
}

struct Call {
    std::string fn, in;
    std::string out;
    int status = 0;
};

V error_answer(const std::string& type, const std::string& message, const V& facts) {
    V err = V::dict();
    err.set("type", V(type));
    err.set("message", V(message));
    err.set("facts", facts_out(facts));
    return err;
}

void run(Call* c) {
    V facts;
    try {
        Docs docs;
        V args;
        bool read = false;
        const std::size_t end = takes_document(c->fn) ? first_object_end(c->in) : 0;
        if (end != 0) {
            const std::string_view text = std::string_view(c->in).substr(1, end - 1);
            if (ir::Node* tree = held_tree(text)) {   // (the document a call before this one brought: its tree, and the rest read)
                docs.first = X::node(tree);
                args = py::json_parse("[null" + c->in.substr(end), true);
                read = true;
            } else
                docs.keep = text;
        }
        if (!read) {
            args = py::json_parse(c->in, true);
            held_documents(args);
        }
        V result = dispatch(c->fn, args, facts, docs);
        c->out = py::json_tagged(result);
        c->status = 0;
        return;
    } catch (Decline& e) {
        c->out = py::json_tagged(error_answer("Decline", e.what(), facts));
    } catch (py::PyError& e) {
        c->out = py::json_tagged(error_answer(e.type, e.what(), facts));
    } catch (std::exception& e) {
        c->out = py::json_tagged(error_answer("failed", std::string("native: ") + e.what(), facts));
    }
    c->status = 1;
}

// A large stack for the deep entries (the writer recurses as the Python did): core/big_stack.hpp, on a fiber made for the call.
void run_deep(Call* c) {
    run_on_big_stack([c] { run(c); });
}

}  // namespace

std::pair<int, std::string> call(std::string_view fn, std::string_view arguments_json) {
    Call c;
    c.fn = std::string(fn);
    c.in = std::string(arguments_json);
    static const char* const deep[] = {"function", "module", "expr", "condition", "flags"};
    bool big = false;
    for (const char* d : deep) big = big || c.fn == d;
    if (big) run_deep(&c);
    else run(&c);
    return {c.status, std::move(c.out)};
}

}  // namespace cb::translate::ctree
