// translate/backends/c/entry.cpp -- the C back end on the typed tree called typed (entry.hpp): the facts given and left converted to
// and from the values its passes read, each document made a tree (l2::from_json), a failure thrown as a Fault; and its JSON entry for
// the case corpus's replay.
#include "translate/backends/c/entry.hpp"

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
#include "translate/backends/c/ctree.hpp"
#include "translate/l2.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 3)
#endif
#include "translate/support/pyjson.hpp"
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

V text_set(const std::set<std::string>* items) {
    std::vector<V> out;
    if (items != nullptr) {
        out.reserve(items->size());
        for (const std::string& s : *items) out.emplace_back(s);
    }
    return V::set(std::move(out));
}

template <class Map>
V text_dict(const Map* map) {
    V out = V::dict();
    if (map != nullptr)
        for (const auto& [k, v] : *map) out.set(V(k), V(v));
    return out;
}

V given_value(const Given& g) {
    V w = V::dict();
    auto add_plans = [&] {
        if (g.plans != nullptr)
            for (const auto& [key, text] : *g.plans) w.set(V(key), py::json_parse(text, true));
    };
    if (g.lane == Lane::win16) {
        w.set("distance", g.distance ? V(*g.distance) : V());
        w.set("model", g.model ? V(*g.model) : V());
        w.set("far_return", V(g.far_return));
        w.set("selector", g.selector ? V(static_cast<long long>(*g.selector)) : V());
        V widths = V::dict();
        if (g.have_widths) {
            widths.set(V(true), text_dict(&g.widths_far));
            widths.set(V(false), text_dict(&g.widths_near));
        }
        w.set("widths", widths);
        std::vector<V> loads;
        for (const std::int64_t n : g.loads) loads.emplace_back(static_cast<long long>(n));
        w.set("loads", V::set(std::move(loads)));
        w.set("export", V(g.exported));
        w.set("loadds", V(g.loadds));
        V ss = V::list(), ds = V::list();
        for (const std::int64_t n : g.ss_stores) ss.append(V(static_cast<long long>(n)));
        for (const std::int64_t n : g.ds_stores) ds.append(V(static_cast<long long>(n)));
        w.set("ss_stores", ss);
        w.set("ds_stores", ds);
        w.set("selector_structs", V(g.selector_structs));
        w.set("callee_pops", V(g.callee_pops));
        w.set("without_notes", V(g.without_notes));
        V values = V::dict();
        for (const auto& [value, import] : g.selector_values)
            values.set(V(static_cast<long long>(value)), V::tuple({V(import.first), V(import.second)}));
        w.set("selector_values", values);
        if (!g.code_places.empty()) {
            V places = V::dict();
            for (const auto& [node, text] : g.code_places) places.set(V(static_cast<long long>(node)), V(text));
            w.set("code_places", places);
        }
    } else if (g.lane == Lane::powerpc) {
        w.set("lane", V("powerpc"));
        w.set("functions", text_set(g.functions));
        return w;   // (the module's own plans are not given to it)
    } else {
        w.set("functions", text_set(g.functions));
        w.set("struct_sizes", text_dict(g.struct_sizes));
        w.set("called_through", text_set(g.called_through));
        w.set("without_notes", V(g.without_notes));
        w.set("aliases", text_dict(g.aliases));
        w.set("pointer_globals", text_set(g.pointer_globals));
        w.set("takes", text_dict(g.takes));
        if (g.struct_fields) {
            V structures = V::dict();
            for (const auto& [param, planned] : *g.struct_fields) {
                V fields = V::dict();
                for (const auto& [offset, field] : planned.fields)
                    fields.set(V(static_cast<long long>(offset)), V::tuple({V(field.type), V(field.size)}));
                structures.set(V(param), V::tuple({V(planned.structure), fields}));
            }
            w.set("struct_fields", structures);
        }
    }
    add_plans();
    return w;
}

