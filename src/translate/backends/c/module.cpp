// translate/backends/c/module.cpp -- backends/c.py's entry points on the typed tree (the L2 core library's cmodule.cc): function
// (one function's C, the passes it is given), flags, signature, and what the module decides from every function (module_names32,
// type_names, prototypes, segment_plan, caller_frame_plan, seg_layout ...), fragment and module.
#include <algorithm>
#include <variant>

#include "translate/backends/c/ctree.hpp"
#include "translate/support/pyjson.hpp"

namespace cb::translate::ctree {

const Strs MOVED{"far", "near_calls", "far_from_stack", "frame_through_ss", "pieces", "segment_registers", "null_is_zero",
                 "global_pointer_steps", "one_name_for_globals", "far_result", "model_word", "joined_arguments", "far_arguments",
                 "void_result", "byte_result", "export", "loadds", "selector_structs", "struct_gaps", "own_segment_calls",
                 "open_arguments", "interrupts", "far_addresses", "far_casts", "entry_sp", "stack_arguments", "far_locals",
                 "far_concat_casts", "buffer_fields", "far_reads", "near_to_far", "stack_segment_stores", "callee_pops",
                 "caller_frame_slots", "selector_imports", "segment_values", "code_segment_reads", "names_used", "heading_facts",
                 "int_result", "register_arguments", "code_pointers", "compare_as_numbers", "keep_frame", "globals_through",
                 "global_widths", "same_cast", "fit_calls", "struct_fields", "wide_address", "homed_arguments", "uint8_result"};
const Strs IN_MODULE{"model_word", "joined_arguments", "far_arguments", "void_result", "byte_result", "export", "loadds",
                     "selector_structs", "struct_gaps", "own_segment_calls", "open_arguments", "interrupts", "far_addresses",
                     "far_casts", "entry_sp", "stack_arguments", "far_locals", "far_concat_casts", "buffer_fields", "far_reads",
                     "near_to_far", "stack_segment_stores", "callee_pops", "caller_frame_slots", "selector_imports",
                     "segment_values", "code_segment_reads", "names_used", "heading_facts", "int_result", "register_arguments",
                     "code_pointers", "compare_as_numbers", "keep_frame", "globals_through", "global_widths", "same_cast",
                     "fit_calls", "struct_fields", "wide_address", "homed_arguments", "uint8_result", "open_arguments"};
const Strs FLAT{"pieces", "null_is_zero", "struct_gaps", "int_result", "register_arguments", "code_pointers", "compare_as_numbers",
                "keep_frame", "globals_through", "global_widths", "same_cast", "fit_calls", "struct_fields"};
const Strs FLAT_ONLY{"int_result", "register_arguments", "code_pointers", "compare_as_numbers", "keep_frame", "globals_through",
                     "global_widths", "same_cast", "fit_calls", "struct_fields", "wide_address", "homed_arguments", "uint8_result"};
const Strs POWERPC{"wide_address", "struct_gaps", "pieces", "compare_as_numbers", "code_pointers", "homed_arguments", "uint8_result",
                   "open_arguments"};

namespace {

bool in_list(const Strs& l, const std::string& x) { return std::find(l.begin(), l.end(), x) != l.end(); }

bool variadic(const X& doc) {
    const ir::FnType* ft = fn_type_of(doc);
    return ft != nullptr && ft->variadic;
}

}  // namespace

std::optional<std::vector<std::pair<std::string, std::string>>> old_style(const X& doc) {
    static const re::Regex F("__fastcall\\w+"), LASTNAME("([A-Za-z_]\\w*)\\s*(?:\\[\\d*\\])?$");
    if (variadic(doc) || lost(doc)) return std::nullopt;
    bool fast = false;
    for (auto& m : mods_of(doc)) fast = fast || F.fullmatch(m);
    if (fast && !type_stack(ret_of(doc)).mods.empty()) return std::nullopt;
    std::vector<std::pair<std::string, std::string>> out;
    for (auto& p : stmts(doc.get("params"))) {
        std::string pn = param_name(p);
        std::string decl = type_text(p.get("type"), pn, now->far.count(pn) != 0);
        re::Match m = LASTNAME.search(decl);
        if (decl.find('(') != std::string::npos || decl.find(')') != std::string::npos || !m) return std::nullopt;
        out.push_back({m.group(1), decl});
    }
    return out;
}

std::map<std::string, std::string> far_pointers_of(const std::vector<X>& locs) {
    static const re::Regex R("([A-Za-z_]\\w*(?: [A-Za-z_]\\w*)?)(?: __far)? \\*(\\w+)");
    std::map<std::string, std::string> out;
    for (auto& v : locs) {
        std::string n = sym_name(v);
        re::Match m = R.fullmatch(type_text(v.get("type"), n, now->far.count(n) != 0));
        if (m) out[m.group(2)] = m.group(1);
    }
    return out;
}

namespace {

// The plans the module carries (the planners' documents, as values), typed.
void plans_from(const V& w, Facts& f) {
    if (py::truthy(w.get("selector_renames")))
        for (const auto& [k, v] : w.get("selector_renames").items()) f.selector_renames[py::str_of(k)] = py::str_of(v);
    if (py::truthy(w.get("frame_slots")))
        for (const auto& [k, v] : w.get("frame_slots").items()) f.frame_slots[k.as_int()] = py::str_of(v);
    if (py::truthy(w.get("frame_calls")))
        for (const auto& [k, v] : w.get("frame_calls").items()) f.frame_calls[py::str_of(k)] = py::str_of(v);
    if (py::truthy(w.get("frame_declare")))
        for (const V& d : w.get("frame_declare").seq()) f.frame_declare.emplace_back(py::str_of(d[0]), py::str_of(d[1]));
    if (py::truthy(w.get("segment_values")))
        for (const auto& [k, v] : w.get("segment_values").items()) f.segment_values[py::str_of(k)] = py::str_of(v);
    if (py::truthy(w.get("segment_of")))
        for (const auto& [k, v] : w.get("segment_of").items()) f.segment_of[py::str_of(k)] = v.as_int();
    if (py::truthy(w.get("segment_places")))
        for (const auto& [k, v] : w.get("segment_places").items()) f.segment_places[{k[0].as_int(), k[1].as_int()}] = py::str_of(v);
}

// The facts the passes read typed (Facts), from the facts given typed: what they were said as when they crossed as values (each
// said on its lane, empty where the module had none).
void facts_from(const Given& g, Facts& f) {
    static const std::set<std::string> no_names;
    static const std::map<std::string, std::int64_t> no_sizes;
    static const std::map<std::string, std::string> no_aliases;
    f.said = true;
    if (g.lane == Lane::powerpc) {   // (the module's own plans are not given to it)
        f.lane = "powerpc";
        f.functions = g.functions != nullptr ? g.functions : &no_names;
        return;
    }
    f.without_notes = g.without_notes;
    if (g.plans != nullptr) {
        V plans = V::dict();
        for (const auto& [key, text] : *g.plans) plans.set(V(key), py::json_parse(text, true));
        plans_from(plans, f);
    }
    if (g.lane == Lane::win16) {
        f.distance = g.distance;
        f.model = g.model;
        f.far_return = g.far_return;
        f.exported = g.exported;
        f.loadds = g.loadds;
        f.selector_structs = g.selector_structs;
        f.callee_pops = g.callee_pops;
        f.selector = g.selector;
        if (g.have_widths) {
            f.widths_far = g.widths_far;
            f.widths_near = g.widths_near;
        }
        f.loads = g.loads;
        f.ss_stores = g.ss_stores;
        f.ds_stores = g.ds_stores;
        f.selector_values = g.selector_values;
        f.code_places = g.code_places;
        return;
    }
    f.functions = g.functions != nullptr ? g.functions : &no_names;
    f.struct_sizes = g.struct_sizes != nullptr ? g.struct_sizes : &no_sizes;
    f.called_through = g.called_through != nullptr ? g.called_through : &no_names;
    f.aliases = g.aliases != nullptr ? g.aliases : &no_aliases;
    f.pointer_globals = g.pointer_globals != nullptr ? g.pointer_globals : &no_names;
    f.takes = g.takes != nullptr ? g.takes : &no_sizes;
    if (g.struct_fields) f.struct_fields = &*g.struct_fields;
}

// ... and from the case corpus's facts (JSON read as values), each where it was said.
void facts_from(const V& w, Facts& f) {
    if (!w.is_dict()) return;
    f.said = py::truthy(w);
    plans_from(w, f);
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

std::string function_in_scope(const X& doc, const V& moved_v, const V& far, const V& facts, const Given* given, Left* left) {
    if (doc.get("node") != "MethodDecl") throw Decline("document " + py::str_of(doc.get("node")));
    const X origin = doc.get("origin");
    bool sixteen = py::truthy(origin) && origin.has("segment");
    std::vector<X> locs = locals_of(doc.get("body"));
    Strs moved;
    for (auto& p : moved_v.seq()) moved.push_back(py::str_of(p));
    if (given == nullptr && facts.is_none()) {
        Strs kept;
        for (auto& p : moved)
            if (!in_list(IN_MODULE, p)) kept.push_back(p);
        moved = kept;
    }
    now->doc = doc;
    if (given != nullptr) facts_from(*given, now->f);
    else facts_from(facts, now->f);
    const Strs& flat = now->f.lane == "powerpc" ? POWERPC : FLAT;
    for (auto& p : moved)
        if (sixteen ? !in_list(FLAT_ONLY, p) : in_list(flat, p)) now->moved.insert(p);
    now->sixteen = sixteen;
    now->locals = locs;
    if (now->has("far")) {
        if (!far.is_none()) {
            for (auto& n : far.seq()) now->far.insert(py::str_of(n));
        } else {
            for (auto& p : stmts(doc.get("params")))
                if (is_far(p.get("type"))) now->far.insert(param_name(p));
            for (auto& v : locs)
                if (is_far(v.get("type"))) {
                    V n = sym_name_v(v);
                    now->far.insert(n.is_none() ? std::string("\x01None") : py::str_of(n));
                }
        }
    }
    if (now->has("open_arguments")) now->old_style = old_style(doc);
    if (now->has("far_addresses")) now->far_pointers = far_pointers_of(locs);
    if (now->has("global_widths")) {
        if (now->f.aliases != nullptr)
            for (const auto& [name, alias] : *now->f.aliases) now->alias[name] = alias;
    }
    if (now->has("far_from_stack") && !now->far.empty()) far_from_stack(doc.get("body"), locs);
    Nodes nodes = walk(doc.get("body"));
    std::set<std::string> arrays = frame_arrays(locs);
    run_passes(nodes, arrays);
    if (!sixteen && (given != nullptr || !facts.is_none())) {
        Pretty em;
        em.open_group();
        em.tag_line();
        signature_em(&em, doc);
        em.close_group();
        now->out.declared = py::join(" ", py::split_ws(em.text()));
    }
    std::string text = function_text(doc, locs);
    if (left != nullptr) *left = left_from(now->out);
    else if (given == nullptr && !facts.is_none()) write_into(now->out, facts);   // (the case corpus's answer)
    return text;
}

}  // namespace

namespace {

// (what the writer wrote otherwise than the tree spells it, by the node's place in the body's walk as it was given -- `nodes`, walked
// before the passes ran: see function's `handed`)
V handed_of(const Nodes& nodes, const Handover& h) {
    V out = V::list();
    auto add = [&](std::size_t at, const char* what, const X& e, const std::string& text) {
        out.append(V::tuple({V(static_cast<long long>(at)), V(what), V(node_kind(e)), V(text)}));
    };
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const X& e = nodes[i].e;
        const Id k = id(e);
        if (auto it = h.whole.find(k); it != h.whole.end()) add(i, "text", e, it->second);
        if (auto it = h.cast_type.find(k); it != h.cast_type.end()) add(i, "cast", e, it->second);
        if (now->gone.count(k)) add(i, "gone", e, "");
        if (const Strs* lines = now->before.get(k))
            for (const std::string& l : *lines) add(i, "before", e, l);
        if (const Strs* lines = now->after.get(k))
            for (const std::string& l : *lines) add(i, "after", e, l);
    }
    return out;
}

}  // namespace

std::string function(const X& doc, const V& moved, const V& far, const V& facts, V* handed, const Given* given, Left* left) {
    Scope s;
    if (handed == nullptr) return function_in_scope(doc, moved, far, facts, given, left);
    Handover h;
    struct Back {
        Handover* was;
        ~Back() { handover = was; }
    } back{handover};
    handover = &h;
    const Nodes walked = walk(doc.get("body"));
    std::string text = function_in_scope(doc, moved, far, facts, given, left);
    *handed = handed_of(walked, h);
    return text;
}

V flags(const X& doc, const V& facts0, const Given* given) {
    Scope s;
    for (auto& p : MOVED)
        if (!in_list(FLAT_ONLY, p)) now->moved.insert(p);
    V facts = py::truthy(facts0) ? facts0 : V::dict();
    if (given != nullptr) facts_from(*given, now->f);
    else facts_from(facts, now->f);
    now->doc = doc;
    const ir::Type* ret = ret_of(doc);
    Heading h = heading(doc);
    bool far_result = is_far(ret);
    bool has;
    std::string shown = result_shown_base(ret, has);
    V out = V::set();
    std::string sr = has && !shown.empty() ? shown : h.result;
    std::string first;
    if (!sr.empty()) {
        auto ws = py::split_ws(sr);
        if (ws.empty()) py::raise("out of range", "list index out of range");
        first = ws[0];
    }
    std::string base = type_stack(ret).base;
    if (base == "void" && first == "xunknown2") py::set_add(out, V("novalue"));
    if (far_result || now->f.far_return) py::set_add(out, V("wide"));
    if (!h.far_model) py::set_add(out, V("near"));
    else if (now->f.exported) py::set_add(out, V("exported_prologue"));
    std::string written = type_text(ret, "", far_result);
    if (has && !shown.empty()) written = shown + written.substr(std::min(written.size(), base.size()));
    Strs b{written};
    b.insert(b.end(), h.mods.begin(), h.mods.end());
    b.insert(b.end(), h.words.begin(), h.words.end());
    std::string before = py::join(" ", b);
    bool wide_first = first == "xunknown4" || first == "int4" || first == "uint4" || first == "undefined4" || first == "float4";
    if (wide_first || (before.find('*') != std::string::npos && before.find("__far") != std::string::npos)) py::set_add(out, V("wide"));
    return out;
}

V module_names32(const X& doc) {
    static const re::Regex RAM("([a-z]+)Ram([0-9a-f]{8})");
    Scope s;
    V names = V::set(), calls = V::set(), through = V::set(), arity = V::list();
    for (auto& np : walk(doc.get("body"))) {
        const X& e = np.e;
        if (at(e, "node") == "Name")
            py::set_add(names, V(name_of(e)));
        else if (at(e, "node") == "Call") {
            const X t = e.get("target");
            V n;
            if (t.is_none()) {
                n = sym_name_v(e);
                if (py::truthy(n)) {
                    py::set_add(names, n);
                    py::set_add(calls, n);
                }
            } else if (t.get("node") == "Name") {
                n = V(name_of(t));
                py::set_add(calls, n);
            } else if (t.get("node") == "Select") {
                n = V(name_of(t));
            } else if (t.get("node") == "Unary" && t.get("op") == "*" && !py::truthy(t.get("postfix")) && at(t, "x").get("node") == "Name" &&
                       RAM.fullmatch(name_of(at(t, "x")))) {
                py::set_add(through, V(name_of(at(t, "x"))));
            }
            if (py::truthy(n)) arity.append(V::tuple({n, V((long long)(py::truthy(e.get("args")) ? e.get("args").size() : 0))}));
        }
    }
    V out = V::dict();
    out.set("names", names);
    out.set("calls", calls);
    out.set("called_through", through);
    out.set("arity", arity);
    return out;
}

V type_names(const X& doc) {
    V out = V::set();
    std::vector<const ir::Type*> todo{doc.get("ret").as_type()};
    for (auto& p : stmts(doc.get("params"))) todo.push_back(p.get("type").as_type());
    for (auto& np : walk(doc.get("body")))
        if (at(np.e, "node") == "Local" || at(np.e, "node") == "Cast") todo.push_back(np.e.get("type").as_type());
    while (!todo.empty()) {
        const ir::Type* t = todo.back();
        todo.pop_back();
        if (t == nullptr) continue;
        if (const auto* c = std::get_if<ir::ClassType>(&t->body)) py::set_add(out, V(c->name));
        const auto* p = std::get_if<ir::PtrType>(&t->body);
        const auto* a = std::get_if<ir::ArrayType>(&t->body);
        todo.push_back(p != nullptr ? p->to.get() : nullptr);
        todo.push_back(a != nullptr ? a->elem.get() : nullptr);
        if (const auto* fp = std::get_if<ir::FnPtrType>(&t->body); fp != nullptr && fp->fn) {
            if (const auto* fn = std::get_if<ir::FnType>(&fp->fn->body)) {
                for (const ir::FnParam& q : fn->params) todo.push_back(q.type.get());
                todo.push_back(fn->result.type.get());
            } else
                todo.push_back(nullptr);
        }
    }
    return out;
}

V parameter_names(const X& doc) {
    Scope s;
    Strs decls;
    for (auto& p : stmts(doc.get("params"))) decls.push_back(type_text(p.get("type"), param_name(p)));
    if (variadic(doc)) decls.push_back("...");
    for (auto& d : decls)
        if (d.find('(') != std::string::npos || d.find(')') != std::string::npos) return V::list();
    V out = V::list();
    for (auto& d : decls) out.append(V(py::lstrip_chars(py::split_ws(py::strip(d)).back(), "*")));
    return out;
}

V struct_accesses(const X& doc, const V& param) {
    Scope s;
    V out = V::list();
    V params = V::tuple({param});
    for (auto& np : walk(doc.get("body"))) {
        auto a = struct_access(np.e, [&](const std::string& p) { return py::contains(params, V(p)); });
        if (a) out.append(V::tuple({V(a->base), V(a->stars), V(a->off)}));
    }
    return out;
}

V takes32(const std::string& head) {
    if (head.find("__cdecl") != std::string::npos || head.find('(') == std::string::npos) return V();
    std::string inside;
    if (head.find(')') != std::string::npos) {
        size_t a = head.find('(') + 1, b = head.rfind(')');
        inside = py::strip(b >= a ? head.substr(a, b - a) : std::string());
    }
    if (inside.empty() || inside == "void") return V(0);
    return V((long long)py::count(inside, ",") + 1);
}

V prototypes(const V& headings, const V& order) {
    static const re::Regex HALVES("\\b(unaff_[SD]S|codebreaker_[sd]s\\(\\))|>>\\s*0x10");
    std::vector<std::pair<V, V>> params;      // name -> its params (head, [(p, t)]) or None
    auto pget = [&](const V& n) -> const V* {
        for (auto& x : params)
            if (x.first == n) return &x.second;
        return nullptr;
    };
    for (auto& n : order.seq()) {
        V h = py::truthy(headings.get(n)) ? headings.get(n) : V::dict();
        V p = h.get("params");
        bool found = false;
        for (auto& x : params)
            if (x.first == n) {
                x.second = p;
                found = true;
            }
        if (!found) params.push_back({n, p});
    }
    std::vector<std::pair<V, std::vector<V>>> want;
    for (auto& np : params) {
        const V& ps = np.second;
        if (!py::truthy(ps) || ps[0].str().find("...") != std::string::npos) continue;
        std::vector<V> ws;
        for (auto& pt : ps[1].seq()) ws.push_back(words_of(py::str_of(pt[1])));
        want.push_back({np.first, ws});
    }
    std::vector<std::pair<V, bool>> ok;
    for (auto& w : want) {
        bool all = true;
        for (auto& x : w.second) all = all && !x.is_none();
        ok.push_back({w.first, all});
    }
    auto okget = [&](const V& n) -> bool* {
        for (auto& x : ok)
            if (x.first == n) return &x.second;
        return nullptr;
    };
    auto wantget = [&](const V& n) -> std::vector<V>* {
        for (auto& x : want)
            if (x.first == n) return &x.second;
        return nullptr;
    };
    for (auto& caller : order.seq()) {
        V h = py::truthy(headings.get(caller)) ? headings.get(caller) : V::dict();
        V types = py::truthy(h.get("types")) ? h.get("types") : V::dict();
        const V& calls = h.get("calls");
        if (!py::truthy(calls)) continue;
        for (auto& call : calls.seq()) {
            V callee = call[0], args = call[1];
            bool* good = okget(callee);
            if (!good || !*good) continue;
            std::vector<V>& w = *wantget(callee);
            bool bad = args.size() != w.size();
            if (!bad)
                for (size_t k = 0; k < w.size(); k++)
                    if (argument_words(py::str_of(args[k]), types) != w[k]) {
                        bad = true;
                        break;
                    }
            if (bad) *good = false;
            else if ((*pget(callee))[0].str().find("__stdcall") != std::string::npos) {
                for (auto& a : args.seq())
                    if (HALVES.search(py::str_of(a))) {
                        *good = false;
                        break;
                    }
            }
        }
    }
    V out = V::dict();
    for (auto& x : ok) {
        if (!x.second) continue;
        const V& ps = *pget(x.first);
        Strs listed;
        for (auto& pt : ps[1].seq()) listed.push_back(py::str_of(pt[1]) + " " + py::str_of(pt[0]));
        std::string l = py::join(", ", listed);
        out.set(x.first, V(py::join(" ", py::split_ws(ps[0].str())) + "(" + (l.empty() ? "void" : l) + ");"));
    }
    return out;
}

V segment_plan(const V& functions, const V& near, const V& where, const V& sites, const V& code, const V& data_segment,
               const V& other_data, const V& first_selector) {
    int64_t fs = first_selector.as_int();
    V own = V::dict();
    for (auto& f : functions.seq()) {
        V va = f[0], n = f[1];
        const V& w = where.get(va);
        V sg = py::truthy(w) ? w[0] : V();
        if (!sg.is_none() && !py::contains(near, n)) own.setdefault(sg, n);
    }
    V sel_expr = V::dict();
    std::vector<V> segs;
    if (code.is_dict())
        for (auto& kv : code.items()) segs.push_back(kv.first);
    else if (!code.is_none())
        segs = code.seq();
    if (py::truthy(data_segment)) segs.push_back(data_segment);
    py::sort_values(segs);
    segs.erase(std::unique(segs.begin(), segs.end(), [](const V& a, const V& b) { return py::eq(a, b); }), segs.end());
    for (auto& sg : segs) {
        int64_t made_up = fs + 8 * (sg.as_int() - 1);
        if (py::eq(sg, data_segment)) sel_expr.set(V(made_up), V("codebreaker_ds()"));
        else if (own.has(sg)) sel_expr.set(V(made_up), V("((uint2)((uint4)(void __far *)&" + py::str_of(own.get(sg)) + " >> 16))"));
    }
    std::vector<V> others = other_data.is_none() ? std::vector<V>() : other_data.seq();
    py::sort_values(others);
    for (auto& sg : others)
        sel_expr.set(V(fs + 8 * (sg.as_int() - 1)),
                     V("((uint2)((uint4)(void __far *)codebreaker_segment_" + std::to_string(sg.as_int()) + " >> 16))"));
    if (!py::truthy(sel_expr)) return V::dict();
    V starts = V::dict();
    for (auto& f : functions.seq()) {
        const V& w = where.get(f[0]);
        if (py::truthy(w)) starts.setdefault(w[0], V::list()).append(w[1]);
    }
    for (auto& kv : starts.items()) py::sort_values(kv.second.seq());
    V at_place = V::dict();
    for (auto& f : functions.seq()) {
        const V& w = where.get(f[0]);
        if (py::truthy(w)) at_place.set(w, f[1]);
    }
    V plan = V::dict();
    for (auto& f : functions.seq()) {
        const V& w = where.get(f[0]);
        if (!py::truthy(w)) continue;
        V sg = w[0];
        int64_t off = w[1].as_int();
        int64_t end = 0x10000;
        for (auto& o : starts.at(sg).seq())
            if (o.as_int() > off) {
                end = o.as_int();
                break;
            }
        std::set<int64_t> wanted;
        const V& ss = sites.get(sg);
        if (py::truthy(ss))
            for (auto& ot : ss.seq()) {
                int64_t o = ot[0].as_int();
                if (off <= o && o < end) wanted.insert(fs + 8 * (ot[1].as_int() - 1));
            }
        V here = V::dict();
        for (auto& kv : sel_expr.items())
            if (wanted.count(kv.first.as_int())) here.set(kv.first, kv.second);
        if (py::truthy(here)) {
            V values = V::dict(), seg_of = V::dict(), places = V::dict();
            std::set<int64_t> segs_here;
            for (auto& kv : here.items()) {
                int64_t v = kv.first.as_int();
                values.set(V("0x" + pyx(v)), kv.second);
                seg_of.set(kv.second, V((v - fs) / 8 + 1));
                segs_here.insert((v - fs) / 8 + 1);
            }
            for (auto& kv : at_place.items())
                if (segs_here.count(kv.first[0].as_int())) places.set(kv.first, kv.second);
            V p = V::dict();
            p.set("segment_values", values);
            p.set("segment_of", seg_of);
            p.set("segment_places", places);
            plan.set(f[1], p);
        }
    }
    return plan;
}

V caller_frame_plan(const V& reports, const V& frames) {
    V plan = V::dict();
    std::map<std::string, std::string> region;
    for (auto& kv : reports.items())
        if (py::truthy(kv.second)) region[py::str_of(kv.first)] = py::str_of(kv.second.at("region"));
    for (auto& nr : reports.items()) {
        const V& name = nr.first;
        V rep = py::truthy(nr.second) ? nr.second : V::dict();
        const V& slots = rep.get("slots");
        if (!py::truthy(slots)) continue;
        std::vector<std::pair<V, V>> callers;
        for (auto& kv : reports.items())
            if (!py::eq(kv.first, name) && py::truthy(kv.second) && py::contains(kv.second.at("named"), name)) callers.push_back(kv);
        bool skip = callers.empty();
        for (auto& c : callers) {
            const V& r = c.second;
            const V& nm = r.at("named").at(name);
            if (!py::truthy(frames.get(c.first)) || py::truthy(r.at("bp")) || nm[0] != nm[1]) skip = true;
        }
        if (skip) continue;
        std::vector<std::pair<std::pair<V, V>, V>> found;
        bool ok = true;
        for (auto& c : callers) {
            const V& r = c.second;
            for (auto& lt : slots.items()) {
                V got = r.at("locals").get(V(lt.first.as_int() + 2));
                V width;
                if (py::truthy(got) && py::str_of(got[0]).find('*') != std::string::npos) width = V(2);
                else if (py::truthy(got)) {
                    auto it = SIZEOF.find(py::strip(py::str_of(got[0])));
                    width = it == SIZEOF.end() ? V() : V(it->second);
                }
                auto sz = SIZEOF.find(py::str_of(lt.second));
                if ((got.is_none() && py::truthy(r.at("arrays"))) ||
                    (!got.is_none() && (sz == SIZEOF.end() ? (py::raise("missing", py::repr(lt.second)), true) : width != V(sz->second))))
                    ok = false;
                found.push_back({{c.first, lt.first}, py::truthy(got) ? got[1] : V()});
            }
        }
        if (!ok) continue;
        V mine = plan.setdefault(name, V::dict());
        mine.set("frame_slots", py::copy_dict(slots));
        for (auto& c : callers) {
            const V& n = c.first;
            Strs args;
            V sorted_slots = py::sorted(slots);
            for (auto& less : sorted_slots.seq()) {
                V f;
                for (auto& x : found)
                    if (py::eq(x.first.first, n) && py::eq(x.first.second, less)) f = x.second;
                std::string local = py::truthy(f) ? py::str_of(f) : "xStack_" + pyx(less.as_int() + 2);
                std::string ty = py::str_of(slots.at(less));
                std::string& reg = region[py::str_of(n)];
                if (!re::rx("(?m)^\\s+[\\w ]+?\\**\\s*" + local + ";$").search(reg)) {
                    V pn = plan.setdefault(n, V::dict());
                    pn.setdefault(V("frame_declare"), V::list()).append(V::tuple({V(ty), V(local)}));
                    reg = "\n  " + ty + " " + local + ";" + reg;
                }
                args.push_back("(" + ty + " __far *)((uint1 __far *)MK_FP(codebreaker_ss(), &" + local + "))");
            }
            V pn = plan.setdefault(n, V::dict());
            pn.setdefault(V("frame_calls"), V::dict()).set(name, V(py::join(",", args)));
        }
    }
    return plan;
}

V seg_layout(const V& fields) {
    std::vector<std::pair<int64_t, std::string>> f;
    for (auto& kv : fields.items()) f.push_back({kv.first.as_int(), py::str_of(kv.second)});
    bool ok;
    Strs body = seg_layout_text(f, ok);
    if (!ok) return V();
    V out = V::list();
    for (auto& s : body) out.append(V(s));
    return out;
}

std::string fragment(const X& node) {
    if (node.get("node") != "MachineFragment") throw Decline("document " + py::str_of(node.get("node")));
    const X o = node.get("origin");
    std::string where;
    if (o.has("segment")) where = " " + std::to_string(o.at("segment").as_int()) + ":" + py::hexpad(static_cast<uint64_t>(o.at("offset").as_int()), 4, true);
    else if (o.has("va")) where = " " + py::hexpad(static_cast<uint64_t>(o.at("va").as_int()), 8, true);
    std::string held = py::truthy(node.get("within")) ? " (assembled with " + py::str_of(node.get("within")) + ")" : "";
    std::string why = py::replace(py::truthy(node.get("reason")) ? py::str_of(node.get("reason")) : std::string(), "*/", "* /");
    std::string name = py::truthy(node.get("name")) ? py::str_of(node.get("name")) : "a fragment";
    return "/* " + name + where + ": kept as its instructions" + held + " -- " + why + " */\n";
}

V module(const X& doc, const V& moved) {
    if (doc.get("node") != "Module") throw Decline("document " + py::str_of(doc.get("node")));
    std::vector<X> us = stmts(doc.get("units"));
    Strs parts;
    V asm_ = V::dict();
    for (auto& u : us) {
        if (u.get("node") == "MachineFragment") {
            parts.push_back(fragment(u));
            if (py::truthy(u.get("asm"))) asm_.set(py::truthy(u.get("name")) ? to_v(u.get("name")) : V((long long)asm_.size()), to_v(u.get("asm")));
        } else if (u.get("node") == "MethodDecl" && !u.get("body").is_none()) {
            try {
                parts.push_back(function(u, moved, V(), V()));
            } catch (Decline& e) {
                parts.push_back("/* " + (py::truthy(u.get("name")) ? py::str_of(u.get("name")) : std::string("?")) + ": not written from L2 (" + e.what() + ") */\n");
            }
        } else
            parts.push_back("/* " + (py::truthy(u.get("name")) ? py::str_of(u.get("name")) : std::string("?")) +
                            ": not in L2 (its C is the decompiler's printed C) */\n");
    }
    return V::tuple({V(py::join("\n", parts)), asm_});
}

}  // namespace cb::translate::ctree
