// translate/backends/c/passes.cpp -- backends/c.py's passes on the typed tree (the L2 core library's cpasses.cc): c_text's passes,
// each where L2's address spaces and types say so, in the order c_text ran them: the pointer passes, then those that read what the
// module says of the function. Each is the Python's, step for step.
#include <algorithm>
#include <cctype>
#include <format>
#include <variant>

#include "l2/backends/c/ctree.hpp"

namespace cb::translate::ctree {

namespace {

bool unary(const X& e, const char* op) {
    return e.get("node") == "Unary" && e.get("op") == op && !py::truthy(e.get("postfix"));
}
std::string loc_name(const X& v) { return sym_name(v); }
std::vector<std::pair<std::string, X>> params_of(const X& doc) {
    std::vector<std::pair<std::string, X>> out;
    for (auto& p : stmts(doc.get("params"))) out.push_back({param_name(p), p.get("type")});
    return out;
}

const re::Regex& R_FRAME() {
    static const re::Regex r("\\w*Stack_[0-9a-f]+");
    return r;
}
const re::Regex& R_IDENT() {
    static const re::Regex r("[A-Za-z_]\\w*");
    return r;
}
const re::Regex& R_RAM() {
    static const re::Regex r("([a-z]+)Ram([0-9a-f]{8})");
    return r;
}

// ---------------------------------------------------------------------------------------------- the tree's walk
// (a node, then its children in the order its document writes them: its slots but the type, the symbol and the result type)
void walk_into(ir::Node* x, ir::Node* parent, Nodes& out) {
    out.push_back({X::node(x), X::node(parent)});
    ir::visit(*x, [&](auto& k) { k.each_child([&](ir::Node*& c) { walk_into(c, x, out); }); });
}

}  // namespace

std::vector<X> live_locals() {
    std::vector<X> out;
    for (auto& v : now->locals)
        if (!now->drop.count(loc_name(v))) out.push_back(v);
    return out;
}

ParentMap parents(const Nodes& nodes) {
    ParentMap m;
    for (auto& np : nodes) m[id(np.e)] = np.p;
    return m;
}

const X& parent_of(const ParentMap& m, const X& e) {
    static const X none;
    auto it = m.find(id(e));
    return it == m.end() ? none : it->second;
}

Nodes walk(const X& x) {
    Nodes out;
    if (ir::Node* n = x.as_node()) walk_into(n, nullptr, out);
    else if (x.is_list())
        for (auto& y : x.seq())
            if (ir::Node* m = y.as_node()) walk_into(m, nullptr, out);
    return out;
}

const std::map<std::string, int> SIZEOF{{"int1", 1},  {"uint1", 1},  {"xunknown1", 1}, {"char", 1},     {"bool", 1},
                                        {"undefined", 1}, {"undefined1", 1}, {"int2", 2}, {"uint2", 2}, {"xunknown2", 2},
                                        {"undefined2", 2}, {"int4", 4}, {"uint4", 4},   {"xunknown4", 4}, {"undefined4", 4},
                                        {"float4", 4}, {"int8", 8},  {"uint8", 8},    {"xunknown8", 8}, {"undefined8", 8},
                                        {"float8", 8}, {"float10", 10}};

// ---------------------------------------------------------------------------------------------- far from the frame
namespace {

void sets_into(const X& ss, std::vector<std::pair<std::string, X>>& found) {
    for (auto& s : stmts(ss)) {
        if (!s.is_dict()) continue;
        std::string n = node_kind(s);
        if (n == "ExprStmt") {
            const X a = at(s, "expr");
            if (a.get("node") == "Assign" && !py::truthy(a.get("op")) && at(a, "target").get("node") == "Name")
                found.push_back({name_of(at(a, "target")), at(a, "value")});
            continue;
        }
        if (n == "If" && s.get("then").is_dict()) {
            sets_into(s.get("orelse"), found);
            continue;
        }
        for (const char* key : {"then", "orelse", "body", "stmts"})
            if (s.has(key)) sets_into(s.get(key), found);
        for (auto& c : stmts(s.get("cases"))) sets_into(c.get("body"), found);
    }
}

std::pair<Opt, bool> origin_of(const X& e0) {
    // (a step back too, and more than one: `pcVar8 = acStack_13e + iVar6 + -1; .. pcVar8 = pcVar8 + -1`, a text walked from its end, NETDI's 13:1186)
    static const re::Regex WP("-?[\\w()]+"), STAR("[\\w ]+\\*");
    X e = e0;
    while (e.get("node") == "Binary" && at(e, "op") == "+" && !bracket(token(e), at(e, "left"), 0) &&
        WP.fullmatch(sub(token(e), at(e, "right"), 1))) {
        X l = at(e, "left");
        e = l;
    }
    if (e.get("node") == "Cast" && STAR.fullmatch(type_text(at(e, "type"))) && !bracket(token(e), at(e, "x"), 1)) {
        X x = at(e, "x");
        e = x;
    }
    bool amp = false;
    if (e.get("node") == "Unary" && at(e, "op") == "&" && !py::truthy(e.get("postfix")) && !bracket(token(e), at(e, "x"), 1)) {
        X x = at(e, "x");
        e = x;
        amp = true;
    }
    if (e.get("node") == "Name") return {name_of(e), amp};
    return {std::nullopt, false};
}

}  // namespace

std::set<std::string> frame_arrays(const std::vector<X>& locs) {
    std::set<std::string> out;
    for (auto& v : locs) {
        X t = dict_or_empty(v.get("type"));
        if (t.get("kind") == "array" && t.has("count") && at(t, "elem").get("kind") != "array") {
            const std::optional<std::string> n = sym_name_of(v);
            const std::string ns = n.value_or("");
            if (R_FRAME().fullmatch(ns)) out.insert(n ? ns : std::string("\x01None"));
        }
    }
    return out;
}

namespace {

// The variables, none of `far`, that are set to places in the frame and to nothing else.
std::set<std::string> set_in_frame(const std::vector<std::pair<std::string, X>>& sets, const std::set<std::string>& arrays, const std::set<std::string>& far) {
    auto in_frame = [&](const std::pair<Opt, bool>& found, const std::set<std::string>& stack) {
        if (!found.first) return false;
        const std::string& name = *found.first;
        return (found.second && R_FRAME().fullmatch(name)) || arrays.count(name) || (!found.second && stack.count(name));
    };
    std::set<std::string> stack;
    for (int k = 0; k < 3; k++)
        for (auto& vr : sets)
            if (!far.count(vr.first) && in_frame(origin_of(vr.second), stack)) stack.insert(vr.first);
    bool dropped = true;
    while (dropped) {
        dropped = false;
        std::vector<std::string> order(stack.begin(), stack.end());
        for (auto& v : order) {
            bool any = false;
            for (auto& wr : sets)
                if (wr.first == v && !in_frame(origin_of(wr.second), stack)) {
                    any = true;
                    break;
                }
            if (any) {
                stack.erase(v);
                dropped = true;
            }
        }
    }
    return stack;
}

// The variable a pointer expression starts from: `(type *)(p + 2)` from p.
std::string pointer_base(X e) {
    for (;;) {
        const std::string kind = node_kind(e);
        if (kind == "Paren" || kind == "Cast") e = X(at(e, "x"));
        else if (kind == "Binary" && (at(e, "op") == "+" || at(e, "op") == "-")) e = X(at(e, "left"));
        else return kind == "Name" ? name_of(e) : std::string();
    }
}

}  // namespace

void frame_pointers_far(const X& body, const std::vector<X>& locs) {
    std::vector<std::pair<std::string, X>> sets;
    sets_into(body, sets);
    const std::set<std::string> stack = set_in_frame(sets, frame_arrays(locs), now->far);
    if (stack.empty()) return;
    std::set<std::string> through;
    for (const auto& np : walk(body)) {
        const X& e = np.e;
        const std::string kind = node_kind(e);
        if (kind == "Unary" && at(e, "op") == "*" && !py::truthy(e.get("postfix"))) through.insert(pointer_base(X(at(e, "x"))));
        else if (kind == "Index") through.insert(pointer_base(X(at(e, "arr"))));
        else if (kind == "Select" && arrow(e)) through.insert(pointer_base(X(at(e, "obj"))));
    }
    for (const X& v : locs) {
        const std::string n = sym_name_of(v).value_or("");
        const X t = dict_or_empty(v.get("type"));
        // (of a type a pointer in C is declared far by: a data pointer, itself no place in the frame)
        if (stack.count(n) && through.count(n) && t.get("kind") == "ptr" && !R_FRAME().fullmatch(n)) now->far.insert(n);
    }
}

void far_from_stack(const X& body, const std::vector<X>& locs) {
    std::vector<std::pair<std::string, X>> sets;
    sets_into(body, sets);
    auto& far = now->far;
    const std::set<std::string> stack = set_in_frame(sets, frame_arrays(locs), far);
    for (auto& vr : sets)
        if (far.count(vr.first) && vr.second.get("node") == "Name" && stack.count(name_of(vr.second))) now->marks[id(vr.second)] = "_ss";
}

// ---------------------------------------------------------------------------------------------- shared helpers
namespace {

std::vector<X> terms_of(const X& e) {
    if (e.get("node") != "Binary" || e.get("op") != "+") return {e};
    Tok3 tok = token(e);
    std::vector<X> out;
    int k = 0;
    for (const char* side : {"left", "right"}) {
        const X s = at(e, side);
        if (bracket(tok, s, k)) out.push_back(s);
        else
            for (auto& x : terms_of(s)) out.push_back(x);
        k++;
    }
    return out;
}

}  // namespace

std::string pops(const std::string& ty) {
    // (and the place such a pointer is kept in, a frame's slot written as `*(code __far * *)(frame + 0x104)`: what is stored there has the type)
    static const re::Regex R("code (__far |__near )?\\*( \\*)?");
    if (!now->pops) return ty;
    re::Match m = R.fullmatch(ty);
    if (!m) return ty;
    return "code_callee_pops " + (m.has(1) ? m.group(1) : std::string()) + "*" + (m.has(2) ? m.group(2) : std::string());
}

std::string cast_type(const X& c) {
    std::string mk = mark(c);
    if (mk == "_near")
        return flat_text([&](Em* em) {
            Stack st(em);
            push_type(st, at(c, "type").as_type(), std::nullopt, false, Opt(" __near"));
        });
    std::string text = type_text(c.get("type"), "", mk == "_far" || mk == "_ds" || mk == "_dsword");
    // (a value is no function: the byte read through a pointer the decompiler took for one to code, `axStack_126[0] != (code)0x0` -- SETUPX's 5:5BEA)
    return now->sixteen && text == "code" ? "uint1" : text;
}

namespace {

std::string written(const X& e, const X* under) {
    return under ? sub(token(*under), e, 1) : expr(e);
}

X strip_paren(const X& n0) {
    X n = n0;
    while (n.get("node") == "Paren") {
        X x = at(n, "x");
        n = x;
    }
    return n;
}
X leftmost(const X& n0) {
    X n = n0;
    while (true) {
        n = strip_paren(n);
        if (n.get("node") == "Binary" && (n.get("op") == "+" || n.get("op") == "-")) {
            X l = at(n, "left");
            n = l;
        } else
            return n;
    }
}
Opt pointer_cast(const X& n) {
    if (n.get("node") != "Cast" || in_whole(n)) return std::nullopt;
    std::string ty = py::strip(type_text(n.get("type")));
    if (py::endswith(ty, "*") && py::count(ty, "*") == 1) return py::strip(ty.substr(0, ty.size() - 1));
    return std::nullopt;
}

// `&x`, typed a pointer to x's type: that type (MK_FP(seg, &p->f) points at f, of f's size).
Opt address_of(const X& n) {
    if (n.get("node") != "Unary" || n.get("op") != "&" || in_whole(n)) return std::nullopt;
    std::string ty = py::strip(type_text(n.get("type")));
    if (py::endswith(ty, "*") && py::count(ty, "*") == 1) return py::strip(ty.substr(0, ty.size() - 1));
    return std::nullopt;
}

std::string shape(const X& e);

std::pair<std::string, X> far_target(const X& off) {
    X first = leftmost(off);
    std::string target;
    X offset;
    Opt pc = pointer_cast(off), pf, pa;
    if (pc) {
        target = *pc;
        offset = at(off, "x");
    } else if ((pf = pointer_cast(first))) {
        target = *pf;
        offset = off;
    } else if ((pa = address_of(first))) {   // (and `&p->f + i`, an index from it: WDSKMAINT's 4:4126 read and wrote one byte of a word)
        target = *pa;
        offset = off;
    } else {
        Opt n;
        if (first.get("node") == "Name" && mark(first) == "_ss") n = name_of(first);
        else if (shape(first) == "identifier") n = expr(first);
        if (n && now->drop.count(*n)) target = "uint1";
        else {
            auto it = n ? now->far_pointers.find(*n) : now->far_pointers.end();
            target = it != now->far_pointers.end() ? it->second : "uint1";
            // (a near pointer kept in a global says itself what it points to: MNMSHCO's 7:6FD2 puts four bytes back through one, `mov es:[bx], eax`, and wrote one)
            const std::string own = py::strip(type_text(first.get("type")));
            if (it == now->far_pointers.end() && same(first, off) && py::endswith(own, "*") && SIZEOF.count(py::strip(own.substr(0, own.size() - 1))))
                target = py::strip(own.substr(0, own.size() - 1));
        }
        offset = off;
    }
    return {target == "void" || target == "code" ? "uint1" : target, offset};
}

}  // namespace

std::string mk_fp_text(const std::string& seg, const X& off, const std::string& comma, const Opt& shown) {
    if (!now->has("far_addresses")) return "MK_FP(" + seg + comma + (shown && !shown->empty() ? *shown : expr(off)) + ")";
    auto to = far_target(off);
    std::string w = shown && !shown->empty() ? *shown : written(to.second, same(to.second, off) ? nullptr : &off);
    return "((" + pops(to.first + " __far *") + ")MK_FP(" + seg + ", " + w + "))";
}

std::string local_text(const std::string& name) {
    auto it = now->ren.find(name);
    return it != now->ren.end() ? it->second() : name;
}

std::string decl_now(const X& v) {
    std::string n = loc_name(v);
    auto it = now->decls.find(n);
    const std::string d = it != now->decls.end() ? it->second
                                                 : flat_text([&](Em* em) { put_type(em, v.get("type"), n, now->far.count(n) != 0, segment_register(n, v.get("type"))); });
    // (a pointer to a function that removes its arguments, as what is stored in it and the call through it are written: SETUPX's 2:81E2)
    if (now->f.callee_pops && now->has("callee_pops") && py::startswith(d, "code ") && d.find('*') != std::string::npos) return "code_callee_pops" + d.substr(4);
    return d;
}

namespace {

std::string token_after(const X& e0, const ParentMap& parent);

bool unary_as_read(const X& u, const char* op, const ParentMap& parent) {
    if (u.is_none() || u.get("node") != "Unary" || u.get("op") != op || py::truthy(u.get("postfix")) || in_whole(u)) return false;
    const X& up = parent_of(parent, u);
    if (!(!up.is_none() && up.get("node") == "Cast" && same(up.get("x"), u) && type_text(up.get("type")).find('*') == std::string::npos &&
          !in_whole(up)))
        return true;
    if (std::string(op) != "&") return false;
    auto& bp = binary_prec();
    auto it = bp.find(token_after(up, parent));
    int prec = it == bp.end() ? 0 : it->second;
    return prec > bp.at("&");
}

std::string token_after(const X& e0, const ParentMap& parent) {
    X e = e0;
    while (true) {
        const X& p = parent_of(parent, e);
        if (p.is_none()) return "";
        std::string n = at(p, "node").str();
        if (n == "Paren") return ")";
        Tok3 tok = token(p);
        if (n == "Binary") {
            if (same(at(p, "left"), e)) return bracket(tok, e, 0) ? ")" : at(p, "op").str();
            if (bracket(tok, e, 1)) return ")";
        } else if (n == "Assign") {
            if (same(at(p, "target"), e)) return "=";
            if (bracket(tok, e, 1)) return ")";
        } else if (n == "Cast" || n == "Unary") {
            if (bracket(tok, e, n == "Cast" ? 1 : 0)) return ")";
        } else if (n == "Call") {
            if (same(p.get("target"), e)) return "(";
            const X args = p.get("args");
            if (py::truthy(args) && same(args.seq().back(), e)) return ")";
            return ",";
        } else if (n == "Index") {
            return same(at(p, "arr"), e) ? "[" : "]";
        } else if (n == "Select") {
            return ".";
        } else if (n == "Cond") {
            return same(p.get("cond"), e) ? "?" : same(p.get("then"), e) ? ":" : "";
        } else
            return "";
        X pp = p;
        e = pp;
    }
}

bool calls_in(const X& e) {
    static const re::Regex R("\\w\\s*\\(");
    for (auto& np : walk(e)) {
        auto it = now->whole.find(id(np.e));
        if (it != now->whole.end()) {
            if (R.search(it->second(np.e))) return true;
            continue;
        }
        if (np.e.get("node") == "Call") return true;
    }
    return false;
}

std::string shape(const X& e) {
    auto it = now->whole.find(id(e));
    if (it != now->whole.end()) {
        std::string t = py::strip(it->second(e));
        if (R_IDENT().fullmatch(t)) return "identifier";
        return t.empty() || t[0] == '*' || t[0] == '&' ? "pointer" : "other";
    }
    std::string n = node_kind(e);
    if (n == "Name") return mark(e) != "_ss" ? "identifier" : "other";
    if (n == "Unary" && !py::truthy(e.get("postfix")) && (e.get("op") == "*" || e.get("op") == "&")) return "pointer";
    if (n == "Select") return "field";
    if (n == "Lit") {
        static const re::Regex R("0x[0-9a-fA-F]+|\\d+|0[0-7]*");
        return R.fullmatch(lit(e)) ? "number" : "other";
    }
    return "other";
}

std::optional<std::pair<X, X>> mk_fp(const X& e) {
    if (e.get("node") != "Call") return std::nullopt;
    const X args = e.get("args");
    if ((py::truthy(args) ? args.size() : 0) != 2) return std::nullopt;
    X t = dict_or_empty(e.get("target"));
    if (t.get("node") == "Name" && name_of(t) == "MK_FP") return std::make_pair(args[0], args[1]);
    return std::nullopt;
}

bool star_as_read(const X& u, const ParentMap& parent) {
    int chain = 0;
    X t = u;
    while (true) {
        const X& up = parent_of(parent, t);
        if (!up.is_none() && up.get("node") == "Cast" && same(up.get("x"), t) && !in_whole(up) && cast_type(up).find('*') == std::string::npos) {
            chain++;
            X x = up;
            t = x;
        } else
            break;
    }
    if (!chain) return true;
    const X& p = parent_of(parent, t);
    if (!p.is_none() && p.get("node") == "Unary" && !py::truthy(p.get("postfix")) && !in_whole(p)) return false;
    if (!p.is_none() && p.get("node") == "Binary" && (p.get("op") == "*" || p.get("op") == "/" || p.get("op") == "%") &&
        same(p.get("right"), t) && !bracket(token(p), t, 1))
        return chain == 1;
    return true;
}

bool arrow_of(const X& u, const ParentMap& parent) {
    const X& s = parent_of(parent, u);
    return !s.is_none() && s.get("node") == "Select" && same(s.get("obj"), u) && arrow(s);
}

bool unary_parent(const X& e, const ParentMap& parent, const char* op) {
    const X& p = parent_of(parent, e);
    return !p.is_none() && p.get("node") == "Unary" && p.get("op") == op && !py::truthy(p.get("postfix")) && !in_whole(p);
}

bool passed_on(const std::string& arg, const std::string& reg) {
    std::string r = py::upper(reg), a = py::strip(arg);
    return a == "in_" + r || a == "in_E" + r || a == "unaff_" + r || a == "unaff_E" + r;
}

// ---------------------------------------------------------------------------------------------- _seen
// What the function's text is laid out from, as one number: a layout made in the same state is the
// same layout (the Python made it again each time; the text, and all it records, come out the same).
uint64_t layout_key() {
    std::hash<std::string> hs;
    std::hash<const void*> hp;
    uint64_t k = 1469598103934665603ULL;
    auto mix = [&](uint64_t v) { k = (k ^ v) * 1099511628211ULL; };
    auto bag = [&](uint64_t v) { return v * 0x9E3779B97F4A7C15ULL; };
    mix(now->mut);
    uint64_t s = 0;
    for (auto& kv : now->marks) s += bag(hp(kv.first) ^ hs(kv.second));
    mix(s);
    s = 0;
    for (auto& kv : now->decls) s += bag(hs(kv.first) ^ (hs(kv.second) << 1));
    mix(s);
    for (auto& d : now->drop) mix(hs(d));
    for (auto& d : now->frame) mix(hs(d));
    for (auto& kv : now->alias) mix(hs(kv.first) ^ (hs(kv.second) << 1));
    s = 0;
    for (auto x : now->gone) s += bag(hp(x));
    mix(s);
    s = 0;
    for (auto x : now->far_read) s += bag(hp(x));
    mix(s);
    for (auto* m : {&now->before, &now->after})
        for (auto& kv : m->items) {
            mix(hp(kv.first));
            for (auto& t : kv.second) mix(hs(t));
        }
    for (auto& d : now->declare_first) mix(hs(d.first) ^ (hs(d.second) << 1));
    mix(now->old_style ? 1 + now->old_style->size() : 0);
    if (now->old_style)
        for (auto& d : *now->old_style) mix(hs(d.second));
    mix(now->locals_text ? hs(*now->locals_text) + 1 : 0);
    mix(now->pops);
    mix(now->far.size());
    return k;
}

}  // namespace

IdSet seen_now() {
    uint64_t key = layout_key();
    if (now->seen_valid && key == now->seen_key) return now->seen;
    now->seen_key = key;
    now->seen_valid = true;
    now->seen.clear();
    now->seeing = true;
    now->at.clear();
    now->lines.clear();
    now->owners.clear();
    now->owner_of.clear();
    now->shown.clear();
    now->stmt_at.clear();
    now->top = make_flat();
    struct Done {
        ~Done() { now->seeing = false; }
    } done;
    function_text(now->doc, now->locals, now->top);
    return now->seen;
}

// ---------------------------------------------------------------------------------------------- the pointer passes
namespace {

void p_frame_through_ss(Nodes& nodes, const std::set<std::string>& arrays) {
    static const re::Regex TY("([\\w ]+?) ?\\*");
    auto in_frame = [&](const X& n) {
        if (n.get("node") != "Cast") return false;
        std::string tt = type_text(n.get("type"));
        if (tt != "int2" && tt != "uint2") return false;
        const X v = at(n, "x");
        if (unary(v, "&")) return at(v, "x").get("node") == "Name" && (bool)R_FRAME().fullmatch(name_of(at(v, "x")));
        return v.get("node") == "Name" && arrays.count(name_of(v)) != 0;
    };
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Unary" || e.get("op") != "*" || py::truthy(e.get("postfix")) || at(e, "x").get("node") != "Cast") continue;
        X c = at(e, "x");
        re::Match ty = TY.fullmatch(type_text(c.get("type")));
        X sum_ = at(c, "x").get("node") == "Paren" ? at(at(c, "x"), "x") : at(c, "x");
        if (!ty || sum_.get("node") != "Binary" || sum_.get("op") != "+") continue;
        auto terms = terms_of(sum_);
        // (and one of the frame's arrays itself, at an index the function works out: `*(DWORD *)(axStack_14 + i * 4 + -0x10)`, SUWIN's 3:261A, which reads a
        // table of far pointers in its frame through ss: where the C read it through ds:. At a number alone it is a place in the frame, read from BP)
        const bool array_at = terms[0].get("node") == "Name" && arrays.count(name_of(terms[0])) != 0 &&
                              std::any_of(terms.begin() + 1, terms.end(), [](const X& t) { return t.get("node") != "Lit" && !(t.get("node") == "Unary" && at(t, "x").get("node") == "Lit"); });
        if (!(in_frame(terms.back()) || (terms.size() == 2 && in_frame(terms[0])) || array_at)) continue;
        now->ss_casts.insert(id(c));
        std::string t = ty.group(1);
        rewrite(c, [t, sum_](const X& cc) {
            return "(" + pops(t + (now->far_read.count(id(cc)) ? " __far" : "") + " *") + ")" + mk_fp_text("codebreaker_ss()", sum_, ",");
        });
    }
}

// Whether what `e` holds is a signed number (its type says) that something above it uses as one: a division, a shift right, a comparison, or a
// conversion to a wider number, met before anything that takes the same bits either way. A half of a long, or two argument words read as one, is written as a
// read of its place, whose type is made up here: unsigned, MMSYSTEM's MMIOSETBUFFER compared `_a2 < iVar6` and COMMCTRL's 8:0804 halved a width that way.
static bool used_signed(const X& e, const ParentMap& parent) {
    const auto kind_of = [](const X& n) {
        const X t = n.get("type");
        return t.is_dict() ? py::str_of(t.get("kind")) : std::string();
    };
    const auto bits = [](const std::string& kind) { return kind == "i8" ? 8 : kind == "i16" ? 16 : kind == "i32" ? 32 : 0; };
    const int own = bits(kind_of(e));
    if (own == 0) return false;
    static const std::set<std::string> SIGNED = {"/", "%", "<", ">", "<=", ">="}, SAME = {"+", "-", "*", "&", "|", "^"};
    X n = e;
    for (X up = parent_of(parent, n); !up.is_none(); n = up, up = X(parent_of(parent, n))) {
        if (up.get("node") == "Paren") continue;
        if (up.get("node") == "Unary" && up.get("op") == "-" && !py::truthy(up.get("postfix"))) continue;
        if (up.get("node") == "Cast") return bits(kind_of(up)) > own || kind_of(up) == "u32";
        if (up.get("node") != "Binary") return false;
        const std::string op = py::str_of(up.get("op"));
        if (SIGNED.count(op)) return true;
        if (op == ">>") return same(at(up, "left"), n);
        if (!SAME.count(op) || bits(kind_of(up)) == 0) return false;
    }
    return false;
}

void p_pieces(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex PIECE("_(\\d+)_(\\d+)_");
    ParentMap parent = parents(nodes);
    for (auto& np : nodes) {
        const X& e = np.e;
        X p = np.p;
        if (!(at(e, "node") == "Select" && !arrow(e))) continue;
        re::Match m = PIECE.fullmatch(name_of(e));
        if (!m) continue;
        while (!p.is_none() && at(p, "node") == "Paren") {
            X q = parent_of(parent, p);
            p = q;
        }
        std::map<int64_t, std::string> table = {{1, "uint1"}, {2, "uint2"}, {4, "uint4"}};
        if (!now->sixteen) table[8] = "uint8";
        const std::string other = now->sixteen ? "uint2" : "uint4";
        if (now->f.lane != "powerpc") {   // (its PIECE has no sign)
            bool ord = !p.is_none() && at(p, "node") == "Binary" &&
                       (at(p, "op") == "<" || at(p, "op") == ">" || at(p, "op") == "<=" || at(p, "op") == ">=");
            const X own = e.get("type");
            const std::string kind = own.is_dict() ? py::str_of(own.get("kind")) : std::string();
            // (a value of the unknown type is compared as a number without a sign: the decompiler casts it where the comparison is signed. WINFILE's 8:093A,
            // `4 < x._2_2_`, let the place -6 through and called what stands before its table)
            const bool unknown = kind == "class" && py::startswith(py::str_of(own.get("name")), "xunknown");
            // (beside a value whose type has a sign and that is not cast, the comparison has one: else the decompiler casts that value. KERNEL32's BFFA1ED7
            // looks whether a point, which may lie left of or above 0, is in a window)
            const auto beside_signed = [&] {
                X beside = at(p, "left");
                while (beside.get("node") == "Paren") beside = at(beside, "x");
                if (same(beside, e)) beside = at(p, "right");
                while (beside.get("node") == "Paren") beside = at(beside, "x");
                const X type = beside.get("type");
                const std::string its = type.is_dict() ? py::str_of(type.get("kind")) : std::string();
                return at(beside, "node") != "Lit" && !(at(beside, "node") == "Unary" && beside.get("op") == "-") && (its == "i8" || its == "i16" || its == "i32");
            };
            if ((ord && !unknown && !py::startswith(kind, "u")) || (ord && unknown && beside_signed()) || used_signed(e, parent))
                for (auto& [bytes, name] : table) name = "int" + std::to_string(bytes);
        }
        std::string off = m.group(1);
        int64_t size = py::int_parse(m.group(2), 10);
        std::string ty = table.count(size) ? table[size] : other;
        if (now->f.lane == "powerpc") {
            rewrite(e, [off, ty](const X& s) { return "PIECE(" + sub(token(s), at(s, "obj"), 0) + ", " + off + ", " + ty + ")"; });
            continue;
        }
        // (three bytes, which no type has: read and written through the long they are in. As a word the top byte was left out: SYSDETMG's 5:9CDE)
        if (const std::int64_t at_byte = py::int_parse(off, 10); now->sixteen && size == 3) {
            const auto in = [at_byte](const X& s) { return "(*(uint4 *)((char *)&" + sub(token(s), at(s, "obj"), 0) + " + " + std::to_string(at_byte ? at_byte - 1 : 0) + "))"; };
            const std::string kept = at_byte ? " & 0xff)" : " & 0xff000000)";
            if (!p.is_none() && at(p, "node") == "Assign" && !py::truthy(p.get("op")) && same(at(p, "target"), e) && !in_whole(p))
                rewrite(p, [in, kept, at_byte](const X& a) {
                    const std::string value = "(uint4)(" + expr(at(a, "value")) + ")", long_in = in(at(a, "target"));
                    return long_in + " = (" + long_in + kept + " | (" + value + (at_byte ? " << 8)" : " & 0xffffff)");
                });
            else rewrite(e, [in, at_byte](const X& s) { return "(" + in(s) + (at_byte ? " >> 8)" : " & 0xffffff)"); });
            continue;
        }
        // (a half that is a near pointer, read through: `*xStack_c._2_2_`, NETDI's 36:1978)
        if (now->sixteen && size == 2 && !p.is_none() && at(p, "node") == "Unary" && at(p, "op") == "*" && !py::truthy(p.get("postfix")) && py::truthy(p.get("type"))) ty = type_text(p.get("type")) + " *";
        // (a variable in the function's own code segment is far from its data: TAPI's 20:3DC8 took the segment of a text's address from DS:000E)
        static const re::Regex RAM("[a-z]+Ram([0-9a-f]{4})[0-9a-f]{4}");
        const X whole = at(e, "obj");
        const re::Match ram = now->sixteen && now->f.selector && at(whole, "node") == "Name" && !field_sym(whole) ? RAM.fullmatch(name_of(whole)) : re::Match();
        const std::string space = ram && py::int_parse(ram.group(1), 16) == *now->f.selector ? " __far" : "";
        rewrite(e, [off, ty, space](const X& s) { return "(*(" + ty + space + " *)((char" + space + " *)&" + sub(token(s), at(s, "obj"), 0) + " + " + off + "))"; });
    }
}

// A number of four bytes handed to a function whose value two hold is written as four: no declaration of the callee says what it takes, so `0` was pushed
// as one word and everything after it moved down (NETDI's 35:06A4, 0820 and 08C0 each pass sub_35_0174 far pointers that are null).
static void wide_number_arguments(Nodes& nodes) {
    static const re::Regex MADE("(?:CONCAT|SUB|ZEXT|SEXT|CARRY|SCARRY|SBORROW)\\d+|out|MAKELONG|int(?:_|[0-9a-fA-F]{2}).*|MK_FP|FP_SEG|FP_OFF|codebreaker_\\w+");
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Call" || in_whole(e) || !py::truthy(e.get("args"))) continue;
        const X t = e.get("target");
        if (t.is_none() || (t.get("node") == "Name" && MADE.fullmatch(name_of(t)))) continue;
        for (auto& a : e.get("args").seq()) {
            const bool minus = at(a, "node") == "Unary" && a.get("op") == "-" && !py::truthy(a.get("postfix")) && at(a, "x").get("node") == "Lit";
            if ((at(a, "node") != "Lit" && !minus) || in_whole(a)) continue;
            const ir::Type* type = a.get("type").as_type();
            const auto* prim = type != nullptr ? std::get_if<ir::PrimType>(&type->body) : nullptr;
            if (prim == nullptr || (prim->prim != ir::Prim::I32 && prim->prim != ir::Prim::U32)) continue;
            const std::string spelled = lit(minus ? at(a, "x") : a);
            static const re::Regex NUMBER("0[xX][0-9a-fA-F]{1,4}|\\d{1,5}");
            if (!NUMBER.fullmatch(spelled) || py::int_parse(spelled, 0) > 0xFFFF) continue;
            const std::string s = "(int4)" + std::string(minus ? "-" : "") + spelled + (py::int_parse(spelled, 0) > 0x7FFF ? "L" : "");
            rewrite(a, [s](const X&) { return s; });
        }
    }
}