std::string text_or_empty(const V& v) { return v.is_str() ? v.str() : std::string(); }
std::set<std::string> text_set_of(const V& v) {
    std::set<std::string> out;
    if (v.is_seq() || v.is_set())
        for (const V& x : v.seq()) out.insert(text_or_empty(x));
    return out;
}

// What the passes left in the facts (facts_out's keys), typed.
Left left_of(const V& w) {
    Left out;
    if (!w.is_dict()) return out;
    if (w.get("declared").is_str()) out.declared = w.get("declared").str();
    if (w.get("registers").is_str()) out.registers = w.get("registers").str();
    out.structs_used = text_set_of(w.get("structs_used"));
    out.novalue = py::truthy(w.get("novalue"));
    if (py::truthy(w.get("interrupts")))
        for (const V& t : w.get("interrupts").seq()) {
            if (!t.is_seq() || t.seq().size() < 2) continue;
            Interrupt i;
            i.vector = static_cast<std::uint32_t>(t.seq()[0].as_int());
            for (const V& r : t.seq()[1].seq()) i.registers.push_back(text_or_empty(r));
            out.interrupts.insert(std::move(i));
        }
    if (py::truthy(w.get("selector_decls")))
        for (const V& x : w.get("selector_decls").seq()) out.selector_decls.push_back(text_or_empty(x));
    if (py::truthy(w.get("selector_shared")))
        for (const auto& [structure, per] : w.get("selector_shared").items())
            for (const auto& [function, fields] : per.items())
                for (const auto& [offset, type] : fields.items())
                    out.selector_shared[text_or_empty(structure)][text_or_empty(function)][offset.as_int()] = text_or_empty(type);
    if (py::truthy(w.get("selector_imports")))
        for (const auto& [import, how] : w.get("selector_imports").items()) out.selector_imports[text_or_empty(import)] = text_or_empty(how);
    if (py::truthy(w.get("names"))) {
        const V& u = w.get("names");
        NamesUsed n;
        n.called = text_set_of(u.get("called"));
        n.called_through = text_set_of(u.get("called_through"));
        if (u.get("globals").is_seq() || u.get("globals").is_set())
            for (const V& g : u.get("globals").seq())
                if (g.is_seq() && g.seq().size() >= 2) n.globals.insert({text_or_empty(g.seq()[0]), text_or_empty(g.seq()[1])});
        if (u.get("segments").is_seq() || u.get("segments").is_set())
            for (const V& s : u.get("segments").seq()) n.segments.insert(s.as_int());
        n.mk_fp = py::truthy(u.get("mk_fp"));
        out.names = std::move(n);
    }
    if (py::truthy(w.get("heading"))) {
        const V& x = w.get("heading");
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
        out.heading = std::move(h);
    }
    if (w.get("code_reads").is_dict()) {
        const V& r = w.get("code_reads");
        CodeReads c;
        auto pair_of = [](const V& p) { return std::pair<std::int64_t, std::int64_t>(p.seq().at(0).as_int(), p.seq().at(1).as_int()); };
        c.reads = r.get("reads").as_int();
        if (r.get("places").is_dict())
            for (const auto& [k, v] : r.get("places").items()) c.places.emplace_back(k.as_int(), v.as_int());
        if (r.get("events").is_seq())
            for (const V& e : r.get("events").seq()) c.events.emplace_back(text_or_empty(e.seq().at(0)), pair_of(e.seq().at(1)));
        if (r.get("unknown").is_seq())
            for (const V& u : r.get("unknown").seq()) c.unknown.push_back(text_or_empty(u));
        if (r.get("each").is_seq())
            for (const V& g : r.get("each").seq()) {
                std::vector<std::pair<std::int64_t, std::int64_t>> got;
                for (const V& p : g.seq()) got.push_back(pair_of(p));
                c.each.push_back(std::move(got));
            }
        if (r.get("unsafe").is_seq())
            for (const V& u : r.get("unsafe").seq()) c.unsafe.push_back(u.is_str() ? u.str() : py::json_tagged(u));
        out.code_reads = std::move(c);
    }
    // (the plan the back end made for the module to carry, in its own written form)
    if (w.has("frame")) out.plans.insert_or_assign("frame", py::json_tagged(w.get("frame")));
    return out;
}

