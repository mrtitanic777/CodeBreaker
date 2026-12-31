// translate/backends/c/module.cpp -- backends/c.py's entry points on the typed tree (the L2 core library's cmodule.cc): function
// (one function's C, the passes it is given), flags, signature, and what the module decides from every function (module_names32,
// type_names, prototypes, segment_plan, caller_frame_plan, seg_layout ...), fragment and module.
#include <algorithm>
#include <variant>

#include "l2/backends/c/ctree.hpp"
#include "l2/support/pyjson.hpp"

#include <nlohmann/json.hpp>

namespace cb::translate::ctree {

const Strs MOVED{"far", "near_calls", "far_from_stack", "halves_through_address", "frame_through_ss", "pieces", "segment_registers", "null_is_zero",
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

// One plan the module carries (a planner's document, in its written form: the back end's tagged JSON), typed.
void plan_from(const std::string& key, std::string_view text, Facts& f) {
    using OJson = nlohmann::ordered_json;
    const OJson j = OJson::parse(text);
    auto str = [](const OJson& v) { return v.is_string() ? v.get<std::string>() : v.dump(); };
    auto tuple = [](const OJson& v) -> const OJson& { return v.is_object() && v.contains("$t") ? v.at("$t") : v; };
    auto numbered = [&](auto&& each) {   // a dict: {"$d": [[k, v]]}, or (its keys texts) an object
        if (j.is_object() && j.contains("$d"))
            for (const OJson& kv : j.at("$d")) each(kv.at(0), kv.at(1));
        else if (j.is_object())
            for (const auto& [k, v] : j.items()) each(OJson(k), v);
    };
    if (key == "selector_renames") numbered([&](const OJson& k, const OJson& v) { f.selector_renames[str(k)] = str(v); });
    else if (key == "frame_slots") numbered([&](const OJson& k, const OJson& v) { f.frame_slots[k.get<std::int64_t>()] = str(v); });
    else if (key == "frame_calls") numbered([&](const OJson& k, const OJson& v) { f.frame_calls[str(k)] = str(v); });
    else if (key == "frame_declare" && j.is_array())
        for (const OJson& d : j) f.frame_declare.emplace_back(str(tuple(d).at(0)), str(tuple(d).at(1)));
    else if (key == "segment_values") numbered([&](const OJson& k, const OJson& v) { f.segment_values[str(k)] = str(v); });
    else if (key == "segment_of") numbered([&](const OJson& k, const OJson& v) { f.segment_of[str(k)] = v.get<std::int64_t>(); });
    else if (key == "segment_places")
        numbered([&](const OJson& k, const OJson& v) {
            f.segment_places[{tuple(k).at(0).get<std::int64_t>(), tuple(k).at(1).get<std::int64_t>()}] = str(v);
        });
}

// The locals of a type not known (xunknown2, xunknown4: unsigned numbers) that every use of their own size reads as a signed number. The engine compares
// and divides them as signed ones without a cast, so they are declared so: SETUPX's 2:3ECC asks `-1 < xStack_a`, never so of an unsigned long.
void signed_numbers_of(const X& body, const std::vector<X>& locs) {
    std::map<std::string, std::string> wanted;   // (each such local, and the kind of number it would be)
    for (const X& v : locs) {
        const X t = v.get("type");
        if (!t.is_dict() || t.get("kind") != "class") continue;
        const bool two = t.get("name") == "xunknown2", four = t.get("name") == "xunknown4";
        if ((two || four) && !segment_register(sym_name_of(v).value_or(std::string()), t)) wanted[sym_name_of(v).value_or(std::string())] = two ? "i16" : "i32";
    }
    if (wanted.empty()) return;
    std::set<std::string> held, other;
    for (const auto& np : walk(body)) {
        const X& e = np.e;
        if (at(e, "node") != "Name") continue;
        const auto w = wanted.find(name_of(e));
        const X t = e.get("type");
        if (w == wanted.end() || !t.is_dict()) continue;
        const X kind = t.get("kind");
        if (kind == w->second.c_str()) held.insert(w->first);
        else if (!(w->second == "i32" ? kind == "i16" || kind == "u16" || kind == "i8" || kind == "u8" || kind == "char" || kind == "bool"
                                      : kind == "i8" || kind == "u8" || kind == "char" || kind == "bool"))
            other.insert(w->first);   // (a use of one part of it says nothing of the whole)
    }
    for (const std::string& n : held)
        if (other.count(n) == 0) now->signed_numbers.insert(n);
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
    if (g.plans != nullptr)
        for (const auto& [key, text] : *g.plans) plan_from(key, text, f);
    if (g.lane == Lane::win16) {
        f.distance = g.distance;
        f.model = g.model;
        f.far_return = g.far_return;
        f.exported = g.exported;
        f.loadds = g.loadds;
        f.selector_structs = g.selector_structs;
        f.callee_pops = g.callee_pops;
        f.register_callees = g.register_callees;
        f.stack_apart = g.stack_apart;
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

namespace {

std::string function_in_scope(const X& doc, const std::vector<std::string>& moved_in, const std::optional<std::set<std::string>>& far,
                              const Facts* facts, Wrote* wrote) {
    if (doc.get("node") != "MethodDecl") throw Decline("document " + py::str_of(doc.get("node")));
    const X origin = doc.get("origin");
    bool sixteen = py::truthy(origin) && origin.has("segment");
    std::vector<X> locs = locals_of(doc.get("body"));
    Strs moved(moved_in.begin(), moved_in.end());
    if (facts == nullptr) {
        Strs kept;
        for (auto& p : moved)
            if (!in_list(IN_MODULE, p)) kept.push_back(p);
        moved = kept;
    }
    now->doc = doc;
    if (facts != nullptr) now->f = *facts;
    const Strs& flat = now->f.lane == "powerpc" ? POWERPC : FLAT;
    for (auto& p : moved)
        if (sixteen ? !in_list(FLAT_ONLY, p) : in_list(flat, p)) now->moved.insert(p);
    now->sixteen = sixteen;
    now->locals = locs;
    if (sixteen) signed_numbers_of(doc.get("body"), locs);
    if (now->has("far")) {
        if (far) {
            now->far.insert(far->begin(), far->end());
        } else {
            for (auto& p : stmts(doc.get("params")))
                if (is_far(p.get("type"))) now->far.insert(param_name(p));
            for (auto& v : locs)
                if (is_far(v.get("type"))) {
                    now->far.insert(sym_name_of(v).value_or("\x01None"));
                }
        }
    }
    if (now->has("open_arguments")) now->old_style = old_style(doc);
    if (now->has("far_addresses")) now->far_pointers = far_pointers_of(locs);
    if (now->has("global_widths")) {
        if (now->f.aliases != nullptr)
            for (const auto& [name, alias] : *now->f.aliases) now->alias[name] = alias;
    }
    if (sixteen && now->f.stack_apart && now->has("far") && now->has("far_from_stack")) frame_pointers_far(doc.get("body"), locs);
    if (now->has("far_from_stack") && !now->far.empty()) far_from_stack(doc.get("body"), locs);
    Nodes nodes = walk(doc.get("body"));
    std::set<std::string> arrays = frame_arrays(locs);
    run_passes(nodes, arrays);
    if (!sixteen && facts != nullptr) {
        Pretty em;
        em.open_group();
        em.tag_line();
        signature_em(&em, doc);
        em.close_group();
        now->out.declared = py::join(" ", py::split_ws(em.text()));
    }
    std::string text = function_text(doc, locs);
    if (wrote != nullptr) *wrote = std::move(now->out);
    return text;
}

}  // namespace

namespace {

// (what the writer wrote otherwise than the tree spells it, by the node's place in the body's walk as it was given -- `nodes`, walked
// before the passes ran: see function's `handed`)
std::vector<Handed> handed_of(const Nodes& nodes, const Handover& h) {
    std::vector<Handed> out;
    auto add = [&](std::size_t at, const char* what, const X& e, const std::string& text) { out.push_back(Handed{at, what, node_kind(e), text}); };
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

std::string function(const X& doc, const std::vector<std::string>& moved, const std::optional<std::set<std::string>>& far, const Facts* facts,
                     std::vector<Handed>* handed, Wrote* wrote) {
    Scope s;
    if (handed == nullptr) return function_in_scope(doc, moved, far, facts, wrote);
    Handover h;
    struct Back {
        Handover* was;
        ~Back() { handover = was; }
    } back{handover};
    handover = &h;
    const Nodes walked = walk(doc.get("body"));
    std::string text = function_in_scope(doc, moved, far, facts, wrote);
    *handed = handed_of(walked, h);
    return text;
}

OrderedTexts flags(const X& doc, const Facts& facts) {
    Scope s;
    for (auto& p : MOVED)
        if (!in_list(FLAT_ONLY, p)) now->moved.insert(p);
    now->f = facts;
    now->doc = doc;
    const ir::Type* ret = ret_of(doc);
    Heading h = heading(doc);
    bool far_result = is_far(ret);
    bool has;
    std::string shown = result_shown_base(ret, has);
    OrderedTexts out;
    std::string sr = has && !shown.empty() ? shown : h.result;
    std::string first;
    if (!sr.empty()) {
        auto ws = py::split_ws(sr);
        if (ws.empty()) py::raise("out of range", "list index out of range");
        first = ws[0];
    }
    std::string base = type_stack(ret).base;
    if (base == "void" && first == "xunknown2") out.add("novalue");
    if (far_result || now->f.far_return) out.add("wide");
    // (one that takes registers is far all the same: AVIFILE's segment 6 has no other function to name the segment by)
    const auto far_fastcall = [](const std::string& w) { return w.find("__fastcall16far") != std::string::npos; };
    if (!h.far_model && std::none_of(h.mods.begin(), h.mods.end(), far_fastcall) && std::none_of(h.words.begin(), h.words.end(), far_fastcall)) out.add("near");
    if (h.far_model && now->f.exported) out.add("exported_prologue");
    std::string written = type_text(ret, "", far_result);
    if (has && !shown.empty()) written = shown + written.substr(std::min(written.size(), base.size()));
    Strs b{written};
    b.insert(b.end(), h.mods.begin(), h.mods.end());
    b.insert(b.end(), h.words.begin(), h.words.end());
    std::string before = py::join(" ", b);
    bool wide_first = first == "xunknown4" || first == "int4" || first == "uint4" || first == "undefined4" || first == "float4";
    if (wide_first || (before.find('*') != std::string::npos && before.find("__far") != std::string::npos)) out.add("wide");
    return out;
}

ModuleNames32 module_names32(const X& doc) {
    static const re::Regex RAM("([a-z]+)Ram([0-9a-f]{8})");
    Scope s;
    ModuleNames32 out;
    for (auto& np : walk(doc.get("body"))) {
        const X& e = np.e;
        if (at(e, "node") == "Name")
            out.names.add(name_of(e));
        else if (at(e, "node") == "Call") {
            const X t = e.get("target");
            std::optional<std::string> n;
            if (t.is_none()) {
                n = sym_name_of(e);
                if (n && !n->empty()) {
                    out.names.add(*n);
                    out.calls.add(*n);
                }
            } else if (t.get("node") == "Name") {
                n = name_of(t);
                out.calls.add(*n);
            } else if (t.get("node") == "Select") {
                n = name_of(t);
            } else if (t.get("node") == "Unary" && t.get("op") == "*" && !py::truthy(t.get("postfix")) && at(t, "x").get("node") == "Name" &&
                       RAM.fullmatch(name_of(at(t, "x")))) {
                out.called_through.add(name_of(at(t, "x")));
            }
            if (n && !n->empty()) out.arity.emplace_back(*n, static_cast<std::int64_t>(py::truthy(e.get("args")) ? e.get("args").size() : 0));
        }
    }
    return out;
}

OrderedTexts type_names(const X& doc) {
    OrderedTexts out;
    std::vector<const ir::Type*> todo{doc.get("ret").as_type()};
    for (auto& p : stmts(doc.get("params"))) todo.push_back(p.get("type").as_type());
    for (auto& np : walk(doc.get("body")))
        if (at(np.e, "node") == "Local" || at(np.e, "node") == "Cast") todo.push_back(np.e.get("type").as_type());
    while (!todo.empty()) {
        const ir::Type* t = todo.back();
        todo.pop_back();
        if (t == nullptr) continue;
        if (const auto* c = std::get_if<ir::ClassType>(&t->body)) out.add(c->name);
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

std::vector<std::string> parameter_names(const X& doc) {
    Scope s;
    Strs decls;
    for (auto& p : stmts(doc.get("params"))) decls.push_back(type_text(p.get("type"), param_name(p)));
    if (variadic(doc)) decls.push_back("...");
    for (auto& d : decls)
        if (d.find('(') != std::string::npos || d.find(')') != std::string::npos) return {};
    std::vector<std::string> out;
    for (auto& d : decls) out.push_back(py::lstrip_chars(py::split_ws(py::strip(d)).back(), "*"));
    return out;
}

std::vector<StructAccess> struct_accesses(const X& doc, const std::string& param) {
    Scope s;
    std::vector<StructAccess> out;
    for (auto& np : walk(doc.get("body"))) {
        auto a = struct_access(np.e, [&](const std::string& p) { return p == param; });
        if (a) out.push_back(StructAccess{a->base, a->stars, a->off});
    }
    return out;
}

std::optional<std::int64_t> takes32(const std::string& head) {
    if (head.find("__cdecl") != std::string::npos || head.find('(') == std::string::npos) return std::nullopt;
    std::string inside;
    if (head.find(')') != std::string::npos) {
        size_t a = head.find('(') + 1, b = head.rfind(')');
        inside = py::strip(b >= a ? head.substr(a, b - a) : std::string());
    }
    if (inside.empty() || inside == "void") return 0;
    return static_cast<std::int64_t>(py::count(inside, ",")) + 1;
}

OrderedMap<std::string, std::string> prototypes_of(const std::vector<std::pair<std::string, const HeadingFacts*>>& headings) {
    static const re::Regex HALVES("\\b(unaff_[SD]S|codebreaker_[sd]s\\(\\))|>>\\s*0x10");
    // (a function named twice: its last heading, in its first place)
    std::map<std::string, const HeadingFacts*> heading_of;
    for (const auto& [name, h] : headings) heading_of[name] = h;
    std::vector<std::string> order;
    std::map<std::string, const std::optional<HeadingFacts::Params>*> params;
    static const std::optional<HeadingFacts::Params> no_params;
    for (const auto& [name, h0] : headings) {
        const HeadingFacts* h = heading_of[name];
        if (params.emplace(name, h != nullptr ? &h->params : &no_params).second) order.push_back(name);
    }
    struct Want {
        std::string name;
        std::vector<std::optional<std::int64_t>> words;
        bool ok = true;
    };
    std::vector<Want> want;
    for (const std::string& name : order) {
        const auto& ps = *params.at(name);
        if (!ps || ps->text.find("...") != std::string::npos) continue;
        Want w{name, {}, true};
        for (const auto& [p, t] : ps->list) w.words.push_back(words_of(t));
        for (const auto& x : w.words) w.ok = w.ok && x.has_value();
        want.push_back(std::move(w));
    }
    auto wanted = [&](const std::string& n) -> Want* {
        for (Want& w : want)
            if (w.name == n) return &w;
        return nullptr;
    };
    for (const auto& [caller, h0] : headings) {
        const HeadingFacts* h = heading_of.at(caller);
        if (h == nullptr || h->calls.empty()) continue;
        const TypeOf type_of = [h](const std::string& n) { return h->types.find(n); };
        for (const auto& [callee, args] : h->calls) {
            Want* w = wanted(callee);
            if (w == nullptr || !w->ok) continue;
            bool bad = args.size() != w->words.size();
            if (!bad)
                for (std::size_t k = 0; k < w->words.size(); k++)
                    if (argument_words(args[k], type_of) != w->words[k]) {
                        bad = true;
                        break;
                    }
            if (bad) w->ok = false;
            else if ((*params.at(callee))->text.find("__stdcall") != std::string::npos) {
                for (const std::string& a : args)
                    if (HALVES.search(a)) {
                        w->ok = false;
                        break;
                    }
            }
        }
    }
    OrderedMap<std::string, std::string> out;
    for (const Want& w : want) {
        if (!w.ok) continue;
        const HeadingFacts::Params& ps = **params.at(w.name);
        Strs listed;
        for (const auto& [p, t] : ps.list) listed.push_back(t + " " + p);
        std::string l = py::join(", ", listed);
        out.insert_or_assign(w.name, py::join(" ", py::split_ws(ps.text)) + "(" + (l.empty() ? "void" : l) + ");");
    }
    return out;
}

// {function: {"segment_values" | "segment_of" | "segment_places": the plan, written}}: the module's own segments where a function's
// code holds a loader fix-up for one (its made-up selector: the segment's value as C), and the functions at each place in them.
Plans segment_plan_of(const SegmentPlanInput& in) {
    static const std::string kDataSegmentValue = "codebreaker_data_segment()";
    const std::int64_t fs = in.first_selector;
    auto made_up = [fs](std::int64_t sg) { return fs + 8 * (sg - 1); };
    std::map<std::int64_t, std::string> own;   // {segment: the first function in it that is not near}
    for (const auto& [va, name] : in.functions) {
        const auto w = in.where.find(va);
        if (w != in.where.end() && !in.near.count(name)) own.emplace(w->second.first, name);
    }
    OrderedMap<std::int64_t, std::string> sel_expr;   // {made-up selector: the segment's value}
    std::set<std::int64_t> segs(in.code.begin(), in.code.end());
    if (in.data_segment != 0) segs.insert(in.data_segment);
    for (const std::int64_t sg : segs) {
        if (sg == in.data_segment) sel_expr.insert_or_assign(made_up(sg), "codebreaker_ds()");
        else if (const auto o = own.find(sg); o != own.end())
            sel_expr.insert_or_assign(made_up(sg), "((uint2)((uint4)(void __far *)&" + o->second + " >> 16))");
    }
    for (const std::int64_t sg : in.other_data)
        sel_expr.insert_or_assign(made_up(sg), "((uint2)((uint4)(void __far *)codebreaker_segment_" + std::to_string(sg) + " >> 16))");
    if (sel_expr.empty()) return {};
    std::map<std::int64_t, std::vector<std::int64_t>> starts;   // {segment: its functions' offsets, in order}
    std::vector<std::pair<std::pair<std::int64_t, std::int64_t>, std::string>> at_place;   // {(segment, offset): function}
    for (const auto& [va, name] : in.functions) {
        const auto w = in.where.find(va);
        if (w == in.where.end()) continue;
        starts[w->second.first].push_back(w->second.second);
        auto p = std::find_if(at_place.begin(), at_place.end(), [&](const auto& x) { return x.first == w->second; });
        if (p != at_place.end()) p->second = name;
        else at_place.push_back({w->second, name});
    }
    for (auto& [sg, offsets] : starts) std::sort(offsets.begin(), offsets.end());
    Plans plan;
    for (const auto& [va, name] : in.functions) {
        const auto w = in.where.find(va);
        if (w == in.where.end()) continue;
        const auto [sg, off] = w->second;
        std::int64_t end = 0x10000;
        for (const std::int64_t o : starts.at(sg))
            if (o > off) {
                end = o;
                break;
            }
        std::set<std::int64_t> wanted;
        if (const auto ss = in.sites.find(sg); ss != in.sites.end())
            for (const auto& [o, target] : ss->second)
                if (off <= o && o < end) wanted.insert(made_up(target));
        nlohmann::ordered_json values = nlohmann::ordered_json::object(), seg_of = nlohmann::ordered_json::object();
        std::set<std::int64_t> segs_here;
        for (const auto& [v, text] : sel_expr) {
            if (!wanted.count(v)) continue;
            // (the data segment's selector as the number the loader writes, where DS may be the caller's: KRNL386's 3:0668 pushes it for the address of a name,
            // and its C pushed DS, a program's own)
            const std::string& as = v == made_up(in.data_segment) && in.data_as_value.count(va) ? kDataSegmentValue : text;
            values["0x" + pyx(v)] = as;
            seg_of[as] = (v - fs) / 8 + 1;
            segs_here.insert((v - fs) / 8 + 1);
        }
        // (the data segment as the high word of a far address, in any function: `push ds / push 3AA6h` for a long parameter leaves no fix-up)
        if (in.data_segment != 0 && !wanted.count(made_up(in.data_segment))) values["0x" + pyx(made_up(in.data_segment)) + ":"] = "codebreaker_ds()";
        // (its own segment, `push cs`, which leaves no fix-up either: TAPI's 3:13A8 copied a text from segment 1010h, which is nothing's at run time)
        if (!values.contains("0x" + pyx(made_up(sg)))) values["0x" + pyx(made_up(sg))] = "codebreaker_cs()";
        nlohmann::ordered_json places = nlohmann::ordered_json::array();
        for (const auto& [place, fn] : at_place)
            if (segs_here.count(place.first))
                places.push_back(nlohmann::ordered_json::array({nlohmann::ordered_json{{"$t", {place.first, place.second}}}, fn}));
        OrderedMap<std::string, std::string> p;
        p.insert_or_assign("segment_values", values.dump());
        p.insert_or_assign("segment_of", seg_of.dump());
        p.insert_or_assign("segment_places", places.empty() ? std::string("{}") : nlohmann::ordered_json{{"$d", places}}.dump());
        plan.insert_or_assign(name, std::move(p));
    }
    return plan;
}

// ---- the caller-frame report's written form (the back end's tagged JSON: a tuple {"$t": [...]}, a dict of numbers {"$d": [[k, v]]})

namespace {
using OJson = nlohmann::ordered_json;
OJson tuple_json(OJson items) { return OJson{{"$t", std::move(items)}}; }
const OJson& tuple_items(const OJson& j) { return j.is_object() && j.contains("$t") ? j.at("$t") : j; }
template <class F>
void numbered_items(const OJson& j, F&& each) {   // a dict whose keys are numbers
    if (j.is_object() && j.contains("$d"))
        for (const OJson& kv : j.at("$d")) each(kv.at(0).get<std::int64_t>(), kv.at(1));
}
template <class T, class F>
OJson numbered_json(const OrderedMap<std::int64_t, T>& m, F&& value) {
    if (m.empty()) return OJson::object();
    OJson d = OJson::array();
    for (const auto& [k, v] : m) d.push_back(OJson::array({k, value(v)}));
    return OJson{{"$d", std::move(d)}};
}
}  // namespace

std::string frame_text(const FrameReport& r) {
    OJson j = OJson::object();
    j["locals"] = numbered_json(r.locals, [](const std::pair<std::string, std::string>& tn) { return tuple_json(OJson::array({tn.first, tn.second})); });
    j["arrays"] = r.arrays;
    j["bp"] = r.bp;
    OJson named = OJson::object();
    for (const auto& [name, times] : r.named) named[name] = tuple_json(OJson::array({times.first, times.second}));
    j["named"] = std::move(named);
    j["region"] = r.region;
    j["slots"] = r.slots ? numbered_json(*r.slots, [](const std::string& t) { return OJson(t); }) : OJson(nullptr);
    return j.dump();
}

FrameReport frame_report(std::string_view text) {
    const OJson j = OJson::parse(text);
    FrameReport r;
    numbered_items(j.at("locals"), [&](std::int64_t k, const OJson& v) {
        const OJson& tn = tuple_items(v);
        r.locals.insert_or_assign(k, std::pair<std::string, std::string>(tn.at(0).get<std::string>(), tn.at(1).get<std::string>()));
    });
    r.arrays = j.at("arrays").get<bool>();
    r.bp = j.at("bp").get<bool>();
    for (const auto& [name, v] : j.at("named").items()) {
        const OJson& t = tuple_items(v);
        r.named.push_back({name, {t.at(0).get<int>(), t.at(1).get<int>()}});
    }
    r.region = j.at("region").get<std::string>();
    if (!j.at("slots").is_null()) {
        r.slots.emplace();
        numbered_items(j.at("slots"), [&](std::int64_t k, const OJson& v) { r.slots->insert_or_assign(k, v.get<std::string>()); });
    }
    return r;
}

// {function: {"frame_slots" | "frame_declare" | "frame_calls": the plan, written}}: where a function reads its caller's frame and every
// caller can lend it, its slots; and for each caller, the locals it declares first and the arguments it passes the frame in.
Plans caller_frame_plan_of(const OrderedMap<std::string, std::optional<std::string>>& texts, const OrderedMap<std::string, bool>& frames) {
    OrderedMap<std::string, FrameReport> reports;
    for (const auto& [name, text] : texts)
        if (text) reports.insert_or_assign(name, frame_report(*text));
    std::map<std::string, std::string> region;
    for (const auto& [name, r] : reports) region[name] = r.region;
    auto named_of = [](const FrameReport& r, const std::string& n) -> const std::pair<int, int>* {
        for (const auto& [m, times] : r.named)
            if (m == n) return &times;
        return nullptr;
    };
    OrderedMap<std::string, OrderedMap<std::string, OJson>> plan;
    for (const auto& [name, rep] : reports) {
        if (!rep.slots || rep.slots->empty()) continue;
        const OrderedMap<std::int64_t, std::string>& slots = *rep.slots;
        std::vector<std::pair<std::string, const FrameReport*>> callers;
        for (const auto& [other, r] : reports)
            if (other != name && named_of(r, name) != nullptr) callers.push_back({other, &r});
        bool skip = callers.empty();
        for (const auto& [caller, r] : callers) {
            const std::pair<int, int>& nm = *named_of(*r, name);
            const bool* keeps = frames.find(caller);
            if (keeps == nullptr || !*keeps || r->bp || nm.first != nm.second) skip = true;
        }
        if (skip) continue;
        std::map<std::pair<std::string, std::int64_t>, std::optional<std::string>> found;
        bool ok = true;
        for (const auto& [caller, r] : callers)
            for (const auto& [less, type] : slots) {
                const std::pair<std::string, std::string>* got = r->locals.find(less + 2);
                std::optional<int> width;
                if (got != nullptr && got->first.find('*') != std::string::npos) width = 2;
                else if (got != nullptr) {
                    const auto it = SIZEOF.find(py::strip(got->first));
                    if (it != SIZEOF.end()) width = it->second;
                }
                const auto sz = SIZEOF.find(type);
                if ((got == nullptr && r->arrays) ||
                    (got != nullptr && (sz == SIZEOF.end() ? (py::raise("missing", "'" + type + "'"), true) : width != sz->second)))
                    ok = false;
                found[{caller, less}] = got != nullptr ? std::optional<std::string>(got->second) : std::nullopt;
            }
        if (!ok) continue;
        plan[name].insert_or_assign("frame_slots", numbered_json(slots, [](const std::string& t) { return OJson(t); }));
        std::vector<std::int64_t> sorted;
        for (const auto& [less, type] : slots) sorted.push_back(less);
        std::sort(sorted.begin(), sorted.end());
        for (const auto& [caller, r] : callers) {
            Strs args;
            for (const std::int64_t less : sorted) {
                const auto f = found.find({caller, less});
                const std::string local = f != found.end() && f->second && !f->second->empty() ? *f->second : "xStack_" + pyx(less + 2);
                const std::string& type = *slots.find(less);
                std::string& reg = region[caller];
                if (!re::rx("(?m)^\\s+[\\w ]+?\\**\\s*" + local + ";$").search(reg)) {
                    OJson& declare = plan[caller]["frame_declare"];
                    if (declare.is_null()) declare = OJson::array();
                    declare.push_back(tuple_json(OJson::array({type, local})));
                    reg = "\n  " + type + " " + local + ";" + reg;
                }
                args.push_back("(" + type + " __far *)((uint1 __far *)MK_FP(codebreaker_ss(), &" + local + "))");
            }
            OJson& calls = plan[caller]["frame_calls"];
            if (calls.is_null()) calls = OJson::object();
            calls[name] = py::join(",", args);
        }
    }
    Plans out;
    for (const auto& [name, keys] : plan)
        for (const auto& [key, document] : keys) out[name].insert_or_assign(key, document.dump());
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

ModuleParts module(const X& doc, const std::vector<std::string>& moved) {
    if (doc.get("node") != "Module") throw Decline("document " + py::str_of(doc.get("node")));
    std::vector<X> us = stmts(doc.get("units"));
    Strs parts;
    ModuleParts out;
    for (auto& u : us) {
        if (u.get("node") == "MachineFragment") {
            parts.push_back(fragment(u));
            if (py::truthy(u.get("asm"))) {
                const X name = u.get("name");
                out.assembly.push_back({py::truthy(name) ? std::optional<std::string>(py::str_of(name)) : std::nullopt, py::str_of(u.get("asm"))});
            }
        } else if (u.get("node") == "MethodDecl" && !u.get("body").is_none()) {
            try {
                parts.push_back(function(u, moved, std::nullopt, nullptr));
            } catch (Decline& e) {
                parts.push_back("/* " + (py::truthy(u.get("name")) ? py::str_of(u.get("name")) : std::string("?")) + ": not written from L2 (" + e.what() + ") */\n");
            }
        } else
            parts.push_back("/* " + (py::truthy(u.get("name")) ? py::str_of(u.get("name")) : std::string("?")) +
                            ": not in L2 (its C is the decompiler's printed C) */\n");
    }
    out.text = py::join("\n", parts);
    return out;
}

}  // namespace cb::translate::ctree