void p_null_is_zero(Nodes& nodes, const std::set<std::string>&) {
    if (now->sixteen) wide_number_arguments(nodes);
    // A byte passed or returned in a word whose upper half is AH as the function was entered (CONCAT11((char)((uint2)in_AX >> 8), x)): a compiler
    // pushes AX with whatever AH holds for a char, and no C is given anything there. The word is the byte. Only where the function reads nothing else
    // of in_AX -- an argument in AX is one the description names, and is used whole.
    if (now->sixteen) {
        static const re::Regex ENTRY_AH("\\((?:char|u?int1)\\)\\(\\((?:u?int2|xunknown2)\\)in_AX >> 8\\)|\\((?:char|u?int1)\\)\\(in_AX >> 8\\)");
        std::vector<X> junk;
        std::size_t reads = 0;
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") == "Name" && !field_sym(e) && name_of(e) == "in_AX") ++reads;
            if (at(e, "node") != "Call" || in_whole(e) || name_of(dict_or_empty(e.get("target"))) != "CONCAT11") continue;
            if ((py::truthy(e.get("args")) ? e.get("args").size() : 0) == 2 && ENTRY_AH.fullmatch(expr(e.get("args")[0]))) junk.push_back(e);
        }
        if (!junk.empty() && reads == junk.size())
            for (const X& e : junk) rewrite(e, [](const X& c) { return "((uint2)(uint1)(" + expr(c.get("args")[1]) + "))"; });
        // The same for a byte pushed in a register whose upper half is what a call left there or, for the others, what the caller did:
        // `mov al, [bp+8] / push ax` is f(CONCAT11(extraout_AH, a2)). Only as an argument, and only where nothing else reads the name.
        static const re::Regex LEFT("extraout_([ABCD]H)"), ENTRY_HIGH("\\((?:char|u?int1)\\)\\((?:\\((?:u?int2|xunknown2)\\))?(in_[BCD]X) >> 8\\)"),
            IN("in_[BCD]X|extraout_[ABCD]H"), MACRO("(?:CONCAT|SUB|ZEXT|SEXT|CARRY|SCARRY|SBORROW)\\d+|out|MK_FP|MAKELONG|int(?:_|[0-9a-fA-F]{2}).*");
        // A register nothing gave a value: AL of a DOS call that has only its number set (`mov ah, 19h / int 21h` is int21(CONCAT11(0x19, in_AL))), and
        // DX:AX of a function that returns without a result on one of its ways (`return CONCAT22(in_DX, in_AX)`). Zero, where nothing else reads it.
        static const re::Regex UNSET("in_(?:AL|AX|DX)");
        std::map<std::string, std::vector<X>> left;
        std::map<std::string, std::size_t> whole;
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") == "Name" && !field_sym(e) && UNSET.fullmatch(name_of(e))) ++whole[name_of(e)];
            if (at(e, "node") != "Call" || in_whole(e) || !py::truthy(e.get("args"))) continue;
            const X given = e.get("args");
            const std::string called = name_of(dict_or_empty(e.get("target")));
            if (called == "int21" && at(given[0], "node") == "Call" && name_of(dict_or_empty(given[0].get("target"))) == "CONCAT11") {
                const X ax = given[0].get("args");
                if (ax.size() == 2 && at(ax[0], "node") == "Lit" && at(ax[1], "node") == "Name" && name_of(ax[1]) == "in_AL") left["in_AL"].push_back(ax[1]);
            }
            if (called == "CONCAT22" && given.size() == 2 && at(given[0], "node") == "Name" && name_of(given[0]) == "in_DX") {
                left["in_DX"].push_back(given[0]);
                if (at(given[1], "node") == "Name" && name_of(given[1]) == "in_AX") left["in_AX"].push_back(given[1]);
            }
        }
        for (const auto& [name, places] : left)
            if (whole[name] == places.size())
                for (const X& e : places) rewrite(e, [](const X&) { return std::string("0"); });
        std::map<std::string, std::vector<X>> halves;
        std::map<std::string, std::size_t> read;
        // (or a local that holds such a half on one way and a number on the others -- `xVar2 = 0; if (..) { ..; xVar2 = extraout_AH; }` -- read only so)
        std::map<std::string, std::size_t> given_high, named;
        std::map<std::string, std::vector<X>> takes_half;
        std::set<std::string> other;
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") == "Name" && !field_sym(e)) ++named[name_of(e)];
            if (at(e, "node") != "Assign" || at(e, "target").get("node") != "Name") continue;
            const std::string to = name_of(at(e, "target"));
            const X value = at(e, "value");
            if (at(value, "node") == "Name" && LEFT.fullmatch(name_of(value))) takes_half[to].push_back(value);
            else if (at(value, "node") != "Lit") other.insert(to);
            ++given_high[to];
        }
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") == "Name" && !field_sym(e) && IN.fullmatch(name_of(e))) ++read[name_of(e)];
            if (at(e, "node") != "Call" || in_whole(e) || !py::truthy(e.get("args")) || MACRO.fullmatch(name_of(dict_or_empty(e.get("target"))))) continue;
            const X& given = e.get("args");
            for (std::size_t k = 0; k < given.size(); ++k) {
                const X& a = given[k];
                if (at(a, "node") != "Call" || in_whole(a) || name_of(dict_or_empty(a.get("target"))) != "CONCAT11" || !py::truthy(a.get("args")) || a.get("args").size() != 2) continue;
                const std::string high = expr(a.get("args")[0]);
                if (at(a.get("args")[0], "node") == "Name") ++given_high[high];
                if (LEFT.fullmatch(high)) halves[high].push_back(a);
                else if (auto m = ENTRY_HIGH.fullmatch(high)) halves[m.group(1)].push_back(a);
            }
        }
        // (and the caller's BP, odd, a far prologue saves -- `inc bp / push bp`, the runtime's fprintf in SYSDETMG: a local nothing reads)
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") != "Assign" || at(e, "target").get("node") != "Name") continue;
            const X value = at(e, "value");
            if (at(value, "node") != "Binary" || at(value, "op") != "+" || at(value, "left").get("node") != "Name" || name_of(at(value, "left")) != "unaff_BP") continue;
            if (at(value, "right").get("node") == "Lit" && named["unaff_BP"] == 1 && named[name_of(at(e, "target"))] == 1) rewrite(value, [](const X&) { return std::string("0"); });
        }
        // The upper half of a register as it was on entry, wherever it goes: a compiler reads none of it on purpose, and an assembly function that takes its
        // argument there does not do what this C does (the checker enters with numbers in BX, CX and DX). `mov dl, [bp+6] / int 21h` has DH of the caller's.
        {
            static const re::Regex ENTRY_BYTE("\\((?:char|xunknown1|u?int1)\\)\\((?:\\((?:u?int2|xunknown2)\\))?(in_[ABCD]X) >> 8\\)");
            std::map<std::string, std::vector<X>> uppers;
            for (auto& np : nodes) {
                const X& e = np.e;
                if (at(e, "node") != "Cast" || in_whole(e)) continue;
                if (auto m = ENTRY_BYTE.fullmatch(expr(e))) uppers[m.group(1)].push_back(e);
            }
            for (const auto& [name, places] : uppers)
                if (named[name] == places.size())
                    for (const X& e : places) rewrite(e, [](const X&) { return std::string("0"); });
        }
        for (const auto& [name, values] : takes_half)
            if (!other.contains(name) && given_high[name] == named[name])
                for (const X& e : values) rewrite(e, [](const X&) { return std::string("0"); });
        for (const auto& [name, places] : halves)
            if (read[name] == places.size())
                for (const X& e : places) rewrite(e, [](const X& c) { return "((uint2)(uint1)(" + expr(c.get("args")[1]) + "))"; });
    }
    static const re::Regex WIDE("(?:xunknown4|u?int4) (\\w+)");
    std::set<std::string> wide;   // (the locals that are numbers of four bytes)
    if (now->sixteen)
        for (auto& v : now->locals)
            if (re::Match w = WIDE.fullmatch(decl_now(v))) wide.insert(w.group(1));
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") == "Binary" && (at(e, "op") == "==" || at(e, "op") == "!=")) {
            const X r = at(e, "right");
            X rt = dict_or_empty(r.get("type"));
            if (r.get("node") == "Cast" && (rt.get("kind") == "ptr" || rt.get("kind") == "fnptr") && at(r, "x").get("node") == "Lit" &&
                lit(at(r, "x")) == "0x0")
                rewrite(r, [](const X&) { return std::string("0"); });
            // (a number of four bytes beside a number made a pointer, `xStack_a == (char *)0xffffffff`: SETUPX's 33:01EE)
            else if (now->sixteen && r.get("node") == "Cast" && rt.get("kind") == "ptr" && at(r, "x").get("node") == "Lit" && at(e, "left").get("node") == "Name" &&
                     !field_sym(at(e, "left")) && (is_far(rt) || wide.count(name_of(at(e, "left"))) != 0))
                // (which it is by the time it is written: far_locals declares some of them far pointers, 33:0000; a far pointer beside FFFF:FFFF is another
                // from the start, 33:0642's `pxStack_6 == (xunknown1 *)0xffffffff`, which as a near one was DS:FFFF)
                rewrite(r, [n = name_of(at(e, "left"))](const X& c) {
                    const bool number = std::any_of(now->locals.begin(), now->locals.end(), [&](const X& v) {
                        const re::Match w = WIDE.fullmatch(decl_now(v));
                        return w && w.group(1) == n;
                    });
                    return (number ? "(uint4)" : "(void __far *)") + lit(at(c, "x"));
                });
        }
    }
}