std::vector<Handed> handed_of(const V& handed) {
    std::vector<Handed> out;
    if (!handed.is_seq()) return out;
    for (const V& h : handed.seq()) {
        const auto& e = h.seq();
        out.push_back(Handed{static_cast<std::size_t>(e.at(0).as_int()), text_or_empty(e.at(1)), text_or_empty(e.at(2)), text_or_empty(e.at(3))});
    }
    return out;
}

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

V heading_value(const HeadingFacts* h) {
    V w = V::dict();
    if (h == nullptr) return w;
    if (h->params) {
        V list = V::list();
        for (const auto& [name, type] : h->params->list) list.append(V::tuple({V(name), V(type)}));
        w.set("params", V::tuple({V(h->params->text), list}));
    } else {
        w.set("params", V());
    }
    V types = V::dict();
    for (const auto& [name, type] : h->types) types.set(V(name), V(type));
    w.set("types", types);
    V calls = V::list();
    for (const auto& [callee, args] : h->calls) {
        V a = V::list();
        for (const std::string& x : args) a.append(V(x));
        calls.append(V::tuple({V(callee), a}));
    }
    w.set("calls", calls);
    w.set("declaration", V(h->declaration));
    w.set("fastcall", V(h->fastcall));
    return w;
}

// {function: {key: document}} as the planners answer it, each document as its text.
Plans plans_of(const V& v) {
    Plans out;
    if (!v.is_dict()) return out;
    for (const auto& [name, keys] : v.items()) {
        OrderedMap<std::string, std::string>& one = out[text_or_empty(name)];
        if (keys.is_dict())
            for (const auto& [key, document] : keys.items()) one.insert_or_assign(text_or_empty(key), py::json_tagged(document));
    }
    return out;
}

V pair_value(std::int64_t a, std::int64_t b) { return V::tuple({V(static_cast<long long>(a)), V(static_cast<long long>(b))}); }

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
    return guarded([&] {
        V given = V::dict(), order = V::list();
        for (const auto& [name, heading] : headings) {
            given.set(V(name), heading_value(heading));
            order.append(V(name));
        }
        const V r = ctree::prototypes(given, order);
        OrderedMap<std::string, std::string> out;
        if (r.is_dict())
            for (const auto& [name, declaration] : r.items()) out.insert_or_assign(text_or_empty(name), text_or_empty(declaration));
        return out;
    });
}

Plans segment_plan(const SegmentPlanInput& in) {
    return guarded([&] {
        V functions = V::list(), where = V::dict(), sites = V::dict(), code = V::list();
        for (const auto& [va, name] : in.functions) functions.append(V::tuple({V(static_cast<long long>(va)), V(name)}));
        std::vector<V> near;
        for (const std::string& n : in.near) near.emplace_back(n);
        for (const auto& [va, place] : in.where) where.set(V(static_cast<long long>(va)), pair_value(place.first, place.second));
        for (const auto& [seg, list] : in.sites) {
            V l = V::list();
            for (const auto& [off, target] : list) l.append(pair_value(off, target));
            sites.set(V(static_cast<long long>(seg)), l);
        }
        for (const std::int64_t seg : in.code) code.append(V(static_cast<long long>(seg)));
        std::vector<V> other;
        for (const std::int64_t seg : in.other_data) other.emplace_back(static_cast<long long>(seg));
        return plans_of(ctree::segment_plan(functions, V::set(std::move(near)), where, sites, code, V(static_cast<long long>(in.data_segment)),
                                            V::set(std::move(other)), V(static_cast<long long>(in.first_selector))));
    });
}