std::pair<X, std::string> last_name(const X& e0) {
    std::string before = " ";
    X e = e0;
    while (true) {
        std::string n = node_kind(e);
        if (n == "Name") return {e, before};
        Tok3 tok = token(e);
        X kid;
        if (n == "Binary") {
            kid = at(e, "right");
            before = " ";
        } else if (n == "Assign") {
            kid = at(e, "value");
            before = " ";
        } else if (n == "Unary" && !py::truthy(e.get("postfix"))) {
            kid = at(e, "x");
            before = py::str_of(at(e, "op"));
        } else if (n == "Cast") {
            kid = at(e, "x");
            before = ")";
        } else
            return {X(), ""};
        if (bracket(tok, kid, n != "Unary" ? 1 : 0)) return {X(), ""};
        e = kid;
    }
}

void p_global_pointer_steps(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex PIECE("_(\\d+)_(\\d+)_"), PG("p+[a-z]*Ram[0-9a-f]{8}");
    for (auto& np : nodes) {
        const X& e = np.e;
        std::pair<X, std::string> lb;
        if (at(e, "node") == "Select" && in_whole(e) && PIECE.fullmatch(name_of(e))) {
            const X obj = at(e, "obj");
            if (bracket(token(e), obj, 0)) continue;
            lb = obj.get("node") == "Name" ? std::make_pair(obj, std::string("&")) : last_name(obj);
        } else if (at(e, "node") != "Binary" || at(e, "op") != "+" || bracket(token(e), at(e, "left"), 0))
            continue;
        else
            lb = last_name(at(e, "left"));
        if (lb.first.is_none() || lb.second == "*" || lb.second == ")" || !PG.fullmatch(name_of(lb.first))) continue;
        // (a step from a pointer to more than a byte is counted in what it points at: `piRam10f8029c + -4` is 8 bytes back in USER's 5:0A6E, and as
        // `(uint1 *)piRam10f8029c + -4` it was 4; EnumClipboardFormats looked for the end of its list half way through it)
        const X type = at(lb.first, "type");
        const std::string to = at(type, "kind") == "ptr" ? type_text(type.get("to"), "", false) : std::string();
        const bool bytes = to.empty() || to == "uint1" || to == "int1" || to == "xunknown1" || to == "char" || to == "bool" || to == "code" || to == "void";
        if (at(e, "node") == "Binary" && !bytes) {
            if (now->sixteen) continue;   // (its module's header gives the global this type)
            rewrite(lb.first, [type](const X& x) { return "(" + type_text(type, "", false) + ")" + name_of(x); });
        } else
            rewrite(lb.first, [](const X& x) { return "(uint1 *)" + name_of(x); });
    }
}

void p_one_name_for_globals(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex R("_[a-z]+Ram[0-9a-f]{8}");
    for (auto& np : nodes)
        if (at(np.e, "node") == "Name" && R.fullmatch(name_of(np.e))) rewrite(np.e, [](const X& x) { return name_of(x).substr(1); });
}

// ---------------------------------------------------------------------------------------------- what the module says
bool is_wide(const std::string& w) {
    return w == "xunknown4" || w == "int4" || w == "uint4" || w == "undefined4" || w == "float4";
}
std::string heading_words_text(const Heading& h, const X& doc, const Strs& more = {}) {
    Strs all{h.result};
    all.insert(all.end(), h.mods.begin(), h.mods.end());
    all.insert(all.end(), h.words.begin(), h.words.end());
    all.push_back(py::str_of(at(doc, "name")));
    all.insert(all.end(), more.begin(), more.end());
    return py::join(" ", all);
}

// Whether a call's result is four bytes (a long, a far pointer: DX:AX).
static bool long_result(const X& call) {
    const X ty = call.get("type");
    if (!py::truthy(ty)) return false;
    const X kind = ty.get("kind");
    return kind == "i32" || kind == "u32" || (kind == "ptr" && (ty.get("space") == "far" || ty.get("space") == "near32")) || (kind == "class" && (ty.get("name") == "xunknown4" || ty.get("name") == "undefined4"));
}

void p_joined_arguments(Nodes& nodes, const std::set<std::string>&) {
    const ParentMap parent = parents(nodes);
    static const re::Regex J("_(a\\d+|param_\\d+)");
    Heading h = heading(now->doc);
    bool far_fn = heading_words_text(h, now->doc).find("far") != std::string::npos;
    const std::map<std::string, std::int64_t>& widths = far_fn ? now->f.widths_far : now->f.widths_near;
    for (auto& np : nodes) {
        const X& e = np.e;
        const X& p = np.p;
        if (at(e, "node") != "Name") continue;
        re::Match m = J.fullmatch(name_of(e));
        if (!m) continue;
        std::string a = m.group(1);
        if (!p.is_none() && at(p, "node") == "Unary" && p.get("op") == "*" && !py::truthy(p.get("postfix")) && same(at(p, "x"), e)) {
            const auto w = widths.find(a);
            bool one = w != widths.end() && w->second == 1;
            // (called, it is a far pointer to a function: the callback SETUPX's 4:55D2 is passed, `(*_a3)(a1, a2, &x, ss)`)
            const X* user = &parent_of(parent, p);
            X inner = p;
            while (!user->is_none() && user->get("node") == "Paren") {
                inner = *user;
                user = &parent_of(parent, inner);
            }
            if (!user->is_none() && user->get("node") == "Call" && same(user->get("target"), inner)) {
                const bool wide = long_result(*user);
                rewrite(p, [a, wide](const X&) {
                    return std::string("*(*(") + (wide ? "code4" : "code") + (now->f.callee_pops ? "_callee_pops" : "") + " __far * *)&" + a + ")";
                });
                continue;
            }
            // (four bytes where the read or the store is of four: MMSYSTEM's 3:0476 stores a long, `*_a3 = *(xunknown4 *)(iStack_a + 0xe)`, and half of it was
            // written)
            // (a store's own place has no type: what the pointer is to says it)
            const X held = e.get("type");
            const X ty = py::truthy(p.get("type")) ? p.get("type") : held.is_dict() ? held.get("to") : X();
            const std::string kind = ty.is_dict() ? py::str_of(ty.get("kind")) : std::string();
            const bool four = kind == "i32" || kind == "u32" || (kind == "class" && py::endswith(py::str_of(ty.get("name")), "4"));
            const std::string of = four ? (kind == "i32" ? "int4" : "uint4") : one ? "char" : "int2";
            rewrite(p, [a, of](const X&) { return "*(*(" + of + " __far * *)&" + a + ")"; });
        } else {
            const std::string as = used_signed(e, parent) ? "int4" : "uint4";
            rewrite(e, [a, as](const X&) { return "(*(" + as + " *)&" + a + ")"; });
        }
    }
}

void p_far_arguments(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex TY("([A-Za-z_]\\w*) \\*");
    const X& doc = now->doc;
    const std::set<std::int64_t>& loads = now->f.loads;
    const X params = doc.get("params");
    if (loads.empty() || !py::truthy(params)) return;
    Heading h = heading(doc);
    Strs texts;
    for (auto& p : params.seq()) {
        std::string pn = param_name(p);
        texts.push_back(type_text(p.get("type"), pn, now->far.count(pn) != 0));
    }
    bool near = heading_words_text(h, doc, texts).find("far") == std::string::npos;
    int64_t atw = near ? 4 : 6;
    struct W {
        std::string name, kind;
        bool wide;
    };
    std::map<int64_t, W> where;
    for (auto& prm : texts) {
        Strs ws = py::split_ws(prm);
        if (ws.empty()) py::raise("out of range", "list index out of range");
        std::string name = py::lstrip_chars(ws.back(), "*");
        bool wide = (prm.find('*') != std::string::npos && prm.find("__far") != std::string::npos) || is_wide(ws[0]);
        where[atw] = {name, ws[0], wide};
        atw += wide ? 4 : 2;
    }
    auto word3 = [](const std::string& k) { return k == "xunknown2" || k == "int2" || k == "uint2"; };
    std::map<std::string, std::string> segment_of;
    for (const std::int64_t o : loads) {
        if (!where.count(o) || !where.count(o + 2)) continue;
        W a = where[o], b = where[o + 2];
        if (a.wide || b.wide || !word3(a.kind) || !word3(b.kind)) continue;
        segment_of.emplace(a.name, b.name);
    }
    if (segment_of.empty()) return;
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Unary" || e.get("op") != "*" || py::truthy(e.get("postfix")) || at(e, "x").get("node") != "Cast") continue;
        const X c = at(e, "x");
        re::Match ty = TY.fullmatch(type_text(c.get("type")));
        if (!ty || !mark(c).empty() || in_whole(c)) continue;
        X v = at(c, "x").get("node") == "Paren" ? at(at(c, "x"), "x") : at(c, "x");
        std::string name, rest;
        if (v.get("node") == "Name" && segment_of.count(name_of(v))) {
            name = name_of(v);
        } else if (v.get("node") == "Binary" && v.get("op") == "+" && at(v, "left").get("node") == "Name" &&
                   segment_of.count(name_of(at(v, "left"))) && !bracket(token(v), at(v, "left"), 0)) {
            name = name_of(at(v, "left"));
            std::string inner = expr(v);
            if (inner.find('(') != std::string::npos || inner.find(')') != std::string::npos || !py::startswith(inner, name + " + ")) continue;
            rest = " + " + py::strip(py::split(inner, "+", 1)[1]);
        } else
            continue;
        std::string t = ty.group(1), s = segment_of[name];
        rewrite(e, [t, s, name, rest](const X&) { return "*(" + t + " __far *)CODEBREAKER_FAR(" + s + ", " + name + rest + ")"; });
    }
}

}  // namespace

Strs seg_layout_text(const std::vector<std::pair<int64_t, std::string>>& fields0, bool& ok) {
    auto fields = fields0;
    std::sort(fields.begin(), fields.end(), [](const std::pair<int64_t, std::string>& a, const std::pair<int64_t, std::string>& b) {
        return a.first < b.first;
    });
    Strs body;
    int64_t atb = 0;
    ok = true;
    for (auto& f : fields) {
        if (f.first < atb) {
            ok = false;
            return {};
        }
        if (f.first > atb) body.push_back("uint1 _pad_" + pyx(atb) + "[" + std::to_string(f.first - atb) + "];");
        body.push_back(f.second + " f_" + pyx(f.first) + ";");
        auto it = SIZEOF.find(f.second);
        if (it == SIZEOF.end()) py::raise("missing", py::str_repr(f.second));
        atb = f.first + it->second;
    }
    return body;
}

namespace {

void p_selector_structs(Nodes& nodes, const std::set<std::string>&) {
    if (!now->f.selector_structs) return;
    std::vector<std::string>& decls = now->out.selector_decls ? *now->out.selector_decls : now->out.selector_decls.emplace();
    auto& shared = now->out.selector_shared ? *now->out.selector_shared : now->out.selector_shared.emplace();
    std::string fname = py::truthy(now->doc.get("name")) ? py::str_of(now->doc.get("name")) : "";
    ParentMap parent = parents(nodes);
    struct Use {
        X e, p;
        int64_t off;
        std::string ty;
    };
    std::vector<std::pair<std::string, std::vector<Use>>> groups;
    for (auto& np : nodes) {
        const X& e = np.e;
        auto parts = mk_fp(e);
        if (!parts || in_whole(e)) continue;
        X sel_e = parts->first, off_e = parts->second;
        if (off_e.get("node") != "Cast" || in_whole(off_e) || !mark(off_e).empty()) continue;
        std::string ty = py::replace(type_text(off_e.get("type")), " ", "");
        const X val = at(off_e, "x");
        if (!py::endswith(ty, "*") || py::count(ty, "*") != 1 || shape(val) != "number" || in_whole(val)) continue;
        int64_t off;
        try {
            off = py::int_parse(lit(val), 0);
        } catch (py::PyError& err) {
            if (err.type != "ValueError") throw;
            continue;
        }
        std::string sh = shape(sel_e);
        if ((sh != "identifier" && sh != "pointer" && sh != "field") || calls_in(sel_e)) continue;
        X up = np.p;
        bool inside = false;
        while (!up.is_none()) {
            if (mk_fp(up)) {
                inside = true;
                break;
            }
            X q = parent_of(parent, up);
            up = q;
        }
        if (inside) continue;
        std::string sel = py::join(" ", py::split_ws(expr(sel_e)));
        auto it = std::find_if(groups.begin(), groups.end(), [&](const std::pair<std::string, std::vector<Use>>& g) { return g.first == sel; });
        if (it == groups.end()) {
            groups.push_back({sel, {}});
            it = groups.end() - 1;
        }
        it->second.push_back({e, np.p, off, ty.substr(0, ty.size() - 1)});
    }
    int made = 0;
    static const re::Regex NONW("\\W");
    for (auto& g : groups) {
        const std::string& sel = g.first;
        std::vector<std::pair<int64_t, std::string>> fields;
        bool bad = false;
        for (auto& u : g.second) {
            auto f = std::find_if(fields.begin(), fields.end(), [&](const std::pair<int64_t, std::string>& x) { return x.first == u.off; });
            if (f != fields.end() && f->second != u.ty) {
                bad = true;
                break;
            }
            if (f == fields.end()) fields.push_back({u.off, u.ty});
        }
        if (bad || fields.size() < 2) continue;
        bool unknown = false;
        for (auto& f : fields) unknown = unknown || !SIZEOF.count(f.second);
        if (unknown) continue;
        bool ok;
        Strs body = seg_layout_text(fields, ok);
        if (!ok) continue;
        made++;
        std::string name;
        if (R_RAM().fullmatch(sel)) {
            name = "seg_" + sel;
            std::map<std::int64_t, std::string>& mine = shared[name][fname];
            mine.clear();
            for (auto& f : fields) mine[f.first] = f.second;
        } else {
            std::string tag = R_IDENT().fullmatch(sel) ? sel : "sel" + std::to_string(made);
            name = "seg_" + NONW.sub("_", fname) + "_" + tag;
            decls.push_back("typedef _Packed struct " + name + " { " + py::join(" ", body) + " } " + name + ";");
        }
        if (const auto r = now->f.selector_renames.find(name); r != now->f.selector_renames.end()) name = r->second;
        for (auto& u : g.second) {
            X s = at(u.e, "args")[0];
            int64_t o = u.off;
            bool read = unary_as_read(u.p, "*", parent);
            now->seg_ptrs.push_back({read ? id(u.p) : id(u.e), name, s});
            if (read)
                rewrite(u.p, [name, s, o](const X&) { return "SEG_PTR(" + name + ", " + expr(s) + ")->f_" + pyx(o); });
            else
                rewrite(u.e, [name, s, o](const X&) { return "(&SEG_PTR(" + name + ", " + expr(s) + ")->f_" + pyx(o) + ")"; });
        }
    }
}

std::map<std::string, std::string> pointer_distances(const X& doc) {
    static const re::Regex R("(?<![\\w*])[A-Za-z_]\\w*\\s+(__far\\s*)?\\*+\\s*(\\w+)(?: \\[\\d*\\])?");
    std::map<std::string, std::string> out;
    std::vector<std::pair<std::string, X>> decls = params_of(doc);
    for (auto& v : now->locals) decls.push_back({loc_name(v), v.get("type")});
    for (auto& nt : decls) {
        re::Match m = R.fullmatch(type_text(nt.second, nt.first, now->far.count(nt.first) != 0));
        if (m) out.emplace(m.group(2), m.has(1) ? "far" : "near");
    }
    return out;
}

bool near_number(const std::string& inner);

// (`far_already`: the base is a far pointer by its declaration, not a near number)
std::string gap_cast(const std::string& pt, const std::string& base, bool far_already) {
    std::string inner = "(" + base + ")";
    if (!far_already && py::endswith(pt, "__far *") && now->has("near_to_far") && near_number(inner))
        return "(" + pt + ")(" + pt.substr(0, pt.size() - std::string(" __far *").size()) + " *)" + inner;
    return "(" + pt + ")" + inner;
}

std::string gap_base(const X& e, const X& base, bool dot) {
    std::string arg = expr(base);
    if (bracket(token(e), base, 0)) arg = "(" + arg + ")";
    return dot ? "&(" + arg + ")" : arg;
}

void p_struct_gaps(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex GAP("field_0x([0-9a-f]+)"), ROOT("\\(*(\\w+)"), CASTR("\\(+\\s*\\w+\\s*(__far\\s*)?\\*\\s*\\)");
    bool flat = !now->sixteen;
    std::set<std::string> kept;   // (structures that are the function's own locals)
    if (!flat)
        for (auto& v : now->locals)
            if (decl_now(v).find('*') == std::string::npos) kept.insert(loc_name(v));
    std::optional<std::map<std::string, std::string>> distance;
    ParentMap parent = parents(nodes);
    for (auto& np : nodes) {
        const X& e = np.e;
        const X& p = np.p;
        if (at(e, "node") != "Select") continue;
        re::Match mm = GAP.fullmatch(name_of(e));
        if (!mm || in_whole(e)) continue;
        if (!distance) distance = !flat ? pointer_distances(now->doc) : std::map<std::string, std::string>();
        bool a = arrow(e);
        X base = a ? at(at(e, "obj"), "x") : at(e, "obj");
        // (`&sStack_80.field_0x8` of a local, NETDI's 36:15F8: near, whatever the module's structures are)
        const bool local = !a && base.get("node") == "Name" && !in_whole(base) && kept.count(name_of(base)) != 0;
        if (!flat && !now->f.selector_structs && !local) continue;
        std::string arg = gap_base(e, base, false);
        re::Match root = ROOT.match(arg);
        std::optional<std::string> d;
        if (root) {
            auto it = distance->find(root.group(1));
            if (it != distance->end()) d = it->second;
        }
        re::Match c = CASTR.match(arg);
        if (c) d = c.has(1) ? "far" : "near";
        if (flat || local) d = "near";
        if (!d) continue;
        std::string ptr = *d == "far" ? "uint1 __far *" : "uint1 *";
        bool dot = !a;
        std::string k = mm.group(1);
        X ee = e;
        // (`&param_1->field_0x0 + n` of a far pointer: cast to a near one first, its segment was gone and DS stood in its place -- SETUPX's heap, 33:20F2,
        // whose walk of its free list faulted after Setup's Choose Directory page)
        X from = base;
        while (from.get("node") == "Paren" && !in_whole(from)) from = X(at(from, "x"));
        const bool far_already = *d == "far" && a && !c && from.get("node") == "Name" && !in_whole(from) && !field_sym(from);
        if (unary_as_read(p, "&", parent)) {
            rewrite(p, [base, ptr, k, dot, ee, far_already](const X&) { return "(" + gap_cast(ptr, gap_base(ee, base, dot), far_already) + " + 0x" + k + ")"; });
            if (!dot && in_whole(p)) now->gap_base[id(p)] = base;
            if (local && in_whole(p)) now->gap_local.insert(id(p));
        } else
            rewrite(e, [base, ptr, k, dot, ee, far_already](const X&) { return "(*(" + gap_cast(ptr, gap_base(ee, base, dot), far_already) + " + 0x" + k + "))"; });
    }
}

void p_own_segment_calls(Nodes& nodes, const std::set<std::string>&) {
    if (!now->f.selector) return;
    const std::int64_t own = *now->f.selector;
    std::string spelled = "0x" + pyx(own);
    static const re::Regex NUM("0x[0-9a-fA-F]+|\\d+");
    auto ours = [&](const X& l) { return l.get("node") == "Lit" && NUM.fullmatch(lit(l)) && py::int_parse(lit(l), 0) == own; };
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Call") continue;
        X fn = dict_or_empty(e.get("target"));
        while (fn.get("node") == "Paren") {
            X x = at(fn, "x");
            fn = x;
        }
        if (fn.get("node") != "Unary" || (fn.get("op") != "*" && fn.get("op") != "&") || py::truthy(fn.get("postfix"))) continue;
        X target = strip_paren(at(fn, "x"));
        auto parts = mk_fp(target);
        // (behind casts too, `(code __far *)(uint1 __far *)MK_FP(cs, param_3)`: VER's 4:091E called the callback it is handed far, which returns near)
        while (!parts && target.get("node") == "Cast" && !in_whole(target)) {
            const X inner = strip_paren(at(target, "x"));
            target = inner;
            parts = mk_fp(target);
        }
        if (at(fn, "op") == "*" && parts && ours(parts->first)) {
            X off = parts->second;
            const bool wide = long_result(e);   // (four bytes come back: `code` answers an int)
            rewrite(fn, [off, wide](const X&) {
                return "(*(" + (wide ? std::string(now->pops ? "code4_callee_pops __near *" : "code4 __near *") : pops("code __near *")) + ")" + expr(off) + ")";
            });
        }
    }
    for (auto& np : nodes) {
        auto parts = mk_fp(np.e);
        if (parts && parts->first.get("node") == "Lit" && lit(parts->first) == spelled)
            rewrite(parts->first, [](const X&) { return std::string("codebreaker_cs()"); });
        // (`push cs / push 253Bh`, the address of a text beside the code for a call: SYSDETMG's 5:265C; and CS kept in a variable of its own, its 2:1354)
        const X& e = np.e;
        const auto is_own = [&](const X& l) { return l.get("node") == "Lit" && !in_whole(l) && lit(l) == spelled; };
        if (!parts && at(e, "node") == "Call" && e.get("args").is_list()) {
            const std::vector<X> args = e.get("args").seq();
            // (not a place in the data segment that is the selector's number, DS after it: `_WRITEDETLOG(1, 0x1010, DS)`, SYSDETMG's SDSOPEN)
            const auto is_ds = [&](const X& a) {
                const std::string value = py::strip(expr(a));
                const auto known = now->f.segment_values.find(value);
                // (its selector still a number: one beside this function's own)
                if (a.get("node") == "Lit" && a.get("value").is_int() && a.get("value").as_int() > 0x6803 && a.get("value").as_int() < 0x7003 && a.get("value").as_int() % 8 == 3 &&
                    a.get("value").as_int() != (std::int64_t)own)
                    return true;
                return value == "unaff_DS" || value == "codebreaker_ds()" || (known != now->f.segment_values.end() && known->second == "codebreaker_ds()");
            };
            for (size_t k = 0; k + 1 < args.size(); k++)
                if (args[k].get("node") == "Lit" && !is_own(args[k]) && is_own(args[k + 1]) && !(k + 2 < args.size() && is_ds(args[k + 2]))) rewrite(args[k + 1], [](const X&) { return std::string("codebreaker_cs()"); });
        }
        if (at(e, "node") == "Assign" && !py::truthy(e.get("op")) && at(e, "target").get("node") == "Name" && name_of(at(e, "target")) == "unaff_CS" && is_own(at(e, "value")))
            rewrite(at(e, "value"), [](const X&) { return std::string("codebreaker_cs()"); });
    }
}

const char* INTERRUPT_REGISTERS[] = {"ax", "bx", "cx", "dx", "si", "di", "ds", "es"};

std::optional<int64_t> int_call(const X& e) {
    static const re::Regex R("int([0-9a-f]{2})");
    if (e.get("node") != "Call") return std::nullopt;
    const X t = e.get("target");
    if (!py::truthy(t) || t.get("node") != "Name") return std::nullopt;
    re::Match m = R.fullmatch(name_of(t));
    if (!m) return std::nullopt;
    return py::int_parse(m.group(1), 16);
}

void p_interrupts(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex RES("int_E?([A-Z][A-Z])(?:_[0-9a-f]+)?");
    Interrupts& used = now->out.interrupts ? *now->out.interrupts : now->out.interrupts.emplace();
    ParentMap parent = parents(nodes);
    for (auto& np : nodes) {
        const X& e = np.e;
        auto vector = int_call(e);
        if (!vector) continue;
        X up = np.p;
        bool inside = false;
        while (!up.is_none()) {
            if (int_call(up)) {
                inside = true;
                break;
            }
            X q = parent_of(parent, up);
            up = q;
        }
        if (inside) continue;
        std::vector<X> args;
        if (py::truthy(e.get("args")))
            for (auto& a : e.get("args").seq())
                if (args.size() < 8) args.push_back(a);
        Strs regs;
        for (size_t k = 0; k < args.size(); k++)
            if (!passed_on(expr(args[k]), INTERRUPT_REGISTERS[k])) {
                regs.push_back(INTERRUPT_REGISTERS[k]);
            }
        used.insert(Interrupt{static_cast<std::uint32_t>(*vector), regs});
        int64_t v = *vector;
        rewrite(e, [v, regs, args](const X&) {
            Strs vals;
            for (size_t k = 0; k < args.size(); k++)
                if (std::find(regs.begin(), regs.end(), INTERRUPT_REGISTERS[k]) != regs.end()) vals.push_back(expr(args[k]));
            return "int" + py::hexpad(static_cast<uint64_t>(v), 2) + "_" + (regs.empty() ? std::string("none") : py::join("_", regs)) + "(" +
                   py::join(",", vals) + ")";
        }, true);
    }
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") == "Name" && !field_sym(e)) {
            re::Match m = RES.fullmatch(name_of(e));
            if (m) {
                std::string r = m.group(1);
                rewrite(e, [r](const X&) { return "int_" + r; });
            }
        }
    }
    for (auto& v : now->locals) {
        std::string n = loc_name(v);
        if (RES.fullmatch(n)) now->drop.insert(n);
    }
}

void p_entry_sp(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex OWN("\\w*Stack_([0-9a-f]+)"), W("\\w+"), PLACE("stack0x([0-9a-f]{4})"), TY("(\\w+) \\*"),
        NUM("\\d+|0x[0-9a-f]+");
    std::map<int64_t, std::pair<std::string, std::string>> own;
    for (auto& v : now->locals) {
        std::string n = loc_name(v);
        re::Match m = OWN.fullmatch(n);
        std::string t = type_text(v.get("type"));
        if (m && !now->drop.count(n) && W.fullmatch(t)) own[py::int_parse(m.group(1), 16)] = {t, n};
    }
    auto place = [&](const X& u) -> std::optional<int64_t> {
        if (unary(u, "&") && at(u, "x").get("node") == "Name") {
            re::Match m = PLACE.fullmatch(name_of(at(u, "x")));
            if (m) return py::int_parse(m.group(1), 16);
        }
        return std::nullopt;
    };
    IdSet taken;
    if (!own.empty()) {
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") != "Unary" || e.get("op") != "*" || py::truthy(e.get("postfix")) || in_whole(e)) continue;
            const X c = at(e, "x");
            if (c.get("node") != "Cast" || in_whole(c)) continue;
            re::Match ty = TY.fullmatch(type_text(c.get("type")));
            X v = at(c, "x");
            auto base = place(v);
            int64_t plus = 0;
            if (!base && v.get("node") == "Binary" && v.get("op") == "+" && at(v, "right").get("node") == "Lit" &&
                NUM.fullmatch(lit(at(v, "right")))) {
                base = place(at(v, "left"));
                plus = py::int_parse(lit(at(v, "right")), 0);
                X l = at(v, "left");
                v = l;
            }
            if (!ty || !base || in_whole(v)) continue;
            auto hit = own.find(0x10000 - *base - plus);
            if (hit != own.end()) {
                taken.insert(id(v));
                std::string t = ty.group(1);
                auto h = hit->second;
                now->virtual_[id(e)] = {h.second, h.first == t ? "plain" : "address"};
                rewrite(e, [h, t](const X&) {
                    return h.first == t ? local_text(h.second) : "*(" + pops(t + " *") + ")&" + local_text(h.second);
                });
            }
        }
    }
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") == "Name" && name_of(e) == ENTRY_SP) rewrite(e, [](const X&) { return std::string("codebreaker_entry_sp()"); });
        auto base = place(e);
        if (base && !taken.count(id(e))) {
            int64_t b = *base;
            rewrite(e, [b](const X&) { return "((uint1 *)codebreaker_entry_sp() + (int2)0x" + py::hexpad(static_cast<uint64_t>(b), 4) + ")"; });
        }
    }
}