Plans caller_frame_plan(const OrderedMap<std::string, std::optional<std::string>>& reports, const OrderedMap<std::string, bool>& frames) {
    return guarded([&] {
        V r = V::dict(), f = V::dict();
        for (const auto& [name, frame] : reports) r.set(V(name), frame ? py::json_parse(*frame, true) : V());
        for (const auto& [name, keeps] : frames) f.set(V(name), V(keeps));
        return plans_of(ctree::caller_frame_plan(r, f));
    });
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

std::vector<std::string> text_list_of(const V& v) {
    std::vector<std::string> out;
    if (v.is_seq() || v.is_set())
        for (const V& x : v.seq()) out.push_back(text_or_empty(x));
    return out;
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

ModuleNames module_names32(std::string_view doc) {
    return guarded([&] {
        const V r = ctree::module_names32(tree_of(doc));
        ModuleNames out;
        out.names = text_set_of(r.get("names"));
        out.calls = text_set_of(r.get("calls"));
        out.called_through = text_set_of(r.get("called_through"));
        if (r.get("arity").is_seq() || r.get("arity").is_set())
            for (const V& pair : r.get("arity").seq()) out.arity.emplace_back(text_or_empty(pair.seq().at(0)), pair.seq().at(1).as_int());
        return out;
    });
}

std::set<std::string> type_names(std::string_view doc) {
    return guarded([&] { return text_set_of(ctree::type_names(tree_of(doc))); });
}

std::vector<std::string> parameter_names(std::string_view doc) {
    return guarded([&] { return text_list_of(ctree::parameter_names(tree_of(doc))); });
}

std::vector<StructAccess> struct_accesses(std::string_view doc, const std::string& param) {
    return guarded([&] {
        std::vector<StructAccess> out;
        const V r = ctree::struct_accesses(tree_of(doc), V(param));
        if (r.is_seq())
            for (const V& t : r.seq()) out.push_back({text_or_empty(t.seq().at(0)), text_or_empty(t.seq().at(1)), t.seq().at(2).as_int()});
        return out;
    });
}

std::string function_text(std::string_view doc, std::span<const std::string> moved, const std::optional<std::set<std::string>>& far,
                          const Given* given, Left* left, std::vector<Handed>* handed) {
    // (as the writer is called: on a large stack, outside a Scope -- it makes its own)
    std::string out;
    std::exception_ptr failed;
    run_on_big_stack([&] {
        try {
            const X tree = tree_of(doc);
            V names = V::list();
            for (const std::string& m : moved) names.append(V(m));
            V far_names;
            if (far) {
                far_names = V::list();
                for (const std::string& n : *far) far_names.append(V(n));
            }
            const V facts = given != nullptr ? given_value(*given) : V();
            if (handed != nullptr) {
                V h;
                out = function(tree, names, far_names, facts, &h);
                *handed = handed_of(h);
            } else {
                out = function(tree, names, far_names, facts);
            }
            if (left != nullptr) *left = left_of(facts_out(facts));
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

std::set<std::string> flags(std::string_view doc, const Given* given) {
    return deep([&] { return text_set_of(ctree::flags(tree_of(doc), given != nullptr ? given_value(*given) : V::dict())); });
}

std::optional<std::int64_t> takes_of(const std::string& heading) {
    return guarded([&]() -> std::optional<std::int64_t> {
        const V r = ctree::takes32(heading);
        if (r.is_none()) return std::nullopt;
        return r.as_int();
    });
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
        V names = V::list();
        for (const std::string& m : moved) names.append(V(m));
        const V r = ctree::module(X::node(l2::from_json(arena, said(doc))), names);
        ModuleText out;
        out.text = text_or_empty(r.seq().at(0));
        for (const auto& [name, assembly] : r.seq().at(1).items()) out.assembly.insert_or_assign(text_or_empty(name), text_or_empty(assembly));
        return out;
    });
}

ArgumentList call_arguments(const std::string& text, std::int64_t open_paren) {
    return guarded([&] {
        const V r = ctree::arguments_at(text, open_paren);
        return ArgumentList{text_list_of(r.seq().at(0)), r.seq().at(1).as_int()};
    });
}

std::optional<std::int64_t> stack_words(const std::string& type) {
    return guarded([&]() -> std::optional<std::int64_t> {
        const V r = ctree::words_of(type);
        if (r.is_none()) return std::nullopt;
        return r.as_int();
    });
}

std::optional<Definition> definition_of(const std::string& text) {
    return guarded([&]() -> std::optional<Definition> {
        const V r = ctree::parameters(text);
        if (r.is_none()) return std::nullopt;
        Definition out;
        out.heading = text_or_empty(r.seq().at(0));
        for (const V& p : r.seq().at(1).seq()) out.parameters.emplace_back(text_or_empty(p.seq().at(0)), text_or_empty(p.seq().at(1)));
        return out;
    });
}

std::optional<std::int64_t> argument_stack_words(const std::string& argument, const Json& types) {
    return guarded([&]() -> std::optional<std::int64_t> {
        V given = V::dict();
        if (types.is_object())
            for (const auto& [name, type] : types.items()) given.set(V(name), V(type.is_string() ? type.get<std::string>() : type.dump()));
        const V r = ctree::argument_words(argument, given);
        if (r.is_none()) return std::nullopt;
        return r.as_int();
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
V dispatch(const std::string& fn, const V& args, V& facts_seen, Docs& docs) {
    if (fn == "function") {
        facts_seen = arg(args, 3);
        const X doc = docs.node(arg(args, 0));
        if (py::truthy(arg(args, 4))) {   // (and what the writer wrote otherwise than the tree spells it)
            V handed;
            std::string text = function(doc, arg(args, 1), arg(args, 2), facts_seen, &handed);
            return V::tuple({V(text), facts_out(facts_seen), handed});
        }
        std::string text = function(doc, arg(args, 1), arg(args, 2), facts_seen);
        return V::tuple({V(text), facts_out(facts_seen)});
    }
    if (fn == "module") return module(docs.node(arg(args, 0)), arg(args, 1));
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
        one("module_names32", [&] { return module_names32(doc); });
        one("type_names", [&] { return type_names(doc); });
        one("parameter_names", [&] { return parameter_names(doc); });
        one("signature", [&] { return V(signature(doc)); });
        if (out.get("signature").is_str()) one("takes32", [&] { return takes32(out.get("signature").str()); });
        return out;
    }
    Scope scope;
    if (fn == "flags") return flags(docs.node(arg(args, 0)), arg(args, 1));
    if (fn == "signature") return V(signature(docs.node(arg(args, 0))));
    if (fn == "type_text")
        return V(type_text(docs.type(arg(args, 0)), py::truthy(arg(args, 1)) ? arg(args, 1).str() : std::string(), py::truthy(arg(args, 2))));
    if (fn == "expr") return V(expr(docs.node(arg(args, 0))));
    if (fn == "condition") return V(condition(docs.node(arg(args, 0)), py::truthy(arg(args, 1))));
    if (fn == "module_names32") return module_names32(docs.node(arg(args, 0)));
    if (fn == "type_names") return type_names(docs.node(arg(args, 0)));
    if (fn == "parameter_names") return parameter_names(docs.node(arg(args, 0)));
    if (fn == "struct_accesses") return struct_accesses(docs.node(arg(args, 0)), arg(args, 1));
    if (fn == "takes32") return takes32(arg(args, 0).str());
    if (fn == "prototypes") return prototypes(arg(args, 0), arg(args, 1));
    if (fn == "segment_plan")
        return segment_plan(arg(args, 0), arg(args, 1), arg(args, 2), arg(args, 3), arg(args, 4), arg(args, 5), arg(args, 6), arg(args, 7));
    if (fn == "caller_frame_plan") return caller_frame_plan(arg(args, 0), arg(args, 1));
    if (fn == "seg_layout") return seg_layout(arg(args, 0));
    if (fn == "arguments_at") return arguments_at(arg(args, 0).str(), arg(args, 1).as_int());
    if (fn == "words") return words_of(arg(args, 0).str());
    if (fn == "parameters") return parameters(arg(args, 0).str());
    if (fn == "argument_words") return argument_words(arg(args, 0).str(), arg(args, 1));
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