// (a far pointer's high word as c_text's _far_addresses read it in the text)
const char* HIGH =
    "(?:\\(\\s*\\w+\\s*\\)\\s*\\(\\s*\\(\\s*uint4\\s*\\)\\s*(\\w+)\\s*>>\\s*0x10\\s*\\)|(\\w+)\\._2_2_|"
    "\\(?\\s*\\*\\s*\\(\\s*u?int2\\s*\\*\\s*\\)\\s*\\(\\s*\\(\\s*char\\s*\\*\\s*\\)\\s*&\\s*(\\w+)\\s*\\+\\s*2\\s*\\)\\s*\\)?)";

Opt high_of(const std::string& text) {
    static const re::Regex R(HIGH);
    re::Match m = R.fullmatch(text);
    if (!m) return std::nullopt;
    for (int g = 1; g <= 3; g++)
        if (m.has(g) && !m.group(g).empty()) return m.group(g);
    return std::nullopt;                                 // ('' or None ...: None)
}

// A far pointer's segment as it is written. A pointer that lies in an array of the frame has no name of its own: its high word is read where it lies.
// (MNMSHCO's 7:2C26 read the segment of `psStack_6`, which nothing declared.)
std::string segment_text(const X& seg) {
    const std::string text = expr(seg);
    const Opt pointer = high_of(py::strip(text));
    return pointer && now->ren.count(*pointer) != 0 ? "(*(uint2 *)((char *)&" + local_text(*pointer) + " + 2))" : text;
}

// `text`, a place worked out from the far pointer `p` through casts, brackets and sums, as a far pointer into p's segment: every cast on the
// way to p becomes one to a far pointer, for one to a near pointer or to a word loses the segment, and DS takes its place. NETDI's 17:06CE
// passed `(BYTE __far *)((int)((BYTE __far *)a3 + 8))`, MNMSHCO's 3:0ED6 `(int2)(code *)(int2)p`, WINFILE's 11:0430 wrote to and MNMFT_'s
// 5:052E compared with `(uint1 *)((T *)p) + 0xe`. Nothing when the way to p has something else in it.
Opt kept_far(const std::string& text, const std::string& p) {
    static const re::Regex CASTS("\\(\\s*([A-Za-z_][\\w ]*?)\\s*(?:__far\\s*)?((?:\\*\\s*)*)\\)\\s*(?=[\\w(&])"), NUMBER("u?int[24]|xunknown[24]");
    const std::string frame = "codebreaker_frame.";
    std::string out, casts;   // casts: those just read, one behind the other, as they are written
    bool number = false;      // a cast to a number is among them: the place is counted in bytes, whatever stands behind it
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] == ' ') {
            ++i;
            continue;
        }
        const size_t name = text.compare(i, frame.size(), frame) == 0 ? i + frame.size() : i, end = name + p.size();
        if (text.compare(name, p.size(), p) == 0 && (end >= text.size() || !(std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_')))
            return out + (casts.empty() ? "(uint1 __far *)" : casts) + text.substr(i);
        const re::Match m = CASTS.match(text.substr(i));
        if (m && m.group(1) != p) {
            const std::string stars = m.group(2);
            const bool pointer = stars.find('*') != std::string::npos;
            if (!pointer && !NUMBER.fullmatch(m.group(1))) return std::nullopt;
            if (!number) {
                std::string type = pointer ? m.group(1) : "uint1";
                for (auto k = std::count(stars.begin(), stars.end(), '*'); k > 1; --k) type += " *";
                casts += "(" + type + " __far *)";
            }
            number = number || !pointer;
            i += m.group(0).size();
            continue;
        }
        const bool address = text[i] == '&' && i + 1 < text.size() && text[i + 1] == '(';   // (`&((T *)p)->f`)
        if (text[i] != '(' && !address) return std::nullopt;
        out += casts + text[i];
        casts.clear();
        number = false;
        ++i;
    }
    return std::nullopt;
}

std::set<std::string> far_decl_names(const std::vector<std::pair<std::string, X>>& decls) {
    static const re::Regex R("__far\\s*\\*\\s*(\\w+)\\s*[;,)]");
    std::set<std::string> out;
    for (auto& nt : decls)
        for (auto& s : R.findall(type_text(nt.second, nt.first, now->far.count(nt.first) != 0) + ";")) out.insert(s);
    return out;
}

void p_far_addresses(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex LOW("\\s*\\(\\s*u?int2\\s*\\)\\s*(?:\\(\\s*void\\s*\\*\\s*\\)\\s*)?(\\w+)\\s*"), W("\\w+");
    ParentMap parent = parents(nodes);
    auto params = params_of(now->doc);
    std::vector<std::pair<std::string, X>> locs;
    for (auto& v : now->locals)
        if (!now->drop.count(loc_name(v))) locs.push_back({loc_name(v), v.get("type")});
    auto all = params;
    all.insert(all.end(), locs.begin(), locs.end());
    std::set<std::string> far_names = far_decl_names(all);
    std::map<std::string, std::string> high_vars;
    std::vector<std::pair<std::string, X>> high_sets;
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") == "ExprStmt" && at(e, "expr").get("node") == "Assign" && !py::truthy(at(e, "expr").get("op")) &&
            at(at(e, "expr"), "target").get("node") == "Name") {
            Opt hp = high_of(expr(at(at(e, "expr"), "value")));
            if (hp) {
                high_sets.push_back({name_of(at(at(e, "expr"), "target")), e});
                if (far_names.count(*hp)) high_vars[name_of(at(at(e, "expr"), "target"))] = *hp;
            }
        }
    }
    std::vector<X> consumed;
    auto own_halves = [&](const X& seg, const X& off) -> Opt {
        std::string s = py::strip(expr(seg));
        Opt p = high_of(s);
        if (!p) {
            auto it = high_vars.find(s);
            if (it != high_vars.end()) p = it->second;
        }
        if (!p || !far_names.count(*p)) return std::nullopt;
        X base = off;
        for (int k = 0; k < 12; k++) {
            if (in_whole(base)) {
                auto gb = now->gap_base.find(id(base));
                if (gb == now->gap_base.end()) break;
                X b = gb->second;
                base = b;
            } else if (base.get("node") == "Paren" || base.get("node") == "Cast") {
                X x = at(base, "x");
                base = x;
            } else if (base.get("node") == "Binary" && (base.get("op") == "+" || base.get("op") == "-")) {
                X l = at(base, "left");
                base = l;
            } else
                break;
        }
        if (base.get("node") == "Name" && shape(base) == "identifier" && name_of(base) == *p) {
            if (high_vars.count(s) && seg.get("node") == "Name") consumed.push_back(seg);
            return p;
        }
        return std::nullopt;
    };
    const auto place_of = [](const X& off) { return pointer_cast(off) ? written(at(off, "x"), &off) : expr(off); };
    for (auto& np : nodes) {
        const X& e = np.e;
        auto parts = mk_fp(e);
        if (!parts || in_whole(e)) continue;
        X seg = parts->first, off = parts->second;
        const size_t before = consumed.size();
        Opt hp = own_halves(seg, off);
        // (a place whose way from the pointer is not followed to its end is written below, with the segment and the offset the tree has)
        if (hp && !kept_far(place_of(off), *hp)) {
            consumed.resize(before);
            hp = std::nullopt;
        }
        if (hp) {
            Opt pc = pointer_cast(off);
            if (!pc) pc = pointer_cast(leftmost(off));
            std::string target = pc && !pc->empty() ? *pc : "uint1";
            std::string h = *hp;
            rewrite(e, [seg, off, h, target, place_of](const X&) {
                const std::string to = target == "void" || target == "code" ? std::string("uint1") : target, place = place_of(off);
                const Opt whole = kept_far(place, h);   // (none: another pass has rewritten the place since)
                return "((" + to + " __far *)" + (whole ? "(" + *whole + ")" : "MK_FP(" + segment_text(seg) + ", " + place + ")") + ")";
            }, true);
            continue;
        }
        auto ft = far_target(off);
        std::string target = ft.first;
        X offset = ft.second;
        const X& up = np.p;
        if (!up.is_none() && unary(up, "*")) {
            const X& call = parent_of(parent, up);
            if (!call.is_none() && call.get("node") == "Call" && same(call.get("target"), up)) target = "code";
        }
        // (a far pointer to nothing in particular passed as an argument -- the two words of a Windows function's parameter, decompile/calls16:
        // the function's prototype takes it as it is, without a cast to bytes)
        const bool bare = target == "uint1" && !up.is_none() && up.get("node") == "Call" && !same(up.get("target"), e) &&
                          type_text(e.get("type")) == "void *" && !pointer_cast(off) && !pointer_cast(leftmost(off));
        rewrite(e, [seg, offset, target, off, bare](const X&) {
            std::string s = segment_text(seg);             // (left to right, as the Python's % tuple)
            std::string o = written(offset, same(offset, off) ? nullptr : &off);
            if (bare) return "MK_FP(" + s + ", " + o + ")";
            return "((" + pops(target + " __far *") + ")MK_FP(" + s + ", " + o + "))";
        }, true);
    }
    IdSet merged;
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Call" || in_whole(e) || dict_or_empty(e.get("target")).get("node") != "Name") continue;
        X up = parent_of(parent, e);
        bool inside = false;
        while (!up.is_none()) {
            if (merged.count(id(up))) {
                inside = true;
                break;
            }
            X q = parent_of(parent, up);
            up = q;
        }
        std::vector<X> args = stmts(e.get("args"));
        if (inside || args.size() < 2) continue;
        // (one that takes its arguments in registers has each word in one: a far pointer is no argument of its own there -- NETDI's sub_42_05C0)
        if (now->f.register_callees.count(name_of(at(e, "target")))) continue;
        std::vector<std::pair<X, Opt>> nw;
        size_t k = 0;
        bool changed = false;
        while (k < args.size()) {
            re::Match lo;
            if (k + 1 < args.size()) lo = LOW.fullmatch(expr(args[k]));
            std::string hi_text = lo ? py::strip(expr(args[k + 1])) : std::string();
            Opt hp;
            if (lo) {
                hp = high_of(hi_text);
                if (!hp) {
                    auto it = high_vars.find(hi_text);
                    if (it != high_vars.end()) hp = it->second;
                }
            }
            if (lo && far_names.count(lo.group(1)) && hp && *hp == lo.group(1)) {
                nw.push_back({X(), std::string(k ? " " : "") + lo.group(1)});
                if (high_vars.count(hi_text) && args[k + 1].get("node") == "Name") consumed.push_back(args[k + 1]);
                k += 2;
                changed = true;
            } else {
                nw.push_back({args[k], std::nullopt});
                k += 1;
            }
        }
        if (changed) {
            merged.insert(id(e));
            rewrite(e, [nw](const X& c) {
                Strs parts;
                for (auto& at_ : nw) parts.push_back(at_.first.is_none() ? *at_.second : expr(at_.first));
                return x_callee_of(name_of(at(c, "target")), parts.size()) + "(" + py::join(",", parts) + ")";
            });
        }
    }
    std::map<std::string, int> uses;
    for (auto& np : nodes)
        if (at(np.e, "node") == "Name") uses[name_of(np.e)] += 1;
    for (auto& x : consumed) uses[name_of(x)] -= 1;
    std::map<std::string, X> locd;
    for (auto& nt : locs) locd[nt.first] = nt.second;
    for (auto& hv : high_vars) {
        const std::string& v = hv.first;
        if ((uses.count(v) ? uses[v] : 0) == 1 && locd.count(v)) {
            for (auto& ns : high_sets)
                if (ns.first == v) now->gone.insert(id(ns.second));
            const X t = locd[v];
            if (!t.is_none() && W.fullmatch(type_text(t))) now->drop.insert(v);
        }
    }
}

Opt first_name(const X& e0) {
    static const re::Regex R("([A-Za-z_]\\w*)\\b");
    X e = e0;
    while (true) {
        auto it = now->whole.find(id(e));
        if (it != now->whole.end()) {
            re::Match m = R.match(it->second(e));
            return m ? Opt(m.group(1)) : std::nullopt;
        }
        std::string n = node_kind(e);
        if (n == "Name") return mark(e) != "_ss" ? Opt(name_of(e)) : std::nullopt;
        const char* first = n == "Binary" ? "left" : n == "Assign" ? "target" : n == "Call" ? "target" : n == "Index" ? "arr" : n == "Select" ? "obj" : nullptr;
        if (n == "Unary" && py::truthy(e.get("postfix"))) first = "x";
        if (!first || !py::truthy(e.get(first))) return std::nullopt;
        X child = e.at(first);
        if (n == "Select" && arrow(e)) {
            X x = at(child, "x");
            child = x;
        }
        if (bracket(token(e), child, 0)) return std::nullopt;
        e = child;
    }
}

bool ends_with_semicolon(const X& e, const ParentMap& parent) {
    const X& p = parent_of(parent, e);
    if (!p.is_none() && p.get("node") == "ExprStmt") {
        const X& pp = parent_of(parent, p);
        if (!pp.is_none() && pp.get("node") == "For") {
            for (auto& x : stmts(pp.get("update")))
                if (same(x, p)) return false;
        }
        return true;
    }
    if (!p.is_none() && p.get("node") == "For")
        for (auto& x : stmts(p.get("init")))
            if (same(x, e)) return true;
    return false;
}

void p_far_casts(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex NEAR("(?:(?!__far)[\\w ])+?\\s*(?:(?:__far\\s*)?\\*\\s*)*\\*\\s*");   // (the last star near. `*(int **)a1` with a1 far too: SYSDETMG 2:830A read it through DS)
    static const re::Regex RAM("[a-z]+Ram([0-9a-f]{4})[0-9a-f]{4}");
    // (only the last star is the pointer's own: `int2 __far * *` is made `int2 __far * __far *`)
    const auto make_far = [](const X& e) {
        const std::string ty = cast_type(e);
        const std::size_t last = ty.rfind('*');
        if (ty.find('*') == last) {
            now->marks[id(e)] = "_far";
            return;
        }
        const std::string t = py::strip(ty.substr(0, last)) + " __far *";
        rewrite(e, [t](const X& c) { return "(" + pops(t) + ")" + written(at(c, "x"), &c); });
    };
    // A far pointer read through, or handed to a function, as another far pointer, from a local declared as the four bytes it is: NETDI's 47:00D6 passed
    // `(xunknown1 *)xStack_208`, whose segment the near cast took off, and SYSDETMG's 2:33C8 read `*(int2 * *)xStack_10` through DS. So is a global's
    // address (NETDI's 14:0000, `sub_14_00CE(.., (xunknown1 *)&iRam11c01506)`: two bytes pushed for four).
    std::set<std::string> own;
    for (auto& v : now->locals) own.insert(loc_name(v));
    for (auto& nt : params_of(now->doc)) own.insert(nt.first);
    for (auto& np : nodes) {
        const X &e = np.e, &p = np.p;
        if (at(e, "node") != "Cast" || p.is_none() || in_whole(e) || !mark(e).empty()) continue;
        const X x = at(e, "x");
        // (a number of four bytes made a pointer: SETUPX's 35:0000 stores FFFF:FFFF for "none", and `(int2 *)0xffffffff` was 0000:FFFF)
        if (x.get("node") == "Lit" && x.get("value").is_int() && x.get("value").as_int() > 0xFFFF && x.get("value").as_int() <= 0xFFFFFFFFll && is_far(e.get("type")) && NEAR.fullmatch(cast_type(e))) {
            make_far(e);
            continue;
        }
        // (a field through a far pointer: its address is far. SETUPX's 35:1712 keeps `(s *)&param_1[1].f_8` in four bytes, and the segment was gone)
        static const re::Regex FIELD_OF("&(\\w+)(?:\\[\\w+\\])?(?:\\.|->)\\w+");
        if (x.get("node") == "Unary" && x.get("op") == "&" && at(p, "node") == "Assign" && same(at(p, "value"), e) && is_far(e.get("type")) && NEAR.fullmatch(cast_type(e))) {
            const re::Match field = FIELD_OF.fullmatch(expr(x));
            if (field && now->far.count(field.group(1))) {
                make_far(e);
                continue;
            }
        }
        const bool global = x.get("node") == "Unary" && x.get("op") == "&" && !in_whole(x) && at(x, "x").get("node") == "Name" && !field_sym(at(x, "x")) && !own.count(name_of(at(x, "x")));
        const bool read = at(p, "node") == "Unary" && at(p, "op") == "*" && !py::truthy(p.get("postfix"));
        // (a far pointer kept in memory as four bytes and read through, or handed to a function, `*(int4 *)*(xunknown4 *)(param_4 + 0x16)`: DDEML's
        // DdeEnableCallback read it through DS)
        const X held = x.get("type");
        const std::string kind = held.is_dict() ? py::str_of(held.get("kind")) : std::string();
        const bool four = is_far(held) || kind == "i32" || kind == "u32" || (kind == "class" && py::endswith(py::str_of(held.get("name")), "4"));
        // (or as a structure's field, whose own type may say near: a cast changes no width, so what is made a far pointer is four bytes)
        const bool field = x.get("node") == "Select" ? four || kind == "ptr" : x.get("node") == "Unary" && x.get("op") == "*" && !py::truthy(x.get("postfix")) && four;
        if (x.get("node") != "Name" && !field && !(global && at(p, "node") == "Call")) continue;
        // (or compared with a far pointer: COMMCTRL's 6:30B6 and 6:2106, `a5 == (void *)a7->f_e`, where the near cast took the segment off)
        const bool equals = field && at(p, "node") == "Binary" && (at(p, "op") == "==" || at(p, "op") == "!=");
        const X beside = equals ? (same(at(p, "left"), e) ? at(p, "right") : at(p, "left")) : X();
        if (equals && beside.get("node") == "Name" && now->far.count(name_of(beside)) != 0 && NEAR.fullmatch(cast_type(e))) {
            make_far(e);
            continue;
        }
        if ((!read && (at(p, "node") != "Call" || same(at(p, "target"), e))) || !is_far(e.get("type")) || !(field || is_far(at(e, "x").get("type")))) continue;
        if (!NEAR.fullmatch(cast_type(e))) continue;
        // (a global of the data segment is a number to the compiler, `(*(int2 *)0x1506)`, and a near number made far has segment 0)
        const re::Match place = global ? RAM.fullmatch(name_of(at(x, "x"))) : re::Match();
        const auto value = [&](const std::string& key) { const auto v = now->f.segment_values.find(key); return v != now->f.segment_values.end() && v->second == "codebreaker_ds()"; };
        if (place && (value("0x" + place.group(1)) || value("0x" + place.group(1) + ":"))) {
            const std::string t = pops(py::strip(cast_type(e).substr(0, cast_type(e).rfind('*'))) + " __far *");
            rewrite(e, [t](const X& c) { return "(" + t + ")CONCAT22(codebreaker_ds(),(uint2)" + written(at(c, "x"), &c) + ")"; });
        } else make_far(e);
    }
    const auto four_bytes = [](const X& t) {
        const std::string kind = t.is_dict() ? py::str_of(t.get("kind")) : std::string();
        return kind == "i32" || kind == "u32" || (kind == "class" && py::endswith(py::str_of(t.get("name")), "4"));
    };
    // A number of four bytes added to a far pointer goes into its segment too, as the original adds it (SETUPX's heap, 33:1C02: `add ax, [bp+6] / adc dx,
    // [bp+8]`); the compiler adds to the offset alone. Of a pointer to bytes, whose sum is the number's own.
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Binary" || e.get("op") != "+" || in_whole(e)) continue;
        const X to = at(e, "left").get("type").get("kind") == "ptr" ? at(e, "left").get("type").get("to") : X();
        if (!to.is_dict() || at(e, "right").get("node") == "Lit" || !four_bytes(at(e, "right").get("type"))) continue;
        const std::string of = type_text(to);
        if (of != "uint1" && of != "int1" && of != "xunknown1" && of != "char") continue;
        rewrite(e, [of](const X& c) { return "((" + of + " __far *)((int4)(" + written(at(c, "left"), &c) + ") + " + written(at(c, "right"), &c) + "))"; });
    }
    auto params = params_of(now->doc);
    for (auto& v : now->locals)
        if (!now->drop.count(loc_name(v))) params.push_back({loc_name(v), v.get("type")});
    std::set<std::string> names = far_decl_names(params);
    if (names.empty()) return;
    ParentMap parent = parents(nodes);
    // The address of a field of a far pointer's record, kept in four bytes, is a far one: `xStack_c = (rec *)&param_1[1].f_8` had DS for its segment (35:1712).
    for (auto& np : nodes) {
        const X &e = np.e, &p = np.p;
        if (at(e, "node") != "Cast" || in_whole(e) || !mark(e).empty() || at(p, "node") != "Assign" || py::truthy(p.get("op")) || !same(at(p, "value"), e)) continue;
        if (!four_bytes(at(p, "target").get("type")) || !NEAR.fullmatch(type_text(e.get("type")))) continue;
        X of = at(e, "x");
        if (of.get("node") != "Unary" || of.get("op") != "&" || py::truthy(of.get("postfix"))) continue;
        of = X(at(of, "x"));
        while (of.get("node") == "Select" || of.get("node") == "Index" || of.get("node") == "Paren" || (of.get("node") == "Unary" && of.get("op") == "*" && !py::truthy(of.get("postfix")))) of = X(at(of, of.get("node") == "Select" ? "obj" : of.get("node") == "Index" ? "arr" : "x"));
        if (of.get("node") == "Name" && !field_sym(of) && names.count(name_of(of)) != 0) make_far(e);
    }
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Cast" || in_whole(e) || !mark(e).empty()) continue;
        // (bytes on from one, its offset a number: `*(int2 *)((int2)puVar4 + 2)`, the second word of an entry in a table of the frame, was read through DS --
        // SYSDETMG's 5:D0DC)
        if (at(np.p, "node") == "Unary" && at(np.p, "op") == "*" && !py::truthy(np.p.get("postfix")) && NEAR.fullmatch(cast_type(e))) {
            const auto inside = [](X x) {
                while (x.get("node") == "Paren") {
                    const X next = at(x, "x");
                    x = next;
                }
                return x;
            };
            const X sum = inside(at(e, "x"));
            const X number = sum.get("node") == "Binary" && (sum.get("op") == "+" || sum.get("op") == "-") && !in_whole(sum) ? inside(at(sum, "left")) : X();
            // (or on from the pointer itself: `*(int2 *)(puVar8 + 0x16)`, its 4:C0F8)
            if (number.get("node") == "Name" && !in_whole(number) && !field_sym(number) && names.count(name_of(number)) && at(sum, "right").get("type").get("kind") != "ptr") {
                make_far(e);
                continue;
            }
            const X base = number.get("node") == "Cast" && !in_whole(number) ? inside(at(number, "x")) : X();
            const std::string as = base.get("node") == "Name" ? cast_type(number) : std::string();
            if ((as == "int2" || as == "uint2") && !field_sym(base) && names.count(name_of(base))) {
                const std::string t = pops(py::strip(cast_type(e).substr(0, cast_type(e).rfind('*'))) + " __far *"), op = " " + py::str_of(sum.get("op")) + " ";
                const X from = base, by = at(sum, "right");
                rewrite(e, [t, op, from, by](const X& c) { return "(" + t + ")((uint1 __far *)" + written(from, &c) + op + written(by, &c) + ")"; });
                continue;
            }
        }
        if (NEAR.fullmatch(type_text(e.get("type"))) && !bracket(token(e), at(e, "x"), 1)) {
            Opt fn = first_name(at(e, "x"));
            if (!fn || !names.count(*fn)) continue;
            const std::string ty = cast_type(e);
            // (beside a near pointer it is the offset that is compared: made far, the near one has DS for its segment and the two are never equal -- SETUPX's
            // 2:5CCE, `p = s; while (*p == ' ') p++; if (p != s) lstrcpy(s, p);`)
            static const std::set<std::string> COMPARES = {"==", "!=", "<", ">", "<=", ">="};
            const X above = parent_of(parent, e);
            if (!above.is_none() && above.get("node") == "Binary" && COMPARES.count(py::str_of(above.get("op")))) {
                const X other = id(at(above, "left")) == id(e) ? at(above, "right") : at(above, "left");
                const X ot = other.get("node") == "Name" ? other.get("type") : X();
                // (or a number's: SETUPX's 32:0598 asks whether its pointer is FFFF:FFFF a word at a time, `(int2 *)param_1 != (int2 *)0xffff`)
                const bool number = other.get("node") == "Cast" && !in_whole(other) && at(other, "x").get("node") == "Lit" && other.get("type").get("kind") == "ptr" &&
                                    !is_far(other.get("type")) && !is_far(e.get("type"));
                // (... or a word made a pointer: SYSDETMG's 2:5D1E, `(void *)a5 == (void *)*(int2 *)0x13a4`, each half beside its global)
                const X made = other.get("node") == "Cast" && !in_whole(other) && other.get("type").get("kind") == "ptr" && !is_far(other.get("type")) ? at(other, "x").get("type") : X();
                const std::string made_kind = made.is_dict() ? py::str_of(made.get("kind")) : std::string();
                const bool word = made_kind == "i16" || made_kind == "u16" || (made_kind == "class" && py::endswith(py::str_of(made.get("name")), "2"));
                if (number || word || (py::truthy(ot) && ot.get("kind") == "ptr" && !names.count(name_of(other)) && !field_sym(other))) {
                    rewrite(e, [ty](const X& c) { return "(" + pops(ty) + ")(int2)" + written(at(c, "x"), &c); });
                    continue;
                }
            }
            make_far(e);
        }
    }
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") == "Call" && !in_whole(e) && name_of(dict_or_empty(e.get("target"))) == "CONCAT22" &&
            (py::truthy(e.get("args")) ? e.get("args").size() : 0) == 2) {
            std::string hi = expr(e.get("args")[0]), lo = expr(e.get("args")[1]);
            for (auto& p : names) {
                std::string q = re::escape(p);
                std::string high =
                    "(?:\\(\\s*\\*\\s*\\(\\s*u?int2\\s*(?:__far\\s*)?\\*\\s*\\)\\s*\\(\\s*\\(\\s*char\\s*(?:__far\\s*)?\\*\\s*\\)\\s*&\\s*" + q +
                    "\\s*\\+\\s*2\\s*\\)\\s*\\)|\\(\\s*u?int2\\s*\\)\\s*\\(\\s*\\(\\s*uint4\\s*\\)\\s*" + q + "\\s*>>\\s*0x10\\s*\\)|" + q +
                    "\\._2_2_)";
                if (re::rx("\\s*" + high + "\\s*").fullmatch(hi) &&
                    re::rx("\\s*(?:\\(\\s*void\\s*__far\\s*\\*\\s*\\)\\s*)?" + q + "\\s*").fullmatch(lo)) {
                    std::string pp = p;
                    rewrite(e, [pp](const X&) { return "(int4)" + pp; });
                    break;
                }
            }
        }
        if (at(e, "node") == "Assign" && !py::truthy(e.get("op")) && !in_whole(e) && ends_with_semicolon(e, parent)) {
            std::string target = expr(at(e, "target")), value = expr(at(e, "value"));
            for (auto& p : names) {
                std::string q = re::escape(p);
                std::string low = "\\(\\s*\\*\\s*\\(\\s*u?int2\\s*(?:__far\\s*)?\\*\\s*\\)\\s*\\(\\s*\\(\\s*char\\s*(?:__far\\s*)?\\*\\s*\\)\\s*&\\s*" +
                                  q + "\\s*\\+\\s*0\\s*\\)\\s*\\)";
                re::Match off = re::rx("\\(\\s*void\\s*(?:__far\\s*)?\\*\\s*\\)\\s*\\(\\s*\\(\\s*u?int2\\s*\\)\\s*(?:\\(\\s*void\\s*__far\\s*\\*\\s*\\)\\s*)?" +
                                       q + "\\s*([+-])\\s*(0x[0-9a-fA-F]+|\\d+)\\s*\\)")
                                   .fullmatch(value);
                if (off && re::rx(low).fullmatch(target)) {
                    std::string pp = p, o1 = off.group(1), o2 = off.group(2);
                    rewrite(e, [pp, o1, o2](const X&) { return pp + " = (uint1 __far *)" + pp + " " + o1 + " " + o2; });
                    break;
                }
            }
        }
    }
}

void p_stack_arguments(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex IN("in_stack_([0-9a-f]{8})"), PIECE("_?([a-z]+)Stack([0-9a-f]{4})"), ARGUMENT("[a-z]+Stack([0-9a-f]{4})");
    std::map<std::string, std::pair<std::string, int64_t>> places;
    for (auto& v : now->locals) {
        std::string n = loc_name(v);
        re::Match m = IN.fullmatch(n);
        if (m && !now->drop.count(n) && py::int_parse(m.group(1), 16) < 0x10000 && type_stack(v.get("type")).mods.empty() &&
            !places.count(n)) {
            places[n] = {type_text(v.get("type")), py::int_parse(m.group(1), 16)};
            now->drop.insert(n);
        }
        // (`iStack0008`: a word of an argument the function reads by halves -- NETDI's 16:03FC tests a far pointer's two words, and has it whole besides)
        re::Match a = m ? re::Match() : ARGUMENT.fullmatch(n);
        if (a && now->sixteen && !now->drop.count(n) && !places.count(n) && type_stack(v.get("type")).mods.empty() && !type_text(v.get("type")).ends_with("]")) {
            places[n] = {type_text(v.get("type")), py::int_parse(a.group(1), 16)};
            now->drop.insert(n);
        }
    }
    std::set<std::string> declared;
    for (auto& v : now->locals) {
        declared.insert(sym_name_of(v).value_or("\x01None"));
    }
    for (auto& d : now->drop) declared.erase(d);
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Name" || field_sym(e)) continue;
        std::string n = name_of(e);
        auto pl = places.find(n);
        if (pl != places.end()) {
            auto p = pl->second;
            rewrite(e, [p](const X&) { return "codebreaker_stack(" + p.first + ", 0x" + pyx(p.second) + ")"; });
            continue;
        }
        re::Match m = PIECE.fullmatch(n);
        if (m && !declared.count(n)) {
            // (`_pxStack0006`: the far pointer whole, not its offset -- NETDI's 16:03FC writes through it)
            if (now->sixteen && n[0] == '_' && py::truthy(e.get("type")) && e.get("type").get("kind") == "ptr" && py::truthy(e.get("type").get("to"))) {
                const std::string whole = type_text(e.get("type").get("to")) + " __far *";
                const int64_t place = py::int_parse(m.group(2), 16);
                rewrite(e, [whole, place](const X&) { return "codebreaker_stack(" + whole + ", 0x" + pyx(place) + ")"; });
                continue;
            }
            char c = m.group(1)[0];
            std::string ty = c == 'u' ? "uint2" : c == 'i' ? "int2" : c == 'c' ? "char" : c == 'b' ? "uint1" : c == 'x' ? "xunknown2" : "uint2";
            int64_t o = py::int_parse(m.group(2), 16);
            rewrite(e, [ty, o](const X&) { return "codebreaker_stack(" + ty + ", 0x" + pyx(o) + ")"; });
        }
    }
}

// The ones that hold pointers, near or far, as the passes since have declared them: `int2 __far *in_stack_0000000a` is codebreaker_stack(int2 __far *, 0xa)
// (NETDI's 50:03F2 stores through it, and 45:0382 reads a record through the near one at 4).
static void p_stack_pointer_arguments(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex IN("(?:in_stack_0000|[a-z]+Stack)([0-9a-f]{4})"), POINTER("([\\w ]+?(?: __far)? \\*(?: ?\\*)*)");
    if (!now->sixteen) return;
    std::set<std::string> moved;
    for (auto& v : now->locals) {
        const std::string n = loc_name(v);
        const re::Match m = IN.fullmatch(n);
        if (!m || now->drop.count(n) || now->ren.count(n)) continue;
        const std::string d = decl_now(v);
        if (d.size() <= n.size() || !d.ends_with(n)) continue;
        const std::string type = py::strip(d.substr(0, d.size() - n.size()));
        if (!POINTER.fullmatch(type)) continue;
        const int64_t place = py::int_parse(m.group(1), 16);
        now->ren[n] = [type, place]() { return "codebreaker_stack(" + type + ", 0x" + pyx(place) + ")"; };
        now->drop.insert(n);
        moved.insert(n);
    }
    if (moved.empty()) return;
    now->mut++;
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") == "Name" && !field_sym(e) && !in_whole(e) && moved.count(name_of(e))) rewrite(e, [n = name_of(e)](const X&) { return local_text(n); });
    }
}

X leading_cast_now(const X& e0) {
    X e = e0;
    while (true) {
        if (in_whole(e)) return X();
        std::string n = node_kind(e);
        if (n == "Cast") return e;
        const char* first = n == "Binary" ? "left" : n == "Assign" ? "target" : n == "Cond" ? "cond" : n == "Call" ? "target"
                          : n == "Index" ? "arr" : n == "Select" ? "obj" : nullptr;
        if (n == "Unary" && py::truthy(e.get("postfix"))) first = "x";
        if (!first || !py::truthy(e.get(first))) return X();
        X child = e.at(first);
        if (n == "Select" && arrow(e)) {
            X x = at(child, "x");
            child = x;
        }
        if (bracket(token(e), child, 0)) return X();
        e = child;
    }
}

bool name_is(const X& e, const std::string& n) {
    // _name(e) == n, without making the name (the passes ask it of every node, for every local)
    const X sym = e.get("sym");
    if (py::truthy(sym)) {
        const X s = sym.get("name");
        if (py::truthy(s)) return s.is_str() ? s.view() == n : py::str_of(s) == n;
    }
    const X n2 = e.get("name");
    if (py::truthy(n2)) return n2.is_str() ? n2.view() == n : py::str_of(n2) == n;
    return n == "?";
}

bool bare_name(const X& e, const Opt& name = std::nullopt) {
    // (the name first: it rules out nearly every node, and every test here is free of side effects)
    return e.get("node") == "Name" && (!name || name_is(e, *name)) && !field_sym(e) && !in_whole(e) && mark(e) != "_ss";
}

// What is read or stored through a dereference, by its own type or, for a store's place, by the value's ("" where neither says).
std::string far_pointee(const X& star, const ParentMap& parent) {
    const auto known = [](const X& type) {
        const std::string text = py::truthy(type) ? py::strip(type_text(type)) : std::string();
        return SIZEOF.count(text) ? text : std::string();
    };
    if (const std::string own = known(star.get("type")); !own.empty()) return own;
    X inner = star;
    const X* user = &parent_of(parent, star);
    while (!user->is_none() && user->get("node") == "Paren") {
        inner = *user;
        user = &parent_of(parent, inner);
    }
    if (user->is_none() || user->get("node") != "Assign" || py::truthy(user->get("op")) || !same(at(*user, "target"), inner)) return {};
    return known(strip_paren(at(*user, "value")).get("type"));
}

void p_far_locals(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex SETR("([\\w ]+?) \\*"), PTRDECL("([\\w ]+?) \\*(\\w+)"), LINE("([\\w ]+?[\\w ]*\\*+)\\s*(\\w+)");
    IdSet seen = seen_now();
    ParentMap parent = parents(nodes);
    Nodes shown;
    for (auto& np : nodes)
        if (seen.count(id(np.e))) shown.push_back(np);
    // (where each name is written among the nodes shown, in order: the loops below ask it of every local)
    std::unordered_map<std::string, std::vector<size_t>> by_name;
    for (size_t k = 0; k < shown.size(); k++)
        if (shown[k].e.get("node") == "Name") by_name[name_of(shown[k].e)].push_back(k);
    static const std::vector<size_t> none_shown;
    auto named = [&](const std::string& n) -> const std::vector<size_t>& {
        auto it = by_name.find(n);
        return it == by_name.end() ? none_shown : it->second;
    };
    auto& decls = now->decls;
    std::vector<X> locs = live_locals();
    auto decl_text = [&](const X& v) -> Opt {
        std::string n = loc_name(v);
        auto it = decls.find(n);
        if (it != decls.end()) return it->second;
        if (segment_register(n, v.get("type"))) return std::nullopt;
        return type_text(v.get("type"), n, now->far.count(n) != 0);
    };
    auto sets_of = [&](const std::string& name, bool concat) {
        std::vector<std::pair<X, std::string>> out;
        for (auto& np : shown) {
            const X& e = np.e;
            if (at(e, "node") != "Assign" || py::truthy(e.get("op")) || in_whole(e) || !bare_name(at(e, "target"), name)) continue;
            X c = leading_cast_now(at(e, "value"));
            re::Match m;
            if (!c.is_none()) m = SETR.fullmatch(cast_type(c));
            X v = m ? at(c, "x") : X();
            if (!v.is_none() && (!concat || (v.get("node") == "Call" && !in_whole(v) && bare_name(dict_or_empty(v.get("target")), std::string("CONCAT22")))))
                out.push_back({c, m.group(1)});
        }
        return out;
    };
    auto far_casts = [&](const std::vector<std::pair<X, std::string>>& found) {
        for (auto& ct : found) {
            std::string mk = mark(ct.first);
            if (mk == "_far" || mk == "_ds") {
                std::string to = ct.second;
                rewrite(ct.first, [to](const X& c) { return "(" + pops(to + " __far *") + ")" + written(at(c, "x"), &c); });
            } else
                now->marks[id(ct.first)] = "_far";
        }
    };
    for (auto& v : locs) {
        std::string n = loc_name(v);
        Opt d = decl_text(v);
        bool wide = false;
        for (const char* w : {"xunknown4", "uint4", "int4", "undefined4"})
            if (d && *d == std::string(w) + " " + n) wide = true;
        if (!wide) continue;
        bool through = false, fields = false;
        for (size_t k : named(n)) {
            const X& e = shown[k].e;
            if (!bare_name(e, n) || !unary_parent(e, parent, "*")) continue;
            if (arrow_of(parent_of(parent, e), parent)) fields = true;
            else {
                through = true;
                break;
            }
        }
        if (!through && !fields) continue;
        auto found = sets_of(n, false);
        // (a structure's fields, `xStack_12->f_0`, where a cast says which one: SYSDETMG's 2:31B8 keeps the far address of its list's head in four bytes)
        if (!through && found.empty()) continue;
        // (no cast says what it points to: the widest that is read or stored through it does. COMMCTRL's 6:2404 stores a new item's parent, four bytes,
        // `*xStack_a = xStack_e`, and through a pointer to bytes three of the four were left as they were)
        std::string to = found.empty() ? std::string("xunknown1") : found[0].second;
        if (found.empty()) {
            for (size_t k : named(n)) {
                const X& e = shown[k].e;
                if (!bare_name(e, n) || !unary_parent(e, parent, "*")) continue;
                const X& star = parent_of(parent, e);
                if (arrow_of(star, parent)) continue;
                const std::string through_it = far_pointee(star, parent);
                if (!through_it.empty() && SIZEOF.at(through_it) > SIZEOF.at(to)) to = through_it;
            }
        }
        decls[n] = to + " __far *" + n;
        far_casts(found);
    }
    std::set<std::string> declared;
    for (auto& v : locs) declared.insert(loc_name(v));
    for (auto& v : locs) {
        std::string n = loc_name(v);
        Opt d = decl_text(v);
        re::Match m = PTRDECL.fullmatch(d ? *d : std::string());
        std::string whole = "_" + n;
        if (!m || m.group(2) != n || declared.count(whole)) continue;
        bool any = false;
        for (size_t k : named(whole))
            if (bare_name(shown[k].e, whole)) {
                any = true;
                break;
            }
        if (!any) continue;
        std::string to = m.group(1);
        bool assigned = false;
        for (size_t k : named(n)) {
            const X& e = shown[k].e;
            const X& p = shown[k].p;
            if (bare_name(e, n) && !p.is_none() &&
                ((p.get("node") == "Unary" && p.get("op") == "&" && !py::truthy(p.get("postfix")) && !in_whole(p)) ||
                 (p.get("node") == "Index" && same(at(p, "arr"), e) && !in_whole(p) && unary_parent(p, parent, "&")))) {
                assigned = true;
                break;
            }
        }
        if (!assigned)
            for (auto& np : shown) {
                const X& e = np.e;
                if (at(e, "node") == "Assign" && !py::truthy(e.get("op")) && !in_whole(e) && bare_name(at(e, "target"), n)) {
                    assigned = true;
                    break;
                }
            }
        decls[n] = (assigned ? *d + ";\n  " : std::string()) + to + " __far *" + whole;
        far_casts(sets_of(whole, true));
        if (!assigned)
            for (size_t k : named(n))
                if (bare_name(shown[k].e, n))
                    rewrite(shown[k].e, [to, whole](const X&) { return "((" + pops(to + " *") + ")(uint2)(uint4)" + local_text(whole) + ")"; });
    }
    std::map<std::string, std::string> types;
    for (auto& v : locs) {
        Opt d = decl_text(v);
        for (auto& line : py::split(d ? *d : std::string(), ";\n  ")) {
            re::Match m = LINE.fullmatch(line);
            if (m) types[m.group(2)] = py::strip(m.group(1));
        }
    }
    for (auto& np : shown) {
        const X& e = np.e;
        if (at(e, "node") != "ExprStmt" || !now->lines.count(id(e))) continue;
        const X a = at(e, "expr");
        if (a.get("node") != "Assign" || py::truthy(a.get("op")) || in_whole(a)) continue;
        const X left = at(a, "target"), right = at(a, "value");
        if (bare_name(left) && bare_name(right) && types.count(name_of(left)) && types.count(name_of(right)) &&
            types[name_of(left)] != types[name_of(right)]) {
            std::string t = types[name_of(left)];
            rewrite(right, [t](const X& x) { return "(" + t + ")" + local_text(name_of(x)); });   // (it may be moved into another: NETDI's 13:0A14)
        }
    }
}

void p_callee_pops(Nodes& nodes, const std::set<std::string>&) {
    // A function's address kept in a pointer to any function: C has no conversion between functions of different types without a cast (SETUPX's 22:447C)
    if (now->sixteen)
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") != "Assign" || py::truthy(e.get("op")) || in_whole(e)) continue;
            const X target = strip_paren(at(e, "target")), value = strip_paren(at(e, "value"));
            // (a segment's first function named for the segment, `param_2 = sub_54_0000` in NETDI's 38:078A, is no function to the decompiler)
            static const re::Regex OWN("sub_\\d+_[0-9A-F]{4}");
            if (value.get("node") != "Name" || in_whole(value) ||
                (dict_or_empty(value.get("sym")).get("kind") != "function" && !(OWN.fullmatch(name_of(value)) && target.get("node") == "Name"))) continue;
            const bool far = target.get("node") == "Name" && now->far.count(name_of(target)) != 0;
            if (!py::truthy(target.get("type")) || !py::startswith(type_text(target.get("type"), "", far), "code ")) continue;
            rewrite(value, [t = type_text(target.get("type"), "", far)](const X& v) { return "(" + t + ")" + name_of(v); });
        }
    if (now->f.callee_pops) now->pops = true;
    // The module declares its own pointers to functions, `(*(code __far * *)0xb820)`, as `code` for every function: stored to, a value has that type, and called
    // through (or kept in a local), it is one whose callee removes its arguments (SETUPX's 9:0120 did not compile).
    if (now->pops) {
        std::set<std::string> own;
        for (auto& v : now->locals) own.insert(loc_name(v));
        for (auto& p : stmts(now->doc.get("params")))
            if (p.is_dict() && p.get("sym").is_dict()) own.insert(py::str_of(p.get("sym").get("name")));
        const auto pointer = [](const X& x) { return py::truthy(x.get("type")) && py::startswith(type_text(x.get("type")), "code "); };
        const auto global = [&](const X& x) { return x.get("node") == "Name" && !in_whole(x) && !field_sym(x) && !own.count(name_of(x)) && name_of(x).find("Ram") != std::string::npos && pointer(x); };
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") == "Assign" && !py::truthy(e.get("op")) && !in_whole(e)) {
                const X target = strip_paren(at(e, "target")), value = strip_paren(at(e, "value"));
                if (global(target) && value.get("node") == "Cast" && !in_whole(value) && pointer(value))
                    rewrite(value, [](const X& c) { return "(" + cast_type(c) + ")" + written(at(c, "x"), &c); });
                else if (!global(target) && global(value) && pointer(target)) rewrite(value, [](const X& x) { return "(code_callee_pops __far *)" + name_of(x); });
            } else if (at(e, "node") == "Call" && !in_whole(e) && !long_result(e)) {
                const X fn = strip_paren(dict_or_empty(e.get("target")));
                if (fn.get("node") != "Unary" || fn.get("op") != "*" || in_whole(fn) || !global(strip_paren(at(fn, "x")))) continue;
                rewrite(fn, [](const X& c) { return "(*(code_callee_pops __far *)" + name_of(strip_paren(at(c, "x"))) + ")"; });
            }
        }
    }
    // A call through a pointer whose result is four bytes (a long, a far pointer: DX:AX): `code` returns an int, and the result's upper half was
    // whatever the conversion made of AX -- SUWIN's 2:8098 keeps the handle a function from GetProcAddress gives it as a long. The pointer is taken
    // for one to a function that returns a long.
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Call" || in_whole(e)) continue;
        const bool wide = long_result(e);
        X fn = strip_paren(dict_or_empty(e.get("target")));
        if (!wide || fn.get("node") != "Unary" || fn.get("op") != "*" || py::truthy(fn.get("postfix")) || in_whole(fn)) continue;
        rewrite(fn, [](const X& c) {
            const X x = strip_paren(at(c, "x"));
            const std::string shown = x.get("node") == "Cast" && !in_whole(x) ? cast_type(x) : py::truthy(x.get("type")) ? type_text(x.get("type")) : std::string();
            const char* space = shown.find("__near") != std::string::npos ? "__near " : shown.find("__far") != std::string::npos ? "__far " : "";
            const std::string text = expr(x);
            const std::string sh = shape(x);
            const bool bare = sh == "identifier" || x.get("node") == "Cast" || x.get("node") == "Name";
            return std::string("(*(") + (now->pops ? "code4_callee_pops " : "code4 ") + space + "*)" + (bare ? text : "(" + text + ")") + ")";
        });
    }
}

std::vector<std::pair<std::string, std::pair<int, int>>> named_functions(const Nodes& nodes) {
    std::vector<std::pair<std::string, std::pair<int, int>>> out;
    auto slot = [&](const std::string& n) -> std::pair<int, int>& {
        for (auto& x : out)
            if (x.first == n) return x.second;
        out.push_back({n, {0, 0}});
        return out.back().second;
    };
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") == "Name" && !field_sym(e)) slot(name_of(e)).first += 1;
        if (at(e, "node") == "Call" && !py::truthy(e.get("args"))) {
            const X t = e.get("target");
            std::optional<std::string> name;
            if (!t.is_none() && t.get("node") == "Name") name = name_of(t);
            else if (t.is_none()) name = sym_name_of(e);
            if (name && !name->empty()) {
                auto& n = slot(*name);
                n.second += 1;
                if (t.is_none()) n.first += 1;
            }
        }
    }
    return out;
}

void p_caller_frame_slots(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex LOCAL("(?m)^\\s+([\\w ]+?\\**) ?(\\w*Stack_([0-9a-f]+));$"),
        ARR("(?m)^\\s+[\\w ]+?\\**\\s*\\w*Stack_[0-9a-f]+ \\[\\d+\\];"), CDECL16("__cdecl16(?:near|far)"),
        BPDECL("(?m)^\\s+int2 unaff_BP;$"), SLOT("\\*(?:\\(\\(\\w+ __based\\(__segname\\(\"_STACK\"\\)\\) \\*\\))?\\((\\w+) \\*\\)\\(unaff_BP \\+ -(0x[0-9a-f]+|\\d+)\\)\\)?");
    const X& doc = now->doc;
    std::vector<X> locs = live_locals();
    IdSet seen = seen_now();
    std::string region;
    if (now->locals_text) region = *now->locals_text;
    else {
        for (auto& v : locs) region += "\n  " + decl_now(v) + ";";
        if (!locs.empty()) region += "\n  ";
    }
    FrameReport report;
    for (auto& m : LOCAL.finditer(region))
        report.locals.insert_or_assign(py::int_parse(m.group(3), 16), std::pair<std::string, std::string>(m.group(1), m.group(2)));
    bool bp = region.find("unaff_BP") != std::string::npos;
    if (!bp)
        for (auto& np : nodes)
            if (seen.count(id(np.e)) && at(np.e, "node") == "Name" && name_of(np.e) == "unaff_BP") {
                bp = true;
                break;
            }
    Nodes seen_nodes;
    for (auto& np : nodes)
        if (seen.count(id(np.e))) seen_nodes.push_back(np);
    report.named = named_functions(seen_nodes);
    report.arrays = static_cast<bool>(ARR.search(region));
    report.bp = bp;
    report.region = region;
    Heading h = heading(doc);
    Strs heads = h.mods;
    heads.insert(heads.end(), h.words.begin(), h.words.end());
    struct Place {
        X e;
        std::string ty;
        int64_t less;
    };
    std::vector<Place> places;
    const ir::FnType* ft = fn_type_of(doc);
    if (!heads.empty() && CDECL16.fullmatch(heads.back()) && !py::truthy(doc.get("params")) && !(ft != nullptr && ft->variadic) &&
        BPDECL.search(region)) {
        int uses = 0;
        for (auto& np : nodes)
            if (seen.count(id(np.e)) && at(np.e, "node") == "Name" && name_of(np.e) == "unaff_BP") uses++;
        for (auto& np : nodes) {
            const X& e = np.e;
            if (seen.count(id(e)) && at(e, "node") == "Unary" && e.get("op") == "*" && !py::truthy(e.get("postfix"))) {
                re::Match m = SLOT.fullmatch(expr(e));
                if (m) places.push_back({e, m.group(1), py::int_parse(m.group(2), 0)});
            }
        }
        OrderedMap<std::int64_t, std::string> found;
        for (auto& pl : places) found.try_emplace(pl.less, pl.ty);
        bool all_sized = true;
        for (const auto& [less, type] : found) all_sized = all_sized && SIZEOF.count(type);
        if (!found.empty() && uses == (int)places.size() && all_sized) report.slots = std::move(found);
    }
    now->out.frame = frame_text(report);
    const std::map<std::int64_t, std::string>& given = now->f.frame_slots;
    if (!given.empty() && report.slots && !report.slots->empty()) {
        std::vector<std::pair<std::string, std::string>> old;
        for (const auto& [less, type] : given) {
            std::string k = pyx(less);
            old.push_back({"frame_" + k, type + " __far *frame_" + k});
        }
        now->old_style = old;
        for (auto& pl : places) {
            std::string t = pl.ty;
            int64_t k = pl.less;
            const auto g = given.find(k);
            if (g == given.end()) py::raise("KeyError", std::to_string(k));
            const bool same = g->second == t;
            rewrite(pl.e, [t, k, same](const X&) {
                if (same) return "*frame_" + pyx(k);
                return "*(" + t + " __far *)frame_" + pyx(k);
            });
        }
        if (now->locals_text) {
            static const re::Regex R("(?m)^\\s+int2 unaff_BP;\\n");
            now->locals_text = R.sub("", *now->locals_text, 1);
        } else
            now->drop.insert("unaff_BP");
    }
    const std::map<std::string, std::string>& calls = now->f.frame_calls;
    if (!calls.empty()) {
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") != "Call" || py::truthy(e.get("args")) || in_whole(e)) continue;
            const X t = e.get("target");
            std::optional<std::string> name;
            if (!t.is_none() && t.get("node") == "Name") name = name_of(t);
            else if (t.is_none()) name = sym_name_of(e);
            const auto c = name ? calls.find(*name) : calls.end();
            if (c != calls.end()) {
                std::string n = c->first, a = c->second;
                rewrite(e, [n, a](const X&) { return n + "(" + a + ")"; });
            }
        }
        now->declare_first.clear();
        for (const auto& d : now->f.frame_declare) now->declare_first.push_back(d);
    }
}

void p_selector_imports(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex BELOW("-(0x2[fF][0-9a-fA-F]{2}|0x3000)"), SV("0x[dD]0[0-9a-fA-F]{2}"), FAR("0x([dD]0[0-9a-fA-F]{2})([0-9a-fA-F]{4})"), WIDE("-0x[0-9a-fA-F]{8}");
    const std::map<std::int64_t, std::pair<std::string, std::string>>& values = now->f.selector_values;
    if (values.empty()) return;
    IdSet seen = seen_now();
    std::map<std::string, std::string>& used = now->out.selector_imports ? *now->out.selector_imports : now->out.selector_imports.emplace();
    for (auto& np : nodes) {
        const X& e = np.e;
        // (a signed argument is given it as the negative number it reads as: __F000H, 0xD001, is -0x2fff in SYSDETMG's 4:3924; the first of them, 0xD000, is
        // -0x3000: the segment NETDI's 36:03D4 hands VcpOpen)
        const bool minus = at(e, "node") == "Unary" && e.get("op") == "-" && !py::truthy(e.get("postfix")) && at(e, "x").get("node") == "Lit";
        if ((at(e, "node") != "Lit" && !minus) || !seen.count(id(e)) || in_whole(e)) continue;
        std::string spelled = minus ? "-" + lit(at(e, "x")) : lit(e);
        if (const re::Match below = BELOW.fullmatch(spelled)) spelled = std::format("0x{:x}", 0x10000 - py::int_parse(below.group(1), 16));
        // (two of them as one long: SETUPX's 2:8348 sets a far pointer to __B000H's and __0040H's words, 0xD003D001, as the number -0x2ffc2fff)
        if (WIDE.fullmatch(spelled)) spelled = std::format("0x{:08x}", 0x100000000 - py::int_parse(spelled.substr(1), 16));
        const re::Match far = FAR.fullmatch(spelled);   // (a far pointer's whole value: SYSDETMG 4:51A8 starts at __F000H:0000)
        const auto iv = far ? values.find(py::int_parse("0x" + far.group(1), 16)) : SV.fullmatch(spelled) ? values.find(py::int_parse(spelled, 16)) : values.end();
        if (iv != values.end()) {
            const auto& [imp, how] = iv->second;
            used[imp] = how;
            std::string s = std::string(how == "segment" ? "FP_SEG" : "FP_OFF") + "(&" + imp + ")";
            if (far) {
                const auto low = values.find(py::int_parse("0x" + far.group(2), 16));
                std::string offset = "0x" + far.group(2);
                if (low != values.end()) {
                    used[low->second.first] = low->second.second;
                    offset = std::string(low->second.second == "segment" ? "FP_SEG" : "FP_OFF") + "(&" + low->second.first + ")";
                }
                s = "CONCAT22(" + s + "," + offset + ")";
            }
            rewrite(e, [s](const X&) { return s; });
        }
    }
}

void p_segment_values(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex FO("(-?)0x([0-9a-f]+)"), FAR("0x([0-9a-fA-F]{4})([0-9a-fA-F]{4})");
    const std::map<std::string, std::string>& values = now->f.segment_values;
    if (values.empty()) return;
    IdSet seen = seen_now();
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Lit" || !seen.count(id(e)) || in_whole(e)) continue;
        const std::string spelled = lit(e);
        if (const auto v = values.find(spelled); v != values.end()) {
            std::string s = v->second;
            rewrite(e, [s](const X&) { return s; });
            continue;
        }
        // A far address as one number, its segment the high word: the segment's value and the offset (NETDI's 5:0000 passed 0x11a803ea, a text of
        // segment 54 -- the made-up selector itself, which is nothing's at run time). "0x11c0:" is a segment known in this shape only.
        const re::Match far = FAR.fullmatch(spelled);
        if (!far) continue;
        auto high = values.find("0x" + far.group(1));
        if (high == values.end()) high = values.find("0x" + far.group(1) + ":");
        if (high == values.end()) continue;
        const std::string s = "CONCAT22(" + high->second + ",0x" + far.group(2) + ")";
        rewrite(e, [s](const X&) { return s; });
    }
    const std::map<std::string, std::int64_t>& by_expr = now->f.segment_of;
    const std::map<std::pair<std::int64_t, std::int64_t>, std::string>& places = now->f.segment_places;
    for (auto& np : nodes) {
        const X& e = np.e;
        std::vector<X> args;
        if (at(e, "node") == "Call" && py::truthy(e.get("args")))
            for (auto& x : e.get("args").seq())
                if (seen.count(id(x))) args.push_back(x);
        for (size_t k = 0; k + 1 < args.size(); k++) {
            const X &a = args[k], &b = args[k + 1];
            const auto sg = by_expr.find(py::strip(expr(b)));
            if (sg == by_expr.end() || in_whole(a) || !(at(a, "node") == "Lit" || (at(a, "node") == "Unary" && a.get("op") == "-" && !py::truthy(a.get("postfix")))))
                continue;
            re::Match l = FO.fullmatch(py::replace(expr(a), " ", ""));
            if (!l) continue;
            int64_t v = py::int_parse(l.group(2), 16);
            if (!l.group(1).empty()) v = -v;
            const auto fn = places.find({sg->second, v & 0xFFFF});
            if (fn != places.end() && !fn->second.empty()) {
                std::string f = fn->second;
                rewrite(a, [f](const X&) { return "((uint2)(uint4)(void __far *)&" + f + ")"; });
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------- near numbers (_near_to_far's test)
std::set<std::string> wide_names() {
    static const re::Regex R("(?m)^[ \\t]*(int4|uint4|xunknown4|undefined4|float4) (\\w+)(?: \\[\\d*\\])?(?: = [^;\\n]*)?;");
    std::string text;
    if (now->locals_text) text = *now->locals_text;
    else
        for (auto& v : now->locals)
            if (!now->drop.count(loc_name(v))) text += "\n  " + decl_now(v) + ";";
    if (now->old_style)
        for (auto& nd : *now->old_style) text += "\n" + nd.second + ";";
    std::set<std::string> out;
    for (auto& m : R.finditer(text)) out.insert(m.group(2));
    return out;
}

bool near_number(const std::string& inner) {
    static const re::Regex WIDE("\\b(?:int4|uint4|xunknown4|undefined4)\\b"), ZERO("\\(\\s*0\\s*\\)");
    if (inner.find("__far") != std::string::npos || inner.find("MK_FP") != std::string::npos || inner.find("CONCAT") != std::string::npos ||
        inner.find('&') != std::string::npos || WIDE.search(inner) || ZERO.fullmatch(inner))
        return false;
    for (auto& w : wide_names())
        if (re::rx("\\b" + re::escape(w) + "\\b").search(inner)) return false;
    return true;
}

}  // namespace

// (the rest of the passes: passes2.cpp)
void p_code_segment_reads(Nodes& nodes, const std::set<std::string>& arrays);
void p_names_used(Nodes& nodes, const std::set<std::string>& arrays);
void p_heading_facts(Nodes& nodes, const std::set<std::string>& arrays);
void p_far_concat_casts(Nodes& nodes, const std::set<std::string>& arrays);
void p_buffer_fields(Nodes& nodes, const std::set<std::string>& arrays);
void p_far_reads(Nodes& nodes, const std::set<std::string>& arrays);
void p_near_to_far(Nodes& nodes, const std::set<std::string>& arrays);
void p_stack_segment_stores(Nodes& nodes, const std::set<std::string>& arrays);
void p_code_pointers(Nodes& nodes, const std::set<std::string>& arrays);
void p_compare_as_numbers(Nodes& nodes, const std::set<std::string>& arrays);
void p_stack_compares(Nodes& nodes, const std::set<std::string>& arrays);
void p_keep_frame(Nodes& nodes, const std::set<std::string>& arrays);
void p_globals_through(Nodes& nodes, const std::set<std::string>& arrays);
void p_locals_through(Nodes& nodes, const std::set<std::string>& arrays);
void p_wide_locals(Nodes& nodes, const std::set<std::string>& arrays);
void p_places_in_locals(Nodes& nodes, const std::set<std::string>& arrays);
void p_written_back(Nodes& nodes, const std::set<std::string>& arrays);
void p_struct_numbers(Nodes& nodes, const std::set<std::string>& arrays);
void p_flat_steps(Nodes& nodes, const std::set<std::string>& arrays);
void p_float_arguments(Nodes& nodes, const std::set<std::string>& arrays);
void p_float_bits(Nodes& nodes, const std::set<std::string>& arrays);
void p_same_cast(Nodes& nodes, const std::set<std::string>& arrays);
void p_fit_calls(Nodes& nodes, const std::set<std::string>& arrays);
void p_offsets_as_numbers(Nodes& nodes, const std::set<std::string>& arrays);
void p_struct_fields(Nodes& nodes, const std::set<std::string>& arrays);
void p_wide_address(Nodes& nodes, const std::set<std::string>& arrays);
void p_halves_through_address(Nodes& nodes, const std::set<std::string>& arrays);
void p_homed_arguments(Nodes& nodes, const std::set<std::string>& arrays);

// (for passes2.cpp)
bool x_unary_as_read(const X& u, const char* op, const ParentMap& parent) { return unary_as_read(u, op, parent); }
bool x_star_as_read(const X& u, const ParentMap& parent) { return star_as_read(u, parent); }
bool x_arrow_of(const X& u, const ParentMap& parent) { return arrow_of(u, parent); }
bool x_unary_parent(const X& e, const ParentMap& parent, const char* op) { return unary_parent(e, parent, op); }
bool x_bare_name(const X& e, const Opt& name) { return bare_name(e, name); }
std::string x_written(const X& e, const X* under) { return written(e, under); }
bool x_near_number(const std::string& inner) { return near_number(inner); }
std::string x_shape(const X& e) { return shape(e); }

// The callee of a call that passes `count` arguments. The function itself, called with another number than its own heading lists (the same words, a far
// pointer in one and its halves in the other), is called through a pointer: after its definition the compiler counts (SETUPX's 33:0740).
std::string x_callee_of(const std::string& name, size_t count) {
    if (!now->sixteen || !py::truthy(now->doc.get("name")) || py::str_of(now->doc.get("name")) != name || now->f.register_callees.count(name)) return name;
    const size_t own = stmts(now->doc.get("params")).size();
    if (own == 0 || own == count) return name;
    const Heading h = heading(now->doc);
    std::string words;
    for (const Strs* list : {&h.mods, &h.words})
        for (const std::string& w : *list)
            if (w != "__export" && w != "__loadds") words += w + " ";
    return "((" + h.result + " (" + words + "*)())" + name + ")";
}

// A node's text without its own rewrite, its locals still in the frame (raw_text leaves `_f.` out: that is the text brackets are settled by).
static std::string without_rewrite(const X& e) {
    now->bare.insert(id(e));
    struct Done {
        Id i;
        ~Done() { now->bare.erase(i); }
    } done{id(e)};
    return expr(e);
}

// Two bytes compared for == or != are the same bits or they are not. The decompiler's types agree, but what is written here for a byte of a wider number, a
// far read or a register after an interrupt is made up without a sign: beside a char or a number below 0 it was never equal from 80h on (SYSDETMG's 4:486A
// looks for 9Ch, FAh and ABh). So it is with two bytes where an int has four (KERNEL32's BFFAA072: `CONCAT11(cVar8,cVar1) != -0x7879`). The side with a sign
// is then taken as the other is written. Last of all, when it is settled how that is.
static void compared_bytes(Nodes& nodes) {
    const auto inner = [](X e) {
        while (e.get("node") == "Paren") e = at(e, "x");
        return e;
    };
    enum class Sign : std::uint8_t { None, Number, One, Two };   // (a number below 0 of no known type; a type of 1 byte, of 2)
    const auto sign_of = [](const X& e) {
        const X number = at(e, "node") == "Unary" && e.get("op") == "-" && !py::truthy(e.get("postfix")) ? X(at(e, "x")) : e;
        const bool is_number = at(number, "node") == "Lit";
        if (is_number && same(number, e) && !py::startswith(lit(e), "-")) return Sign::None;
        const X type = e.get("type").is_dict() ? X(e.get("type")) : X(number.get("type"));
        const std::string kind = type.is_dict() ? py::str_of(type.get("kind")) : std::string();
        if (is_number && kind.empty()) return Sign::Number;   // (one of a wider type is never equal to a byte in the original either)
        return kind == "i8" || kind == "char" ? Sign::One : kind == "i16" && !now->sixteen ? Sign::Two : Sign::None;
    };
    static const re::Regex ONE("\\(?\\*\\(+uint1 (?:__far )?\\*\\).*|int_[ABCD][HL]"), TWO("\\(?\\*\\(+uint2 \\*\\).*|CONCAT11\\(.*");
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Binary" || (at(e, "op") != "==" && at(e, "op") != "!=")) continue;
        const X left = inner(at(e, "left")), right = inner(at(e, "right"));
        const auto written = [](const X& x) {   // (as it is written before this pass: both sides may be cast here, and neither may ask for the other's new text)
            const auto before = now->whole.find(id(x));
            return before != now->whole.end() ? before->second : Rewrite();
        };
        const Rewrite of_left = written(left), of_right = written(right);
        for (const bool is_left : {true, false}) {
            const X own = is_left ? left : right, other = is_left ? right : left;
            const Rewrite kept = is_left ? of_left : of_right, others = is_left ? of_right : of_left;
            const std::string shape = py::str_of(at(other, "node"));
            const Sign sign = sign_of(own);
            const bool is_joined = shape == "Call" && at(at(other, "target"), "node") == "Name" && name_of(at(other, "target")) == "CONCAT11";
            if (sign == Sign::None || (shape != "Select" && shape != "Unary" && shape != "Name" && !is_joined)) continue;
            const bool is_compound = at(own, "node") == "Binary" || at(own, "node") == "Assign" || at(own, "node") == "Cond";
            now->whole[id(own)] = [kept, others, other, is_compound, sign](const X& x) {
                const std::string text = kept ? kept(x) : without_rewrite(x);
                const std::string beside = others ? others(other) : without_rewrite(other);
                const bool one = sign != Sign::Two && ONE.fullmatch(beside), two = sign != Sign::One && !now->sixteen && TWO.fullmatch(beside);
                if (!one && !two) return text;
                return std::string(one ? "(uint1)" : "(uint2)") + (is_compound ? "(" + text + ")" : text);
            };
            now->mut++;
        }
    }
}

void run_passes(Nodes& nodes, const std::set<std::string>& arrays) {
    using P = void (*)(Nodes&, const std::set<std::string>&);
    static const std::vector<std::pair<const char*, P>> passes{
        {"open_arguments", p_float_bits},
        {"wide_address", p_wide_address},
        {"halves_through_address", p_halves_through_address},
        {"frame_through_ss", p_frame_through_ss},
        {"pieces", p_pieces},
        {"joined_arguments", p_joined_arguments},
        {"null_is_zero", p_null_is_zero},
        {"global_pointer_steps", p_global_pointer_steps},
        {"far_arguments", p_far_arguments},
        {"one_name_for_globals", p_one_name_for_globals},
        {"selector_structs", p_selector_structs},
        {"struct_gaps", p_struct_gaps},
        {"own_segment_calls", p_own_segment_calls},
        {"interrupts", p_interrupts},
        {"far_addresses", p_far_addresses},
        {"far_casts", p_far_casts},
        {"entry_sp", p_entry_sp},
        {"stack_arguments", p_stack_arguments},
        {"far_locals", p_far_locals},
        {"far_concat_casts", p_far_concat_casts},
        {"buffer_fields", p_buffer_fields},
        {"far_reads", p_far_reads},
        {"near_to_far", p_near_to_far},
        {"stack_segment_stores", p_stack_segment_stores},
        {"callee_pops", p_callee_pops},
        {"caller_frame_slots", p_caller_frame_slots},
        {"selector_imports", p_selector_imports},
        {"segment_values", p_segment_values},
        {"code_segment_reads", p_code_segment_reads},
        {"names_used", p_names_used},
        {"heading_facts", p_heading_facts},
        {"code_pointers", p_code_pointers},
        {"compare_as_numbers", p_compare_as_numbers},
        {"stack_segment_stores", p_stack_compares},
        {"keep_frame", p_keep_frame},
        {"globals_through", p_globals_through},
        {"globals_through", p_wide_locals},
        {"globals_through", p_locals_through},
        {"globals_through", p_places_in_locals},
        {"globals_through", p_written_back},
        {"globals_through", p_struct_numbers},
        {"globals_through", p_flat_steps},
        {"globals_through", p_float_arguments},
        {"same_cast", p_same_cast},
        {"fit_calls", p_fit_calls},
        {"far_casts", p_offsets_as_numbers},
        {"struct_fields", p_struct_fields},
        {"homed_arguments", p_homed_arguments},
        {"stack_arguments", p_stack_pointer_arguments}};
    for (auto& np : passes)
        if (now->has(np.first)) np.second(nodes, arrays);
    compared_bytes(nodes);
}

}  // namespace cb::translate::ctree
