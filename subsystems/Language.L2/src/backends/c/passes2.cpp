// translate/backends/c/passes2.cpp -- backends/c.py's passes on the typed tree, continued (the L2 core library's cpasses2.cc):
// code-segment reads, the names and the heading a module is written from, the locals' layout (_Locals, _buffer_fields, the
// stack-segment stores), far reads, the 32-bit path's own and the PowerPC path's.
#include <algorithm>

#include "l2/backends/c/ctree.hpp"

namespace cb::translate::ctree {

namespace {
std::string loc_name(const X& v) { return sym_name(v); }   // (passes.cpp has its own: each file compiles on its own)

int64_t floordiv(int64_t a, int64_t b) {
    int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
    return q;
}
std::string cp_slice(const std::string& s, size_t n) {
    size_t pos = 0, k = 0;
    while (pos < s.size() && k < n) {
        py::decode_cp(s, pos);
        k++;
    }
    return s.substr(0, pos);
}
Strs all_inserted() {
    Strs out;
    for (auto* m : {&now->before, &now->after})
        for (auto& kv : m->items)
            for (auto& t : kv.second) out.push_back(t);
    return out;
}

// A new node of the writer's own (the Python's new dicts): a name, and a call of one.
X made_name(const std::string& name, ir::SymKind kind) {
    now->syms.push_back(ir::make_sym(kind, name));
    ir::Name n;
    n.sym = now->syms.back();
    return X::node(ir::make(now->arena, std::move(n)));
}
X made_call(const std::string& name) {
    ir::Call c;
    c.target = made_name(name, ir::SymKind::Local).as_node();
    return X::node(ir::make(now->arena, std::move(c)));
}

}  // namespace

// ---------------------------------------------------------------------------------------------- code-segment reads
static const re::Regex TABLE_FIELD("&(\\w+)->f_([0-9a-fA-F]+)");
// The place of a variable beside the function's own code that it only reads (`cs:[0B69Bh]` itself: SYSDETMG's 3:B740, as iRam1010b69b).
static std::optional<std::int64_t> own_code_variable(const X& e, const ParentMap& parent) {
    static const re::Regex RAM("[a-z]+Ram([0-9a-f]{4})([0-9a-f]{4})"), PLAIN("(?:x?unknown[124]|u?int[124]|undefined[124]|bool|char)");
    if (!now->f.selector || at(e, "node") != "Name" || field_sym(e) || in_whole(e)) return std::nullopt;
    const re::Match m = RAM.fullmatch(name_of(e));
    if (!m || py::int_parse(m.group(1), 16) != *now->f.selector || !PLAIN.fullmatch(py::strip(type_text(e.get("type"))))) return std::nullopt;
    const X up = parent_of(parent, e);
    if (up.is_none()) return std::nullopt;
    if (up.get("node") == "Assign" && same(up.get("target"), e)) return std::nullopt;
    if (up.get("node") == "Call" && same(up.get("target"), e)) return std::nullopt;
    if (up.get("node") == "Unary" && !(up.get("op") == "-" || up.get("op") == "~" || up.get("op") == "!")) return std::nullopt;
    if (up.get("node") == "Select" || up.get("node") == "Index") return std::nullopt;
    return py::int_parse(m.group(2), 16);
}
void p_code_segment_reads(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex CSW("\\s*(?:x?unknown2|u?int2|undefined2)\\s+__far\\s*\\*\\s*$"), CSN("(0x[0-9a-fA-F]+|\\d+)[uUlL]*"),
        CASTW("\\(*\\s*\\(([^()]*\\*\\s*)\\)");
    if (!now->f.code_places.empty()) {
        const ParentMap above = parents(nodes);
        for (const auto& [node, text] : now->f.code_places) {
            const std::string t = text;
            int64_t k = node;
            if (k < 0) k += (int64_t)nodes.size();
            if (k < 0 || k >= (int64_t)nodes.size()) py::raise("out of range", "list index out of range");
            const X e = nodes[(size_t)k].e;
            if (const re::Match m = TABLE_FIELD.fullmatch(expr(e))) {   // (its offset is the place, the pointer the number of bytes from it)
                const std::string from = "((uint2)" + m.group(1) + " + " + t + ")";
                rewrite(e, [from](const X&) { return from; });
            } else if (own_code_variable(e, above)) {
                const std::string from = "(*(" + py::strip(type_text(e.get("type"))) + " __far *)MK_FP(codebreaker_cs(), " + t + "))";
                rewrite(e, [from](const X&) { return from; });
            } else
                rewrite(e, [t](const X&) { return t; });
        }
        return;
    }
    IdSet seen = seen_now();
    std::string top;
    for (auto& s : now->top->out) top += s;
    ParentMap parent = parents(nodes);
    std::vector<std::pair<std::int64_t, std::int64_t>> variables;
    std::set<std::string> assigned;
    for (auto& np : nodes)
        if (at(np.e, "node") == "Name" && !own_code_variable(np.e, parent)) assigned.insert(name_of(np.e));
    for (size_t k = 0; k < nodes.size(); k++)
        if (const auto v = seen.count(id(nodes[k].e)) ? own_code_variable(nodes[k].e, parent) : std::nullopt; v && !assigned.count(name_of(nodes[k].e))) variables.emplace_back((std::int64_t)k, *v);
    if (variables.empty() && top.find("codebreaker_cs()") == std::string::npos) return;
    std::unordered_map<Id, int64_t> index_of;
    for (size_t k = 0; k < nodes.size(); k++) index_of[id(nodes[k].e)] = (int64_t)k;
    std::vector<X> shown;
    for (auto& np : nodes)
        if (seen.count(id(np.e))) shown.push_back(np.e);
    std::map<std::string, std::string> types;
    std::vector<std::pair<std::string, std::vector<X>>> sets;
    auto sets_of = [&](const std::string& n) -> std::vector<X>* {
        for (auto& x : sets)
            if (x.first == n) return &x.second;
        return nullptr;
    };
    auto sets_add = [&](const std::string& n, const X& v) {
        auto* s = sets_of(n);
        if (!s) {
            sets.push_back({n, {}});
            s = &sets.back().second;
        }
        s->push_back(v);
    };
    std::set<std::string> cs;
    for (auto& v : now->locals) {
        std::string n = sym_name(v);
        if (now->drop.count(n)) {   // (one kept in the frame as a place in it, by its name: SYSDETMG's 5:4476 walks its table with the pointer at [bp-2])
            types[n] = decl_now(v).find('*') != std::string::npos ? "p *" : "v";
            continue;
        }
        py::Parts pt = py::partition(decl_now(v), " = ");
        types[n] = pt.a.find('*') != std::string::npos ? "p *" : "v";
        if (py::strip(pt.b) == "codebreaker_cs()") cs.insert(n);
        else if (!pt.sep.empty()) sets_add(n, made_call(pt.b));
    }
    auto ident = [&](const X& n) -> Opt {
        if (n.get("node") != "Name" || field_sym(n)) return std::nullopt;
        std::string text = in_whole(n) || !mark(n).empty() ? expr(n) : local_text(name_of(n));
        if (!is_ident(text) && types.count(name_of(n))) return name_of(n);   // (or folded into an array of its frame: SYSDETMG's 5:41EC, `aiStack_6[1]`)
        return is_ident(text) ? Opt(text) : std::nullopt;
    };
    for (auto& e : shown)
        if (at(e, "node") == "Assign" && !py::truthy(e.get("op"))) {
            Opt t = ident(at(e, "target"));
            if (t) sets_add(*t, at(e, "value"));
        }
    auto opaque = [&](const X& n) {
        X x = n.get("node") == "Cast" && !in_whole(n) ? n.get("x") : X();
        if (x.is_none() || x.get("node") != "Unary" || py::truthy(x.get("postfix"))) return false;
        const X op = x.get("op");
        if (!(op == "*" || op == "&" || op == "-" || op == "+")) return false;
        return !x_unary_as_read(x, op.str().c_str(), parent);
    };
    auto bare = [&](const X& n0) {
        X n = n0;
        while (!n.is_none() && (n.get("node") == "Paren" || n.get("node") == "Cast") && !in_whole(n) && !opaque(n)) {
            X x = n.get("x");
            n = x;
        }
        return n;
    };
    auto is_cs = [&](const X& n0) {
        X n = bare(n0);
        if (n.is_none()) return false;
        if (py::strip(expr(n)) == "codebreaker_cs()") return true;
        Opt i = ident(n);
        return i && cs.count(*i) != 0;
    };
    auto printed = [&](const X& n) {
        for (auto& np : walk(n))
            if (seen.count(id(np.e))) return true;
        return false;
    };
    auto mk_fp = [&](const X& n0) -> std::vector<X> {
        X n = bare(n0);
        if (n.is_none() || n.get("node") != "Call") return {};
        const X args = n.get("args");
        if ((py::truthy(args) ? args.size() : 0) != 2) return {};
        const X t = n.get("target");
        std::string fn = !t.is_none() && t.get("node") == "Name" ? name_of(t) : sym_name(n);
        if (fn == "MK_FP" && printed(args[0]) && printed(args[1])) return args.seq();
        return {};
    };
    std::vector<std::pair<X, std::string>> reads;
    std::vector<X> far;
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Call") continue;
        const X t = e.get("target");
        Opt fn;
        if (!t.is_none() && t.get("node") == "Name") fn = name_of(t);
        else if (t.is_none()) {
            if (const auto sn = sym_name_of(e)) fn = *sn;
        }
        std::vector<X> args;
        if (py::truthy(e.get("args")))
            for (auto& a : e.get("args").seq())
                if (printed(a)) args.push_back(a);
        if (fn && *fn == "MK_FP" && args.size() == 2 && is_cs(args[0])) {
            X up = e;
            bool called = false;
            while (!parent_of(parent, up).is_none()) {
                X p = parent_of(parent, up);
                if (p.get("node") == "Call" && same(p.get("target"), up)) called = true;
                up = p;
            }
            reads.push_back({args[1], called ? "call" : ""});
        } else if (fn && *fn == "CONCAT22" && args.size() == 2 && is_cs(args[0])) {
            // (its two halves joined as a number, for a parameter declared one: WinHelp's data, the list of topics SYSCLASS keeps at 1:02F3)
            if (!is_cs(args[1])) far.push_back(args[1]);
        } else if (!fn || *fn != "MK_FP") {
            for (size_t k = 0; k + 1 < args.size(); k++)
                if (is_cs(args[k + 1]) && !is_cs(args[k])) far.push_back(args[k]);
        }
    }
    for (auto& sp : now->seg_ptrs)
        if (seen.count(sp.at) && is_cs(sp.sel)) far.push_back(made_name(sp.name, ir::SymKind::Local));
    // ... and one made a word at a time, in two variables a call is given side by side: `pxVar11 = (xunknown1 *)0x612c; iVar12 = unaff_CS;` before
    // `sub_3_62FC(pxVar11, iVar12, ..)` (SYSDETMG's 3:63D6)
    {
        std::set<std::pair<std::string, std::string>> beside;   // (the offset's variable, the segment's)
        for (auto& e : shown) {
            if (at(e, "node") != "Call" || !e.get("args").is_list()) continue;
            Opt last;
            for (auto& a : e.get("args").seq()) {
                if (!printed(a)) continue;
                const X n = bare(a);
                const Opt i = n.is_none() ? std::nullopt : ident(n);
                if (last && i) beside.emplace(*last, *i);
                last = i;
            }
        }
        X before;   // (the assignment of the statement above, where that is one)
        const X* list = nullptr;
        X held;
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") != "ExprStmt" || !seen.count(id(e))) continue;
            const X a = at(e, "expr");
            const bool set = a.get("node") == "Assign" && !py::truthy(a.get("op"));
            if (set && list && same(held, np.p) && is_cs(at(a, "value"))) {
                const Opt offset = ident(at(before, "target")), segment = ident(at(a, "target"));
                const X n = bare(at(before, "value"));
                if (offset && segment && !n.is_none() && n.get("node") == "Lit" && beside.count({*offset, *segment})) far.push_back(at(before, "value"));
            }
            before = set ? a : X();
            held = np.p;
            list = set ? &held : nullptr;
        }
    }
    // ... and a far pointer compared with one, a half at a time: `(int2)*p == -0x7c64 && unaff_CS == *(int2 *)((int2)p + 2)` asks whether a table's entry is the
    // text at 839C beside the code (SYSDETMG's 5:7FDA). The number and CS are compared with what the same variables hold.
    {
        const auto names_in = [&](const X& e) {
            std::set<std::string> out;
            for (auto& np : walk(e))
                if (const Opt i = np.e.get("node") == "Name" ? ident(np.e) : std::nullopt) out.insert(*i);
            return out;
        };
        std::vector<std::pair<X, X>> compared;   // (what stands on each side)
        std::set<std::string> with_cs;
        for (auto& e : shown) {
            if (at(e, "node") != "Binary" || !(e.get("op") == "==" || e.get("op") == "!=")) continue;
            for (const auto& [a, b] : {std::pair{at(e, "left"), at(e, "right")}, std::pair{at(e, "right"), at(e, "left")}}) {
                if (is_cs(a)) with_cs.merge(names_in(b));
                else compared.emplace_back(a, b);
            }
        }
        if (!with_cs.empty())
            for (const auto& [value, other] : compared) {
                const X n = bare(value);
                if (n.is_none() || !(n.get("node") == "Lit" || (n.get("node") == "Unary" && n.get("op") == "-"))) continue;
                const std::set<std::string> held = names_in(other);
                if (std::any_of(held.begin(), held.end(), [&](const std::string& name) { return with_cs.count(name) != 0; })) far.push_back(value);
            }
    }
    // ... and in two variables set apart from each other: `iVar12 = 0x2e4; .. iVar8 = unaff_CS; .. KERNEL_226(.., iVar12, iVar8, ..)` (MMSYSTEM's 3:1116, whose
    // text kept the place it had in the original). The segment's variable holds CS at that call, whatever it holds elsewhere.
    std::vector<X> apart;
    std::map<std::string, Reaching> reach;
    const auto reach_of = [&](const std::string& sym) -> const Reaching& {
        if (!reach.count(sym)) reach.emplace(sym, reaching(now->doc.get("body"), sym));
        return reach.at(sym);
    };
    const auto holds_cs = [&](const X& n) {
        const X use = bare(n);
        if (use.is_none() || use.get("node") != "Name" || !ident(use) || is_cs(use)) return false;
        const Reaching& r = reach_of(name_of(use));
        const auto defs = r.uses.find(id(use));
        if (r.escapes || defs == r.uses.end() || defs->second.empty()) return false;
        std::size_t set = 0;
        for (auto& np : nodes)
            if (at(np.e, "node") == "Assign" && !py::truthy(np.e.get("op")) && defs->second.count(id(np.e)) && is_cs(at(np.e, "value"))) ++set;
        return set == defs->second.size();
    };
    for (auto& e : shown) {
        if (at(e, "node") != "Call" || !e.get("args").is_list()) continue;
        const X t = e.get("target");
        if (!t.is_none() && t.get("node") == "Name" && name_of(t) == "MK_FP") continue;
        std::vector<X> args;
        for (auto& a : e.get("args").seq())
            if (printed(a)) args.push_back(a);
        for (std::size_t k = 0; k + 1 < args.size(); ++k)
            if (!is_cs(args[k]) && holds_cs(args[k + 1]) && !holds_cs(args[k])) apart.push_back(args[k]);
    }
    if (reads.empty() && far.empty() && variables.empty() && apart.empty()) return;
    CodeReads out;
    auto place = [&](std::int64_t k, std::int64_t v) {   // (a dict: the first place, the last value)
        for (auto& kv : out.places)
            if (kv.first == k) {
                kv.second = v;
                return;
            }
        out.places.emplace_back(k, v);
    };
    std::set<std::string> visited;
    auto type_of = [&](const std::string& n, const char* dflt) {
        auto it = types.find(n);
        return it == types.end() ? std::string(dflt) : it->second;
    };
    auto pointer = [&](const X& n) {
        Opt i = ident(n);
        return type_of(i ? *i : std::string(), "").find('*') != std::string::npos;
    };
    std::function<std::set<std::pair<int64_t, int64_t>>(const X&, Opt, int)> follow;
    auto through_cs = [&](const X& t) -> std::optional<std::pair<bool, X>> {
        X arg;
        bool word;
        if (t.get("node") == "Unary" && t.get("op") == "*" && !py::truthy(t.get("postfix")) && !in_whole(t) && x_star_as_read(t, parent) &&
            !x_arrow_of(t, parent)) {
            arg = at(t, "x");
            while (arg.get("node") == "Paren") {
                X x = at(arg, "x");
                arg = x;
            }
            re::Match m = CASTW.match(expr(arg));
            word = m && CSW.match(m.group(1));
        } else if (t.get("node") == "Select" && !in_whole(t)) {
            arg = arrow(t) ? at(at(t, "obj"), "x") : at(t, "obj");
            word = false;
        } else
            return std::nullopt;
        auto args = mk_fp(arg);
        if (!args.empty()) {
            Opt i = ident(args[0]);
            if (expr(args[0]).find("codebreaker_cs()") != std::string::npos || (i && cs.count(*i))) return std::make_pair(word, args[1]);
        }
        return std::nullopt;
    };
    auto from_cs = [&](const X& t, int depth) {
        auto got = through_cs(t);
        if (!got) return;
        if (got->first) {
            for (auto& kv : follow(got->second, std::nullopt, depth + 1))
                out.events.emplace_back("pointers", kv);
        } else
            out.unsafe.push_back(cp_slice(expr(t), 60));
    };
    auto is_index = [&](const std::string& name) {
        if (type_of(name, "*").find('*') != std::string::npos) return false;
        auto* s = sets_of(name);
        if (!s) return false;
        for (auto& rhs : *s) {
            X rb = bare(rhs);
            if (rb.is_none() || rb.get("node") == "Lit" || rb.get("node") == "Name" || through_cs(rb)) continue;
            if (rb.get("node") == "Binary" && (rb.get("op") == "+" || rb.get("op") == "-")) continue;
            return true;
        }
        return false;
    };
    std::function<std::vector<std::pair<X, int>>(const X&, int)> terms = [&](const X& n0, int sign) -> std::vector<std::pair<X, int>> {
        X n = bare(n0);
        if (n.is_none()) return {};
        if (n.get("node") == "Binary" && (n.get("op") == "+" || n.get("op") == "-") && !in_whole(n)) {
            auto a = terms(at(n, "left"), sign), b = terms(at(n, "right"), n.get("op") == "+" ? sign : -sign);
            a.insert(a.end(), b.begin(), b.end());
            return a;
        }
        if (n.get("node") == "Unary" && n.get("op") == "-" && !py::truthy(n.get("postfix")) && !in_whole(n) && at(n, "x").get("node") != "Lit") return terms(at(n, "x"), -sign);
        return {{n, sign}};
    };
    auto node_terms = [&](const X& e) {
        std::vector<std::pair<X, int>> out;
        for (auto& ts : terms(e, 1)) {
            X t = ts.first;
            if (t.get("node") == "Unary" && t.get("op") == "&" && !py::truthy(t.get("postfix")) && !in_whole(t)) {
                X a = bare(at(t, "x"));
                if (!a.is_none() && a.get("node") == "Select") {
                    X b = bare(arrow(a) ? at(at(a, "obj"), "x") : at(a, "obj"));
                    t = b;
                    if (t.is_none()) continue;
                }
            }
            out.push_back({t, ts.second});
        }
        return out;
    };
    auto number = [&](const X& t) -> std::optional<int64_t> {
        if (t.get("node") != "Lit" || !seen.count(id(t))) return std::nullopt;
        re::Match m = CSN.fullmatch(expr(t));
        if (!m) return std::nullopt;
        return py::int_parse(m.group(1), 0);
    };
    // A negative number standing alone: an offset in the upper half of the segment, as the node to write anew and the offset
    auto negative = [&](const X& e) -> std::optional<std::pair<X, int64_t>> {
        static const re::Regex MINUS("-\\s*(0x[0-9a-fA-F]+|\\d+)[uUlL]*");
        const X n = bare(e);
        if (n.is_none() || in_whole(n) || !(n.get("node") == "Lit" || (n.get("node") == "Unary" && n.get("op") == "-"))) return std::nullopt;
        re::Match m = MINUS.fullmatch(expr(n));
        if (!m) return std::nullopt;
        const int64_t v = py::int_parse(m.group(1), 0);
        if (v <= 0 || v > 0x8000) return std::nullopt;
        return std::make_pair(n, 0x10000 - v);
    };
    // A table indexed by a pointer that is no place but a number of bytes (`p = (s *)(a5 * 14h)`, `&p->f_193f` through CS: SYSDETMG's 4:165A): the
    // field's offset is the table's place
    auto table_field = [&](const X& e) -> std::optional<std::pair<X, int64_t>> {
        const X n = bare(e);
        if (n.is_none() || in_whole(n) || n.get("node") != "Unary") return std::nullopt;
        const re::Match m = TABLE_FIELD.fullmatch(expr(n));
        auto* s = m ? sets_of(m.group(1)) : nullptr;
        if (!s) return std::nullopt;
        for (auto& rhs : *s) {
            const X rb = bare(rhs);
            if (rb.is_none() || rb.get("node") != "Binary" || !(rb.get("op") == "*" || rb.get("op") == "<<")) return std::nullopt;
        }
        return std::make_pair(n, py::int_parse(m.group(2), 16));
    };
    follow = [&](const X& e, Opt self_name, int depth) -> std::set<std::pair<int64_t, int64_t>> {
        std::set<std::pair<int64_t, int64_t>> found;
        if (depth > 12) return found;
        if (const auto high = negative(e)) {   // (SYSDETMG's _CATMSG(-0x7192, CS): the place 8E6E)
            if (const auto it = index_of.find(id(high->first)); it != index_of.end()) {
                place(it->second, high->second);
                found.insert({it->second, high->second});
            }
            return found;
        }
        if (const auto table = table_field(e)) {
            if (const auto it = index_of.find(id(table->first)); it != index_of.end()) {
                place(it->second, table->second);
                found.insert({it->second, table->second});
                return found;
            }
        }
        auto ts = node_terms(e);
        std::vector<std::pair<X, int64_t>> numbers;
        for (auto& tsn : ts) {
            auto v = number(tsn.first);
            // (a table in the upper half of the segment: `iVar2 * 8 + -0x4961`, SYSDETMG's 3:B740. A small one steps back from a place)
            if (const auto high = !v && tsn.second > 0 && ts.size() > 1 ? negative(tsn.first) : std::nullopt; high && high->second <= 0xFF00)
                numbers.push_back({high->first, high->second});
            else if (v && ((tsn.second > 0 && *v > 0) ||
                      (*v == 0 && ts.size() == 1 && (!self_name || type_of(*self_name, "").find('*') != std::string::npos))))
                numbers.push_back({tsn.first, *v});
        }
        std::vector<X> names;
        for (auto& tsn : ts)
            if (ident(tsn.first)) names.push_back(tsn.first);
        bool steps = false;
        for (auto& t : names) steps = steps || pointer(t);
        if (!steps && self_name)
            for (auto& t : names) {
                Opt i = ident(t);
                if (i && *i == *self_name) steps = true;
            }
        for (auto& tv : numbers)
            if (!steps) {
                auto it = index_of.find(id(tv.first));
                if (it == index_of.end()) py::raise("missing", "node");
                place(it->second, tv.second);
                found.insert({it->second, tv.second});
            }
        for (auto& tsn : ts) from_cs(tsn.first, depth);
        if (!numbers.empty() && !steps) return found;
        for (auto& t : names) {
            std::string name = *ident(t);
            if ((self_name && name == *self_name) || visited.count(name)) continue;
            visited.insert(name);
            if (!sets_of(name)) out.unknown.push_back(name);
            if (is_index(name)) continue;
            auto* s = sets_of(name);
            if (s) {
                std::vector<X> rhss = *s;
                for (auto& rhs : rhss)
                    for (auto& x : follow(rhs, name, depth + 1)) found.insert(x);
            }
        }
        return found;
    };
    auto pairs = [](const std::set<std::pair<int64_t, int64_t>>& got) { return std::vector<std::pair<std::int64_t, std::int64_t>>(got.begin(), got.end()); };
    for (auto& r : reads) {
        visited.clear();
        auto got = follow(r.first, std::nullopt, 0);
        if (r.second == "call")
            for (auto& kv : got) out.events.emplace_back("call", kv);
        out.each.push_back(pairs(got));
    }
    // A variable that holds a place for a call and other values elsewhere (SYSDETMG 2:0594: `iVar4 = 0x7b8; ... _CATMSG(iVar4, CS)`, iVar4 a
    // count above): the numbers assigned to it that reach nothing but such arguments
    std::set<Id> offsets;
    for (auto& e : far)
        if (const X n = bare(e); !n.is_none()) offsets.insert(id(n));
    for (auto& e : apart)
        if (const X n = bare(e); !n.is_none()) offsets.insert(id(n));
    auto chosen = [&](const X& e, bool any = false) {
        std::set<std::pair<int64_t, int64_t>> found;
        const X use = bare(e);
        const Opt name = use.is_none() ? std::nullopt : ident(use);
        if (!name || (!any && !is_index(*name))) return found;
        const Reaching& r = reach_of(name_of(use));
        const auto defs = r.uses.find(id(use));
        if (r.escapes || defs == r.uses.end()) return found;
        for (auto& np : nodes) {
            const X& def = np.e;
            if (at(def, "node") != "Assign" || py::truthy(def.get("op")) || in_whole(def) || !defs->second.count(id(def))) continue;
            const X value = bare(at(def, "value"));
            if (value.is_none()) continue;
            std::optional<std::pair<X, int64_t>> number_of = negative(value);
            if (const auto v = number(value); v && *v > 0) number_of = std::make_pair(value, *v);
            if (!number_of) continue;
            const bool only = std::all_of(r.uses.begin(), r.uses.end(), [&](const auto& u) { return !u.second.count(id(def)) || offsets.count(u.first); });
            const auto it = index_of.find(id(number_of->first));
            if (!only || it == index_of.end()) continue;
            place(it->second, number_of->second);
            found.insert({it->second, number_of->second});
        }
        return found;
    };
    for (auto& e : far) {
        visited.clear();
        auto got = follow(e, std::nullopt, 0);
        got.merge(chosen(e));
        out.each.push_back(pairs(got));
    }
    for (auto& e : apart) out.each.push_back(pairs(chosen(e, true)));
    for (const auto& [k, v] : variables) {
        place(k, v);
        out.each.push_back({{k, v}});
    }
    out.reads = static_cast<std::int64_t>(reads.size() + far.size() + apart.size() + variables.size());
    now->out.code_reads = std::move(out);
}

// ---------------------------------------------------------------------------------------------- the names used
void p_names_used(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex STRING("\"(?:\\\\.|[^\"\\\\])*\"|'(?:\\\\.|[^'\\\\])*'|/\\*.*?\\*/", re::S), IDENT("(?<![\\w.>])[A-Za-z_]\\w*"),
        CALL_IN("(?<![\\w.>])([A-Za-z_]\\w*)\\s*\\("), THROUGH_IN("\\(\\*\\s*([a-z]+Ram[0-9a-f]{8})\\s*\\)\\s*\\("),
        SEGN("codebreaker_segment_(\\d+)"), RAM("([a-z]+)Ram([0-9a-f]{8})");
    IdSet seen = seen_now();
    std::set<std::string> names, through;
    NamesUsed out;
    std::set<std::string>& called = out.called;
    auto plain = [&](const X& x) { return seen.count(id(x)) && !in_whole(x); };
    for (auto& np : nodes) {
        const X& e = np.e;
        std::string n = node_kind(e);
        if (n == "Name" && !field_sym(e) && plain(e) && mark(e).empty()) {
            names.insert(local_text(name_of(e)));
        } else if (n == "Call") {
            X t = e.get("target");
            if (t.is_none()) {
                if (plain(e)) {
                    const std::string nm = sym_name_of(e).value_or("");   // (a call of no name: "")
                    names.insert(nm);
                    called.insert(nm);
                }
            } else if (t.get("node") == "Name" && seen.count(id(t))) {
                called.insert(plain(t) ? local_text(name_of(t)) : expr(t));
            } else {
                while (t.get("node") == "Paren" && plain(t)) {
                    X x = at(t, "x");
                    t = x;
                }
                if (t.get("node") == "Unary" && t.get("op") == "*" && !py::truthy(t.get("postfix")) && plain(t) &&
                    at(t, "x").get("node") == "Name" && seen.count(id(at(t, "x"))))
                    through.insert(plain(at(t, "x")) ? name_of(at(t, "x")) : expr(at(t, "x")));
            }
        }
    }
    Strs wrote;
    for (auto& kv : now->shown.items) wrote.push_back(kv.second);
    for (auto& t : all_inserted()) wrote.push_back(t);
    for (auto& d : now->declare_first) wrote.push_back(d.first + " " + d.second + ";");
    wrote.push_back(now->locals_text ? *now->locals_text : std::string());
    for (auto& text : wrote) {
        std::string pl = STRING.sub_fn([](const re::Match&) { return std::string("\"\""); }, text);
        for (auto& s : IDENT.findall(pl)) names.insert(s);
        for (auto& s : CALL_IN.findall(pl)) called.insert(s);
        for (auto& s : THROUGH_IN.findall(pl)) through.insert(s);
    }
    for (auto& v : now->locals)
        if (!now->drop.count(sym_name(v))) {
            std::string pl = decl_now(v);
            for (auto& s : IDENT.findall(pl)) names.insert(s);
            for (auto& s : CALL_IN.findall(pl)) called.insert(s);
        }
    for (const std::string& s : names) {
        if (re::Match m = RAM.fullmatch(s)) out.globals.insert({m.group(1), m.group(2)});
        if (re::Match g = SEGN.fullmatch(s)) out.segments.insert(py::int_parse(g.group(1), 10));
    }
    for (const std::string& n : through)
        if (RAM.fullmatch(n)) out.called_through.insert(n);
    out.mk_fp = called.count("MK_FP") > 0;
    now->out.names = std::move(out);
}

// ---------------------------------------------------------------------------------------------- the heading's facts
ArgumentList arguments_at(const std::string& text, int64_t open_paren) {
    int depth = 0;
    std::vector<std::string> args;
    size_t start = (size_t)open_paren + 1, i = (size_t)open_paren;
    while (i < text.size()) {
        char ch = text[i];
        if (ch == '(') depth++;
        else if (ch == ')') {
            depth--;
            if (depth == 0) {
                std::string a = text.substr(start, i - start);
                if (!py::strip(a).empty()) args.push_back(a);
                return ArgumentList{std::move(args), static_cast<std::int64_t>(i + 1)};
            }
        } else if (ch == ',' && depth == 1) {
            args.push_back(text.substr(start, i - start));
            start = i + 1;
        }
        i++;
    }
    return ArgumentList{std::move(args), static_cast<std::int64_t>(text.size())};
}

std::optional<std::int64_t> words_of(const std::string& ty0) {
    static const re::Regex WIDE("\\b(u?int4|xunknown4|long|unkbyte3|unkint3|unkuint3|int3|float4)\\b"),
        ONE("\\b(u?int2|xunknown2|int|unsigned|short|code|u?int1|char|xunknown1|bool)\\b");
    std::string ty = py::join(" ", py::split_ws(ty0));
    if (ty.find('*') != std::string::npos) return ty.find("__far") != std::string::npos ? 2 : 1;
    if (WIDE.search(ty)) return 2;
    if (ONE.search(ty)) return 1;
    return std::nullopt;
}

std::optional<Definition> parameters(const std::string& text) {
    static const re::Regex DEF("^([^\\n#{};]*?\\b(\\w+))\\(([^)]*)\\)\\n((?:[^{;\\n]+;\\n)*)\\{", re::M), W("\\w+");
    re::Match m = DEF.search(text);
    if (!m) return std::nullopt;
    std::vector<std::pair<std::string, std::string>> decl;
    auto decl_get = [&](const std::string& k, const std::string& dflt) {
        for (auto& d : decl)
            if (d.first == k) return d.second;
        return dflt;
    };
    for (auto& d0 : py::splitlines(py::strip(m.group(4)))) {
        std::string d = py::rstrip_chars(py::strip(d0), ";");
        auto nm = W.findall(d);
        if (!nm.empty()) {
            std::string last = nm.back();
            std::string val = py::strip(d.substr(0, d.rfind(last)));
            bool found = false;
            for (auto& x : decl)
                if (x.first == last) {
                    x.second = val;
                    found = true;
                }
            if (!found) decl.push_back({last, val});
        }
    }
    Strs names;
    for (auto& p : py::split(m.group(3), ","))
        if (!py::strip(p).empty()) names.push_back(py::strip(p));
    Strs head;
    auto lines = py::split(text.substr(0, (size_t)m.end(2)), "\n");
    for (size_t k = lines.size(); k-- > 0;) {
        std::string s = py::strip(lines[k]);
        if (!head.empty() && (s.empty() || py::endswith(s, ";") || py::endswith(s, "}") || py::endswith(s, "*/") || py::startswith(s, "#") ||
                              py::startswith(s, "extern ") || py::startswith(s, "/*")))
            break;
        head.insert(head.begin(), s);
    }
    Definition out{py::join(" ", head), {}};
    for (auto& p : names) out.parameters.emplace_back(p, decl_get(p, "int"));
    return out;
}

std::optional<std::int64_t> argument_words(const std::string& arg, const TypeOf& type_of) {
    static const re::Regex NUM("-?(0x[0-9a-fA-F]+|\\d+)"), LNUM("-?(0x[0-9a-fA-F]+|\\d+)[lL]"), CAST_TO("\\(\\s*([A-Za-z_][\\w ]*\\**)\\s*\\)");
    std::string a = py::strip(arg);
    while (py::startswith(a, "(") && arguments_at(a, 0).end == (int64_t)a.size()) a = py::strip(a.substr(1, a.size() - 2));
    if (NUM.fullmatch(a)) {
        int64_t v = py::int_parse(a, 0);
        return -0x8000 <= v && v <= 0xFFFF ? 1 : 2;
    }
    if (LNUM.fullmatch(a)) return 2;
    re::Match c = CAST_TO.match(a);
    if (c && arguments_at(a, 0).end == c.end()) return words_of(c.group(1));
    if (is_ident(a)) {
        if (a == "unaff_SS" || a == "unaff_DS" || a == "unaff_ES" || a == "unaff_CS") return 1;
        const std::string* t = type_of(a);
        return t != nullptr ? words_of(*t) : std::nullopt;
    }
    if (py::startswith(a, "&") || py::startswith(a, "\"")) return 1;
    return std::nullopt;
}

void p_heading_facts(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex VAR("^\\s+([A-Za-z_][\\w ]*?[\\w*])\\s*\\**\\s*(\\w+)(\\s*\\[[^\\]]*\\])?\\s*;\\s*$"), CALLED("\\b(\\w+)\\s*\\(");
    const X& doc = now->doc;
    IdSet seen = seen_now();
    std::string sig = signature(doc);
    std::string definition = sig + "\n";
    if (now->old_style) {
        for (auto& nd : *now->old_style) definition += nd.second + ";\n";
    } else
        definition += "\n";
    definition += "{";
    const std::optional<Definition> params = parameters(definition);
    HeadingFacts out;
    std::vector<X> locs = live_locals();
    std::string region;
    for (size_t k = now->declare_first.size(); k-- > 0;) region += "\n  " + now->declare_first[k].first + " " + now->declare_first[k].second + ";";
    if (now->locals_text) region += *now->locals_text;
    else
        for (auto& v : locs) region += "\n  " + decl_now(v) + ";";
    OrderedMap<std::string, std::string>& types = out.types;
    if (params)
        for (const auto& [p, t] : params->parameters) types.insert_or_assign(p, t);
    for (auto& line : py::splitlines(region)) {
        re::Match mm = VAR.match(line);
        if (mm && mm.group(1) != "return" && mm.group(1) != "goto") {
            size_t star = py::count(line, "*");
            std::string t = mm.group(1);
            for (size_t k = 0; k < star; k++) t += " *";
            if (mm.has(3) && !mm.group(3).empty()) t += " *";
            types.insert_or_assign(mm.group(2), t);
        }
    }
    auto from_text = [&](const std::string& text) {
        for (auto& mm : CALLED.finditer(text)) out.calls.emplace_back(mm.group(1), arguments_at(text, mm.end() - 1).arguments);
    };
    for (auto& np : nodes)
        if (at(np.e, "node") == "Call" && seen.count(id(np.e)) && !in_whole(np.e)) from_text(expr(np.e));
    for (auto& kv : now->shown.items) from_text(kv.second);
    for (auto& t : all_inserted()) from_text(t);
    std::string head = py::join(" ", py::split_ws(py::split(sig, "(", 1)[0]));
    if (params) out.params = HeadingFacts::Params{params->heading, params->parameters};
    out.declaration = head + "();";
    out.fastcall = head.find("__fastcall16") != std::string::npos;
    now->out.heading = std::move(out);
}

void p_far_concat_casts(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex R("([\\w ]+?) \\*");
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Cast" || in_whole(e) || !mark(e).empty()) continue;
        const X v = at(e, "x");
        if (v.get("node") == "Call" && !in_whole(v) && x_bare_name(dict_or_empty(v.get("target")), std::string("CONCAT22")) &&
            R.fullmatch(type_text(e.get("type"))))
            now->marks[id(e)] = "_far";
        // ... and a far pointer L2 says a four-byte number is (a far pointer kept as a long: `(BYTE __far *)g_0050`), or far pointer
        // arithmetic is (decompile/farptr16; not any far-typed operand: L2 types some near addresses far) -- written without __far it
        // was a near pointer, its offset alone through DS
        const X ct = e.get("type"), vt = v.get("type");
        if (py::truthy(ct) && ct.get("kind") == "ptr" && ct.get("space") == "far" && py::truthy(vt) && !in_whole(v) &&
            (vt.get("kind") == "u32" || vt.get("kind") == "i32" || (vt.get("kind") == "class" && vt.get("name") == "xunknown4") ||
             (v.get("node") == "Binary" && vt.get("kind") == "ptr" && vt.get("space") == "far")) &&
            R.fullmatch(type_text(e.get("type"))))
            now->marks[id(e)] = "_far";
        // ... and the address of a field reached through a far pointer (decompile/structs16's `*(WORD __far *)&p->f_3 = 0`: a store
        // wider than the field), which is far whatever L2 types it
        if (py::truthy(ct) && ct.get("kind") == "ptr" && ct.get("space") == "far" && v.get("node") == "Unary" && v.get("op") == "&" && !in_whole(v)) {
            const X sel = at(v, "x");
            const X obj = sel.get("node") == "Select" ? at(sel, "obj") : X();
            const X ptr = !obj.is_none() && obj.get("node") == "Unary" && obj.get("op") == "*" ? at(obj, "x") : X();
            const X pt = !ptr.is_none() ? ptr.get("type") : X();
            if (py::truthy(pt) && pt.get("kind") == "ptr" && pt.get("space") == "far" && R.fullmatch(type_text(e.get("type")))) now->marks[id(e)] = "_far";
        }
    }
    // ... and a far pointer's cast around one of those: `(void *)(BYTE __far *)g_2950`, an argument a prototype has as `void __far *`, went as a near
    // pointer -- the offset with DS for its segment (SUWIN's 4:2406 gave lstrcmp the strings of a list so, and Setup died in USER after its Windows
    // Components page). From the inside out: a cast around a cast around one
    for (bool more = true; more;) {
        more = false;
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") != "Cast" || in_whole(e) || !mark(e).empty()) continue;
            const X ct = e.get("type"), v = at(e, "x");
            if (!py::truthy(ct) || ct.get("kind") != "ptr" || ct.get("space") != "far" || at(v, "node") != "Cast" || in_whole(v) || mark(v) != "_far") continue;
            if (!R.fullmatch(type_text(ct))) continue;
            now->marks[id(e)] = "_far";
            more = true;
        }
    }
}

// ---------------------------------------------------------------------------------------------- the locals as written (_Locals)
namespace {

Opt prefix_of(const X& e);

Opt prefix_of_id(Id i) {
    // (the node by its id: an id here is a node's address, and every node the layout records is the tree's)
    if (now->at.find(i) == now->at.end()) return std::nullopt;
    return prefix_of(X::node(const_cast<ir::Node*>(static_cast<const ir::Node*>(i))));
}

Opt prefix_of(const X& e) {
    auto ait = now->at.find(id(e));
    if (ait == now->at.end()) return std::nullopt;
    Flat* em = ait->second.first;
    size_t k = ait->second.second;
    std::string pre;
    for (size_t j = 0; j < k && j < em->out.size(); j++) pre += em->out[j];
    auto oit = now->owner_of.find(em);
    if (em == now->top || oit == now->owner_of.end()) return pre;
    Id owner = oit->second;
    std::string* w = now->shown.get(owner);
    std::string whole = w ? *w : std::string();
    std::string part;
    for (auto& s : em->out) part += s;
    long kk;
    if (is_ident(part)) {
        re::Match m = re::rx("(?<![\\w.])" + re::escape(part) + "\\b").search(whole);
        kk = m ? m.start() : -1;
    } else {
        size_t f = whole.find(part);
        kk = f == std::string::npos ? -1 : (long)f;
    }
    Opt up = prefix_of_id(owner);
    if (kk < 0 || !up) return pre;
    return *up + whole.substr(0, (size_t)kk) + pre;
}

struct Locals {
    ParentMap parent;
    std::string text, region;
    struct Ref {
        X e;
        std::string n, form;
    };
    std::vector<Ref> refs;
    std::map<std::string, int64_t> unnamed;

    Locals(const Nodes& nodes, const std::vector<X>& locs) {
        IdSet seen = seen_now();
        parent = parents(nodes);
        for (auto& s : now->top->out) text += s;
        if (now->locals_text) region = *now->locals_text;
        else {
            for (auto& v : locs) region += "\n  " + decl_now(v) + ";";
            if (!locs.empty()) region += "\n  ";
        }
        std::set<std::string> names;
        for (auto& v : locs) {
            names.insert(sym_name(v));
            // (and the far pointer far_locals made of a near one and the segment beside it: `char __far *_pcStack_e`)
            const auto d = now->decls.find(loc_name(v));
            if (d != now->decls.end() && d->second.find(" __far *_" + loc_name(v)) != std::string::npos) names.insert("_" + loc_name(v));
            // (and a local used wider than it is, with what is above it: `_iStack_6`, a long over iStack_6 and iStack_4)
            else names.insert("_" + sym_name(v));
        }
        // (a place of the frame no local begins at: `stack0xfff8`, 8 below the frame's top)
        static const re::Regex PLACE("stack0x(?:ffff)?([89a-f][0-9a-f]{3})");
        for (auto& np : nodes) {
            if (!seen.count(id(np.e)) || !x_bare_name(np.e, std::nullopt)) continue;
            const std::string n = name_of(np.e);
            const re::Match m = PLACE.fullmatch(n);
            if (m) unnamed[n] = 0x10000 - py::int_parse(m.group(1), 16);
            if (m || names.count(n)) refs.push_back({np.e, n, "plain"});
        }
        for (auto& np : nodes) {
            auto it = now->virtual_.find(id(np.e));
            if (it != now->virtual_.end() && seen.count(id(np.e))) refs.push_back({np.e, it->second.first, it->second.second});
        }
    }
    static Opt written(const std::string& n) {
        static const re::Regex R("[A-Za-z_]\\w*");
        re::Match m = R.match(local_text(n));
        return m ? Opt(m.group(0)) : std::nullopt;
    }
    // (written(n) of each local, kept until a rename: occurs() is asked for every local, of every ref)
    mutable std::unordered_map<std::string, Opt> written_of;
    mutable uint64_t written_mut = (uint64_t)-1;
    std::vector<std::pair<X, std::string>> occurs(const std::string& name) const {
        if (written_mut != now->mut) {
            written_of.clear();
            written_mut = now->mut;
        }
        std::vector<std::pair<X, std::string>> out;
        for (auto& r : refs) {
            auto it = written_of.find(r.n);
            if (it == written_of.end()) it = written_of.emplace(r.n, written(r.n)).first;
            const Opt& w = it->second;
            if (w && *w == name) out.push_back({r.e, r.form});
        }
        return out;
    }
    bool addressed(const std::string& name) const {
        static const re::Regex AMP("(?<!&)&\\s*\\Z");
        for (auto& ef : occurs(name)) {
            const X& e = ef.first;
            if (local_text(name) != name) continue;
            if (ef.second == "address") return true;
            if (x_unary_parent(e, parent, "&")) return true;
            const X& up = parent_of(parent, e);
            if (!up.is_none() && up.get("node") == "Index" && same(at(up, "arr"), e) && !in_whole(up) && x_unary_parent(up, parent, "&")) return true;
            if (!up.is_none() && in_whole(up)) {
                Opt pre = prefix_of(e);
                if (pre && !pre->empty() && AMP.search(*pre)) return true;
            }
        }
        return false;
    }
    // `&x` itself: not a half of it read or set through its address.
    bool address_taken(const std::string& name) const {
        const auto used = occurs(name);
        return std::any_of(used.begin(), used.end(), [&](const auto& ef) { return x_unary_parent(ef.first, parent, "&"); });
    }
    bool passed(const std::string& name) const {
        static const re::Regex R("[(,]\\s*(?:\\(\\w+\\s*\\*?\\))?\\s*&?\\s*\\Z");
        for (auto& ef : occurs(name)) {
            Opt pre = ef.second == "plain" ? prefix_of(ef.first) : std::nullopt;
            if (pre && !pre->empty() && R.search(*pre)) return true;
        }
        return false;
    }
    void rename(const std::string& name, Made made) {
        now->ren[name] = made;
        now->mut++;
        for (auto& r : refs)
            if (r.n == name && r.form == "plain" && !in_whole(r.e) && r.e.get("node") == "Name") {
                std::string n = r.n;
                rewrite(r.e, [n](const X&) { return local_text(n); });
            }
    }
};

std::unordered_map<Id, X> statement_keys(const X& body) {
    std::unordered_map<Id, X> keys;
    auto under = [&](const X& x, const X& k) {
        for (auto& np : walk(x)) keys.emplace(id(np.e), k);
    };
    std::function<void(const X&, const X&, const X&)> stmt_k;
    auto block_k = [&](const X& ss, const X& c) {
        for (auto& s : stmts(ss))
            if (s.is_dict()) stmt_k(s, !c.is_none() ? c : s, c);
    };
    stmt_k = [&](const X& s, const X& k, const X& c) {
        keys[id(s)] = k;
        std::string n = node_kind(s);
        if (n == "If") {
            under(s.get("cond"), k);
            const X then = s.get("then");
            if (then.is_dict()) under(then, k);
            else block_k(then, X());
            const X orelse = s.get("orelse");
            if (orelse.is_list() && orelse.size() == 1 && orelse[0].get("node") == "If") stmt_k(orelse[0], k, X());
            else block_k(orelse, X());
        } else if (n == "While" || n == "DoWhile") {
            under(s.get("cond"), k);
            block_k(s.get("body"), X());
        } else if (n == "For") {
            for (const char* part : {"init", "cond", "update"}) under(s.get(part), k);
            block_k(s.get("body"), X());
        } else if (n == "Switch") {
            under(s.get("expr"), k);
            for (auto& cs : stmts(s.get("cases"))) {
                under(cs.get("labels"), cs);
                block_k(cs.get("body"), cs);
            }
        } else if (n == "Labeled") {
            std::vector<X> body;
            for (auto& x : stmts(s.get("body")))
                if (x.is_dict()) body.push_back(x);
            for (size_t i = 0; i < body.size(); i++) stmt_k(body[i], !i || c.is_none() ? body[i] : c, c);
        } else if (n == "Block") {
            block_k(s.get("stmts"), c);
        } else
            under(s, k);
    };
    block_k(body, X());
    return keys;
}

bool calls_with(const std::string& text, const std::string& arr) {
    static const re::Regex CALLR("[A-Za-z_]\\w*\\s*\\(");
    const re::Regex& name = re::rx("(?<![\\w.])" + re::escape(arr) + "\\b|codebreaker_frame\\." + re::escape(arr) + "\\b");
    for (auto& m : CALLR.finditer(text)) {
        int depth = 0;
        size_t k = (size_t)m.end() - 1;
        for (size_t j = k; j < text.size(); j++) {
            if (text[j] == '(') depth++;
            else if (text[j] == ')') depth--;
            if (depth == 0) {
                if (name.search(text, k + 1, j)) return true;
                break;
            }
        }
    }
    return false;
}

int64_t elem16(const std::string& typ0) {
    std::string typ = py::strip(typ0);
    if (py::endswith(typ, "*")) return typ.find("__far") != std::string::npos || typ.find("__near32") != std::string::npos ? 4 : 2;
    char last = typ.empty() ? 0 : typ.back();
    if (last == '1') return 1;
    if (last == '2') return 2;
    if (last == '4') return 4;
    return typ == "char" || typ == "uchar" || typ == "byte" ? 1 : 2;
}
int64_t elem_of_width(const std::string& w, int64_t dflt) {
    if (w == "1") return 1;
    if (w == "2") return 2;
    if (w == "4") return 4;
    return dflt;
}

std::string resized(const std::string& line, int64_t count) {
    py::Parts p = py::rpartition(line, "[");
    if (p.sep.empty() || p.b.find(']') == std::string::npos) return line;
    return p.a + "[" + std::to_string(count) + "]" + p.b.substr(p.b.find(']') + 1);
}

std::string far_record(Locals& lv, std::string region, int64_t place, const std::string& ss, const Nodes& nodes, const std::string& reg = "ss", const std::set<int64_t>& places = {}) {
    struct Word {
        std::string line, name;
        int64_t size;
    };
    auto scalar = [&](int64_t off) -> std::optional<Word> {
        const re::Regex& R = re::rx("(?m)^  ([\\w ]*?\\w(?:\\s*\\*+)?)\\s*\\b(\\w*Stack_" + pyx(off) + ");[ \\t]*$");
        for (auto& mm : R.finditer(region)) {
            std::string typ = mm.group(1);
            int64_t size = typ.find('*') != std::string::npos ? 2 : elem_of_width(std::string(1, py::strip(typ).empty() ? '\0' : py::strip(typ).back()), 0);
            if (size == 2) return Word{mm.group(0), mm.group(2), size};
            return std::nullopt;
        }
        return std::nullopt;
    };
    auto first = scalar(place + 2);
    if (!first || !lv.addressed(first->name)) return region;
    std::vector<std::optional<Word>> words{first, std::nullopt};
    int64_t off = place - 2;
    while (true) {
        if (const auto word = scalar(off)) words.push_back(word);
        // (another far pointer after it, its segment stored too: a table of them, SYSDETMG's 4:3096)
        else if (words.back() && places.count(off) != 0) words.push_back(std::nullopt);
        else break;
        off -= 2;
    }
    std::string rec = "codebreaker_far_" + pyx(place + 2);
    Strs fields;
    int segments = 0;
    std::vector<std::pair<std::string, std::string>> halves;   // (an offset word, the segment word after it)
    for (std::size_t k = 0; k < words.size(); ++k) {
        if (words[k]) {
            fields.push_back("  " + py::strip(words[k]->line));
            continue;
        }
        const std::string field = "codebreaker_" + reg + (++segments == 1 ? "" : std::to_string(segments));
        fields.push_back("    int2 " + field + ";");
        halves.emplace_back(words[k - 1]->name, field);
    }
    for (auto& w : words)
        if (w) region = py::replace(region, w->line + "\n", "", 1);
    region = "\n  _Packed struct {\n" + py::join("\n", fields) + "\n  } " + rec + ";\n" + (py::startswith(region, "\n") ? region.substr(1) : region);
    for (auto& w : words)
        if (w) {
            std::string n = w->name;
            lv.rename(n, [rec, n]() { return rec + "." + n; });
        }
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "ExprStmt" || !now->lines.count(id(e))) continue;
        const X a = at(e, "expr");
        if (a.get("node") != "Assign" || py::truthy(a.get("op"))) continue;
        const X t = at(a, "target");
        for (auto h = halves.begin(); h != halves.end(); ++h)
            if (x_bare_name(t, h->first) || (in_whole(t) && t.get("node") == "Name" && name_of(t) == h->first)) {
                now->after[id(e)].push_back(rec + "." + h->second + " = " + ss + ";");
                halves.erase(h);
                break;
            }
        if (halves.empty()) break;
    }
    return region;
}

}  // namespace

static bool four_bytes(const X& type) {
    if (!py::truthy(type)) return false;
    const std::string kind = py::str_of(type.get("kind"));
    if (kind == "ptr") return type.get("space") == "far" || type.get("space") == "near32";
    if (kind == "class") return py::endswith(py::str_of(type.get("name")), "4");
    return kind == "i32" || kind == "u32";
}

// Where the function stores SS (or DS: a far pointer's segment word) into its frame: the store, in C, before the first call given the
// array (or the far record of the words beside it).
static void segment_stores(Nodes& nodes, const std::string& reg) {
    static const re::Regex ARR("  +(.+?)\\b(\\w*Stack_([0-9a-f]+)) \\[(\\d+)\\];[ \\t]*");
    const std::string REG = reg == "ds" ? "DS" : "SS";
    const re::Regex& SSR = re::rx("\\bunaff_" + REG + "\\b");
    const std::vector<std::int64_t>& places = reg == "ss" ? now->f.ss_stores : now->f.ds_stores;
    if (places.empty()) return;
    std::vector<X> locs = live_locals();
    Locals lv(nodes, locs);
    IdSet seen = now->seen;
    std::string region = lv.region;
    auto keys = statement_keys(now->doc.get("body"));
    auto at_of = now->stmt_at;
    struct Arr {
        std::string name;
        int64_t ao, count;
        std::string typ;
    };
    std::vector<Arr> arrays;
    for (auto& line : py::split(region, "\n")) {
        re::Match m = ARR.fullmatch(line);
        if (m && py::count(m.group(1), "(") == 0 && !py::endswith(py::strip(m.group(1)), "struct {")) {
            bool have = false;
            for (auto& a : arrays) have = have || a.name == m.group(2);
            if (!have) arrays.push_back({m.group(2), py::int_parse(m.group(3), 16), py::int_parse(m.group(4), 10), py::strip(m.group(1))});
        }
    }
    std::string ss = SSR.search(lv.text) ? "unaff_" + REG : "codebreaker_" + reg + "()";
    std::set<std::string> made;
    std::set<int64_t> pls;
    pls.insert(places.begin(), places.end());
    // (where the C says so itself, `iStack_4 = unaff_SS`, `xStack_66._2_2_ = unaff_DS`, that is the store: SYSDETMG's 5:3302 makes a far pointer of its text or
    // the caller's, and one more SS after the two paths met made the caller's a place in the stack)
    {
        static const re::Regex PLACE("[a-z]+Stack_([0-9a-f]+)"),
            HALF("(?:\\(\\*\\(uint2 \\*\\)\\(\\(char \\*\\)&)?[a-z]+Stack_([0-9a-f]+)(?:\\._2_2_| \\+ 2\\)\\))");
        const auto is_segment = [&](const X& v) {
            const std::string value = py::strip(expr(v));
            if (value == "unaff_" + REG || value == "codebreaker_" + reg + "()") return true;
            const auto known = now->f.segment_values.find(value);
            return known != now->f.segment_values.end() && known->second == "codebreaker_" + reg + "()";
        };
        for (const auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") != "Assign" || py::truthy(e.get("op")) || !seen.count(id(e)) || !is_segment(at(e, "value"))) continue;
            const X t = at(e, "target");
            if (const re::Match m = t.get("node") == "Name" ? PLACE.fullmatch(name_of(t)) : re::Match()) pls.erase(py::int_parse(m.group(1), 16));
            else if (const re::Match half = HALF.fullmatch(expr(t))) pls.erase(py::int_parse(half.group(1), 16) - 2);
        }
    }
    std::set<std::string> holds_ss;   // (what is set to SS itself somewhere: a segment picked on two paths, `iVar3 = unaff_SS` on one of them)
    if (reg == "ss")
        for (const auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") != "Assign" || py::truthy(e.get("op")) || at(e, "target").get("node") != "Name" || !seen.count(id(e))) continue;
            const std::string value = py::strip(expr(at(e, "value")));
            if (value == "unaff_SS" || value == "codebreaker_ss()") holds_ss.insert(name_of(at(e, "target")));
        }
    for (int64_t place : std::vector<int64_t>(pls.rbegin(), pls.rend())) {   // (up the frame: a record takes the words after it)
        bool hit_arr = false;
        for (auto& a : arrays) {
            int64_t elem = a.typ.find('*') != std::string::npos ? 2 : elem_of_width(std::string(1, py::strip(a.typ).empty() ? '\0' : py::strip(a.typ).back()), 2);
            if (!(a.ao > place && place >= a.ao - a.count * elem)) continue;
            hit_arr = true;
            int64_t atb = a.ao - place;
            std::string store = "(*(int2 *)((uint1 *)" + local_text(a.name) + " + 0x" + pyx(atb) + ")) = " + ss + ";";
            if (lv.text.find(store) != std::string::npos || made.count(store)) break;
            if (reg == "ss") {
                // (a far pointer to the frame stored whole has its segment with it, where it is stored: `_pcStack_a = CONCAT22(unaff_SS, acStack_18)`.
                // SETUPX's 4:8094 reads that pointer first, and SS put before the first call given the buffer was the segment it read with)
                const re::Regex& AT = re::rx("(?<![\\w.])" + re::escape(local_text(a.name)) + "\\s*\\+\\s*0x" + pyx(atb - 2) + "\\)");
                const re::Regex& SEG = re::rx("\\bunaff_SS\\b|\\bcodebreaker_ss\\(\\)");
                const bool whole = std::any_of(nodes.begin(), nodes.end(), [&](const auto& np) {
                    const X& e = np.e;
                    if (at(e, "node") != "ExprStmt" || !seen.count(id(e))) return false;
                    const X x = at(e, "expr");
                    if (x.get("node") != "Assign" || py::truthy(x.get("op"))) return false;
                    const X t = at(x, "target");
                    if (t.get("node") != "Name" || !AT.search(expr(t))) return false;
                    const std::string value = expr(at(x, "value"));
                    if (four_bytes(t.get("type")) && SEG.search(value)) return true;
                    // (or with what holds SS on one of the paths there: SYSDETMG's 5:3302 walks the caller's text or its copy in the frame, and SS put before
                    // the call in the loop made the caller's a place in the stack)
                    return std::any_of(holds_ss.begin(), holds_ss.end(), [&](const std::string& n) { return value.find("CONCAT22(" + n + ",") != std::string::npos; });
                });
                if (whole) break;
            }
            if (reg == "ds") {
                // DS is the segment of a far pointer whose offset word is the one below it (Windows 1.01 WRITE: a class's menu and class
                // names, set again after each clearing of the class): the store goes after each write of that offset -- the element
                // written whole or through a cast, `(*(xunknown1 * *)&frame.aiStack_64[29])` (GDI's REALSTRETCHBLT: the far pointer it
                // hands its callbacks, which without the segment read their source bitmap at offset 0 of some other segment).
                const re::Regex& OFF = re::rx("(?<![\\w.])" + re::escape(local_text(a.name)) + "(?:\\s*\\+\\s*0x" + pyx(atb - 2) + "\\)|\\[" +
                                              std::to_string((atb - 2) / std::max<int64_t>(elem, 1)) + "\\]\\)*$)");
                // (the first element's own four bytes, written through a cast of the array: `(*(int4 *)aiStack_6) = 0`, NETDI's 23:07FC)
                const re::Regex& FIRST = re::rx("\\(\\*\\(\\w+(?: __far)? \\*+\\)" + re::escape(local_text(a.name)) + "\\)");
                bool after_offset = false, whole = false;
                // (where DS is stored there in so many words, that is where: SETUPX's VCPEXPLAIN clears the pointer, both words, and one put after the offset's
                // clearing made it DS:0, not null)
                const re::Regex& SEGMENT = re::rx("(?<![\\w.])" + re::escape(local_text(a.name)) + "\\s*\\+\\s*0x" + pyx(atb) + "\\)");
                const bool said = std::any_of(nodes.begin(), nodes.end(), [&](const auto& np) {
                    const X x = at(np.e, "node") == "ExprStmt" && seen.count(id(np.e)) ? X(at(np.e, "expr")) : X();
                    if (x.get("node") != "Assign" || py::truthy(x.get("op")) || !SEGMENT.search(expr(at(x, "target")))) return false;
                    const std::string value = py::strip(expr(at(x, "value")));
                    const auto known = now->f.segment_values.find(value);
                    return value == "unaff_DS" || value == "codebreaker_ds()" || (known != now->f.segment_values.end() && known->second == "codebreaker_ds()");
                });
                if (said) break;
                for (auto& np : nodes) {
                    const X& e = np.e;
                    if (at(e, "node") != "ExprStmt" || !seen.count(id(e))) continue;
                    const X x = at(e, "expr");
                    if (x.get("node") != "Assign" || py::truthy(x.get("op"))) continue;
                    if (atb == 2 && four_bytes(at(x, "target").get("type")) && FIRST.fullmatch(py::strip(expr(at(x, "target"))))) {
                        whole = true;
                        break;
                    }
                    if (((atb - 2) % elem == 0 || expr(at(x, "target")).find('+') != std::string::npos) && OFF.search(expr(at(x, "target")))) {
                        // (not where the pointer is stored whole, its segment with it, nor after a store through it: SETUPX's 2:8348 clears a far pointer,
                        // `xStack_e = 0`, and with DS put after it, or before the first call, it was never null)
                        const X t = at(x, "target");
                        if (four_bytes(t.get("type"))) {
                            whole = true;
                            break;
                        }
                        if (t.get("node") == "Unary" && t.get("op") == "*" && at(t, "x").get("node") == "Name" && four_bytes(at(t, "x").get("type"))) continue;
                        now->after[id(e)].push_back(store);
                        after_offset = true;
                    }
                }
                if (whole) break;
                if (after_offset) {
                    made.insert(store);
                    break;
                }
            }
            X best;
            for (auto& np : nodes) {
                const X& e = np.e;
                auto kit = keys.find(id(e));
                if (kit == keys.end() || !at_of.count(id(kit->second)) || !seen.count(id(e))) continue;
                const X& k = kit->second;
                bool hit;
                std::string* shown = now->shown.get(id(e));
                if (shown) hit = calls_with(*shown, a.name);
                else if (at(e, "node") == "Call") {
                    hit = false;
                    if (py::truthy(e.get("args")))
                        for (auto& x : e.get("args").seq())
                            if (calls_with("f(" + expr(x) + ")", a.name)) {
                                hit = true;
                                break;
                            }
                } else
                    continue;
                if (hit && (best.is_none() || at_of[id(k)] < at_of[id(best)])) best = k;
            }
            if (!best.is_none()) {
                now->before[id(best)].push_back(store);
                made.insert(store);
            }
            break;
        }
        if (!hit_arr) region = far_record(lv, region, place, ss, nodes, reg, pls);
    }
    if (region != lv.region) now->locals_text = region;
}

// A near pointer that holds places in the frame and nothing else is read and written through the stack segment, in a library, whose SS is not its DS
// (SYSDETMG's 4:232A walks a table of four words it made in its frame, `mov ax, ss:[bx]`; its C read the data segment). A pointer that can be declared
// far is (frame_pointers_far); this is for the others: one kept in the frame itself, which has its two bytes there, and one that steps through a structure.
namespace {
std::string raw_now(const X& x);
void frame_pointers_through_ss(Nodes& nodes, const std::set<std::string>& arrays) {
    std::set<std::string> frame, pointers;   // (what has a place in the frame; the pointers to data)
    std::set<std::string> fars;              // (the far ones among them: a near one may be set from one, `pcVar8 = pcVar7 + 1`)
    for (const X& v : now->locals) {
        const std::string n = sym_name_of(v).value_or(std::string());
        const X t = v.get("type");
        if (n.empty() || !t.is_dict()) continue;
        frame.insert(n);
        if (t.get("kind") != "ptr") continue;
        const std::string d = decl_now(v);
        if (py::startswith(d, "code")) continue;
        if (now->far.count(n) != 0 || is_far(t)) fars.insert(n);
        else if (d.find("__") != std::string::npos) continue;
        pointers.insert(n);
    }
    for (const X& p : stmts(now->doc.get("params"))) frame.insert(param_name(p));
    const auto star = [](const X& e) { return e.get("node") == "Unary" && e.get("op") == "*" && !py::truthy(e.get("postfix")); };
    std::set<Id> here;   // the uses of a pointer that holds something else elsewhere, at which it holds a place in the frame
    // Whether `e` is a place in the frame, the pointers of `held` holding one.
    std::function<bool(const X&, const std::set<std::string>&)> placed = [&](const X& e, const std::set<std::string>& held) -> bool {
        const X node = e.is_none() ? X() : e.get("node");
        // (`&p->field_0x8`, a place between the fields, written already as so many bytes past p: SYSDETMG's sub_5_8EFA stored its range's end through DS)
        if (!e.is_none()) {
            if (const auto gap = now->gap_base.find(id(e)); gap != now->gap_base.end()) return placed(gap->second, held);
            // (... and past a record that is a local: NETDI's 36:15F8 clears a table of its frame, `rep stosw` with ES = SS, and its C cleared DS's bytes)
            if (now->gap_local.count(id(e)) != 0) return true;
        }
        // (a name written as a place in a buffer of the frame, `(*(char * *)((uint1 *)acStack_10a + 0x100))`, is the variable still: NETDI's 8:1034)
        if (e.is_none() || (in_whole(e) && node != "Name")) return false;
        if (node == "Name" && !field_sym(e) && fars.count(name_of(e)) != 0) return held.count(name_of(e)) != 0;   // (whatever is said of its segment)
        if ((mark(e) == "_far" && node != "Cast") || mark(e) == "_ds") return false;
        if (node == "Paren") return placed(at(e, "x"), held);
        if (node == "Cast") {
            const std::string t = cast_type(e);
            return ((py::endswith(t, "*") && (t.find("__") == std::string::npos || is_far(e.get("type")) || mark(e) == "_far")) || t == "int2" || t == "uint2") && placed(at(e, "x"), held);
        }
        if (node == "Name") return !field_sym(e) && (held.count(name_of(e)) != 0 || arrays.count(name_of(e)) != 0 || here.count(id(e)) != 0);
        if (node == "Binary" && e.get("op") == "+") return placed(at(e, "left"), held) || placed(at(e, "right"), held);
        if (node == "Binary" && e.get("op") == "-") return placed(at(e, "left"), held) && !placed(at(e, "right"), held);
        if (node != "Unary" || e.get("op") != "&" || py::truthy(e.get("postfix"))) return false;
        for (X x = at(e, "x");;) {
            const X kind = x.get("node");
            X next;
            if (in_whole(x) && kind != "Name") return false;   // (a name written as its place in the packed frame is the local still: SETUPX's 22:46C6)
            if (kind == "Paren") next = at(x, "x");
            else if (kind == "Select") next = at(x, "obj");
            else if (kind == "Index") {
                next = at(x, "arr");
                if (placed(next, held)) return true;
                if (next.get("type").get("kind") == "ptr") return false;
            } else if (star(x)) return placed(at(x, "x"), held);
            else return kind == "Name" && !field_sym(x) && frame.count(name_of(x)) != 0;
            x = next;
        }
    };
    std::map<std::string, std::vector<X>> sets;
    for (const auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") == "Unary" && e.get("op") == "&" && at(e, "x").get("node") == "Name") pointers.erase(name_of(at(e, "x")));   // (set elsewhere)
        if (at(e, "node") != "Assign" || at(e, "target").get("node") != "Name" || field_sym(at(e, "target"))) continue;
        const std::string n = name_of(at(e, "target"));
        const X op = e.get("op");
        if (in_whole(e)) pointers.erase(n);
        else if (!py::truthy(op)) sets[n].push_back(at(e, "value"));
        else if (op != "+" && op != "-" && op != "+=" && op != "-=") pointers.erase(n);
    }
    std::set<std::string> held;   // (from what is set to a place in the frame itself, on to what is set from that)
    for (bool more = true; more;) {
        more = false;
        for (const std::string& n : pointers)
            if (held.count(n) == 0 && sets.count(n) != 0 && std::any_of(sets[n].begin(), sets[n].end(), [&](const X& v) { return placed(v, held); })) more = held.insert(n).second;
    }
    for (bool more = true; more;) {
        more = false;
        for (const std::string& n : std::set<std::string>(held))
            if (!std::all_of(sets[n].begin(), sets[n].end(), [&](const X& v) { return placed(v, held); })) more = held.erase(n) != 0;
    }
    // One variable for several pointers, some to the data: asked of each use by the assignments that reach it. (NETDI's 36:3148 puts three texts together in its
    // frame, and its C took the end of the first in DS: the variable had walked a text of the data before)
    {
        std::map<std::string, Reaching> reach;
        for (const std::string& n : pointers)
            if (held.count(n) == 0 && fars.count(n) == 0 && sets.count(n) != 0)
                if (Reaching r = reaching(now->doc.get("body"), n); !r.escapes) reach.emplace(n, std::move(r));
        std::map<Id, X> made;   // the assignments, with what each leaves: a value, or the variable itself moved on
        for (const auto& np : nodes) {
            const X& e = np.e;
            const std::string kind = node_kind(e);
            const X to = kind == "Assign" ? at(e, "target") : kind == "Unary" && (e.get("op") == "++" || e.get("op") == "--") ? at(e, "x") : X();
            if (to.is_none() || to.get("node") != "Name" || field_sym(to) || reach.count(name_of(to)) == 0) continue;
            made.emplace(id(e), kind == "Assign" && !py::truthy(e.get("op")) ? at(e, "value") : to);
        }
        for (const auto& [n, r] : reach)
            for (const auto& [use, from] : r.uses) here.insert(use);
        // (all of them to begin with, then without each one that something else reaches, until none goes: a pointer moved on in a loop is reached by itself)
        for (bool more = true; more;) {
            more = false;
            std::set<Id> placed_by;
            for (const auto& [e, value] : made)
                if (placed(value, held)) placed_by.insert(e);
            for (const auto& [n, r] : reach)
                for (const auto& [use, from] : r.uses)
                    if (here.count(use) != 0 && (from.empty() || !std::all_of(from.begin(), from.end(), [&](const Id d) { return placed_by.count(d) != 0; }))) more = here.erase(use) != 0;
        }
    }
    // (a place at a fixed distance from a local is the local's to the compiler, whatever the function; one at an index worked out is not, held or no:
    // SYSDETMG's 4:3096 reads `*(xunknown4 *)(&xStack_16 + iVar4 * 2)`, a table of two far pointers)
    const std::function<bool(const X&)> varies = [&](const X& x) -> bool {
        const std::string kind = node_kind(x);
        if (kind == "Lit") return false;
        if (kind == "Name") return arrays.count(name_of(x)) == 0;
        if (kind == "Paren" || kind == "Cast") return varies(at(x, "x"));
        if (kind == "Binary") return varies(at(x, "left")) || varies(at(x, "right"));
        if (kind != "Unary" || x.get("op") != "&") return true;
        X of = at(x, "x");
        while (node_kind(of) == "Select" || node_kind(of) == "Paren" || node_kind(of) == "Index") {
            if (node_kind(of) == "Index" && varies(at(of, "index"))) return true;
            of = X(at(of, node_kind(of) == "Select" ? "obj" : node_kind(of) == "Index" ? "arr" : "x"));
        }
        return node_kind(of) != "Name";
    };
    // One made far, `pcVar1 = pcVar9` with pcVar1 far, has SS for its segment: the compiler gives a near pointer DS (NETDI's 35:0D48 and 35:0228 copy strings
    // within their frames).
    // (one that was in a far pointer that holds places in the frame alone is one still: NETDI's 39:24C2 reads WININIT.INI's lines into its frame through
    // a far pointer, steps it as a near one and puts it back, and wrote the second character in DS at that offset)
    const auto kept = [&](const X& x) { return x.get("node") == "Name" && !field_sym(x) && (held.count(name_of(x)) != 0 || here.count(id(x)) != 0) && fars.count(name_of(x)) == 0; };
    // (a far one moved on, `pcVar13 + 1`, keeps its own segment)
    const std::function<bool(const X&)> own_segment = [&](const X& x) -> bool {
        const std::string kind = node_kind(x);
        if (kind == "Paren") return own_segment(at(x, "x"));
        if (kind == "Binary") return own_segment(at(x, "left")) || own_segment(at(x, "right"));
        return kind == "Name" && !field_sym(x) && fars.count(name_of(x)) != 0;
    };
    const auto through_ss = [](const X& e, const X& name, const std::string& far) {
        const auto place = now->whole.find(id(name));
        const std::optional<Rewrite> before = place != now->whole.end() ? std::optional<Rewrite>(place->second) : std::nullopt;   // (its place in a buffer, or already cast)
        now->whole[id(e)] = [name, far, before](const X&) {
            std::string near = before ? (*before)(name) : local_text(name_of(name));
            if (py::startswith(near, "(" + far + ")")) near = near.substr(far.size() + 2);
            return "((" + far + ")MK_FP(codebreaker_ss(), " + near + "))";
        };
        now->mut++;
    };
    for (const auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") == "Cast" && !in_whole(e) && is_far(e.get("type")) && kept(at(e, "x"))) through_ss(e, at(e, "x"), type_text(e.get("type"), "", true));
        if (at(e, "node") != "Assign" || in_whole(e) || py::truthy(e.get("op"))) continue;
        const X to = at(e, "target"), value = at(e, "value");
        // (a place worked out from a local's too: `piVar3 = aiStack_18 + iVar4`, NETDI's 11:0F74 counts up the rest of its table through piVar3)
        if (!kept(value) && !in_whole(value) && !is_far(value.get("type")) && mark(value) != "_far" && !own_segment(value) && node_kind(value) != "Name" && placed(value, held) && varies(value) && to.get("node") == "Name" &&
            !field_sym(to) && (is_far(to.get("type")) || now->far.count(name_of(to)) != 0)) {
            const std::string far = type_text(to.get("type"), "", true);
            rewrite(value, [far](const X& x) { return "((" + far + ")MK_FP(codebreaker_ss(), " + raw_now(x) + "))"; });
            continue;
        }
        if (!kept(value)) continue;
        if (to.get("node") == "Name" && !field_sym(to) && (is_far(to.get("type")) || now->far.count(name_of(to)) != 0)) through_ss(at(e, "value"), at(e, "value"), type_text(to.get("type"), "", true));
    }
    const ParentMap parent = parents(nodes);
    // Whether L2 says the machine's read or write at `e`, or of a member of what is there, was in SS (docs/design/l2.md, "Reads and writes"): nothing where it
    // was through a far pointer, or no read of its own.
    const auto stated = [&](X e) -> std::optional<bool> {
        while (e.is_dict()) {
            if (const ir::Access* a = e.access()) {
                if (a->space != ir::AddressSpace::Near || !a->segment) return std::nullopt;
                const auto* reg = std::get_if<ir::SegmentRegister>(&*a->segment);
                return reg != nullptr && *reg == ir::SegmentRegister::Ss;
            }
            const X up = parent_of(parent, e);
            if (!up.is_dict()) break;
            const std::string kind = node_kind(up);
            if (kind != "Paren" && !(kind == "Select" && id(at(up, "obj")) == id(e)) && !(kind == "Index" && id(at(up, "arr")) == id(e) && e.get("type").get("kind") == "array")) break;
            e = up;
        }
        return std::nullopt;
    };
    for (const auto& np : nodes) {
        const X& e = np.e;
        X p;
        if (at(e, "node") == "Index") p = at(e, "arr");
        else if (e.is_dict() && star(e)) p = at(e, "x");
        if (p.is_none() || in_whole(e) || (in_whole(p) && p.get("node") != "Name")) continue;
        const std::optional<bool> ss = stated(e);
        // (`(&x)[i]`: the compiler takes the address of a local for one in DS)
        if (ss ? !*ss || !(varies(p) || (node_kind(e) == "Index" && node_kind(node_kind(p) == "Paren" ? X(at(p, "x")) : p) == "Unary")) : !placed(p, held) || (held.empty() && here.empty() && !varies(p))) continue;
        // (not a frame's array itself, which the compiler reads through ss; nor what only makes an address of it, `&p->f_2`)
        const X base = p.get("node") == "Paren" ? at(p, "x") : p;
        if (base.get("node") == "Name" && ((!ss && held.count(name_of(base)) == 0 && here.count(id(base)) == 0) || fars.count(name_of(base)) != 0 || now->far.count(name_of(base)) != 0)) continue;
        // (written far where it is marked so; its type may be the core's, whose pointers are four bytes once their segment is joined to them)
        if (ss && mark(p) == "_far") continue;
        X up = parent_of(parent, e);
        while (up.is_dict() && (up.get("node") == "Select" || up.get("node") == "Paren" || (up.get("node") == "Index" && up.get("arr").get("type").get("kind") == "array"))) up = parent_of(parent, up);
        if (up.is_dict() && up.get("node") == "Unary" && up.get("op") == "&" && !py::truthy(up.get("postfix"))) continue;
        const std::string t = p.get("node") == "Cast" ? cast_type(p) : ss && base.get("node") == "Cast" ? cast_type(base) : type_text((ss ? base : p).get("type"));
        if (!py::endswith(t, "*") || t.find("__") != std::string::npos || py::startswith(t, "code")) continue;
        const std::string to = t.substr(0, t.size() - 1);
        if (const auto place = now->whole.find(id(p)); place != now->whole.end()) {
            place->second = [to, shown = place->second](const X& x) { return "((" + to + "__based(__segname(\"_STACK\")) *)" + shown(x) + ")"; };
            now->mut++;
            continue;
        }
        rewrite(p, [to](const X& x) { return "((" + to + "__based(__segname(\"_STACK\")) *)" + raw_now(x) + ")"; });
    }
}
}  // namespace
void p_stack_segment_stores(Nodes& nodes, const std::set<std::string>& arrays) {
    if (now->f.stack_apart) frame_pointers_through_ss(nodes, arrays);
    segment_stores(nodes, "ss");
    segment_stores(nodes, "ds");
}

// The locals a loop walks from, with how many elements it goes over, by the pointer that walks: `p = &x; for (i = 0xc; i != 0; i = i + -1) { q = p; p = p + 1;
// *q = 0; }`, a `rep stosw` over a record of the frame (SETUPX's CTLGETLDDPATH clears 24 bytes of the one it hands CTLGETLDD).
struct Walked {
    std::string local, pointer;
    int64_t count;
    bool value;   // (from what the local holds, which is a place in the frame only where the local is an array)
};
static std::vector<Walked> walked_locals(const Nodes& nodes) {
    static const re::Regex START("(\\w+) = (0x[0-9a-f]+|\\d+)");
    std::vector<Walked> out;
    const auto assigned = [](const X& s) { return s.get("node") == "ExprStmt" && s.get("expr").get("node") == "Assign" && !py::truthy(s.get("expr").get("op")) ? s.get("expr") : X(); };
    const auto plain = [](X e) {
        while (e.get("node") == "Paren" || e.get("node") == "Cast") e = e.get("x");
        return e;
    };
    const auto look = [&](const X& list) {
        const std::vector<X> ss = stmts(list);
        for (size_t k = 1; k < ss.size(); k++) {
            const X& loop = ss[k];
            if (!loop.is_dict() || loop.get("node") != "For") continue;
            X init = loop.get("init"), update = loop.get("update");
            if (init.is_list() && init.size() == 1) init = init[0];
            if (update.is_list() && update.size() == 1) update = update[0];
            if (init.get("node") == "ExprStmt") init = init.get("expr");
            if (update.get("node") == "ExprStmt") update = update.get("expr");
            if (init.get("node") != "Assign" || update.get("node") != "Assign") continue;
            const re::Match m = START.fullmatch(py::strip(expr(init)));
            if (!m) continue;
            const std::string i = m.group(1);
            if (py::strip(expr(loop.get("cond"))) != i + " != 0" || (py::strip(expr(update)) != i + " = " + i + " + -1" && py::strip(expr(update)) != i + " = " + i + " - 1")) continue;
            std::set<std::string> stepped;   // once each time round, by one
            for (auto& s : stmts(loop.get("body"))) {
                const X a = assigned(s);
                if (a.is_none() || a.get("target").get("node") != "Name") continue;
                const std::string n = name_of(a.get("target"));
                if (py::strip(expr(a.get("value"))) == n + " + 1" && !stepped.insert(n).second) stepped.erase(n);
            }
            for (size_t b = k; b-- > 0;) {
                const X a = assigned(ss[b]);
                if (a.is_none()) break;
                const X target = a.get("target"), from = plain(a.get("value"));
                if (target.get("node") != "Name" || !stepped.count(name_of(target))) continue;
                const int64_t count = py::int_parse(m.group(2), 0);
                if (from.get("node") == "Name") out.push_back({name_of(from), name_of(target), count, true});   // (an array is its address)
                if (from.get("node") != "Unary" || from.get("op") != "&") continue;
                X x = plain(from.get("x"));
                if (x.get("node") == "Index" && x.get("index").get("node") == "Lit" && lit(x.get("index")) == "0") x = plain(x.get("arr"));
                if (x.get("node") == "Name") out.push_back({name_of(x), name_of(target), count, false});
            }
        }
    };
    look(now->doc.get("body"));
    for (auto& np : nodes)
        for (const char* part : {"body", "then", "orelse", "stmts"})
            if (np.e.get(part).is_list()) look(np.e.get(part));
    return out;
}

// The locals (not arrays) a pointer starts at and steps on from, until what it reads says to stop: their name -> the bytes of a step. How far it goes the
// loop does not say.
static std::map<std::string, int64_t> open_walks(const Nodes& nodes, const std::string& declared) {
    static const re::Regex FIELD("(?:\\([^()]*\\))*\\(*&(\\w+)->\\w*?_?([0-9a-f]+)\\)*");   // (`(s *)&p->f_14`, the record's next: NETDI's 36:15F8)
    std::map<std::string, int64_t> bytes;
    static const re::Regex STEP("(\\w+) \\+ (0x[0-9a-f]+|\\d+)"), START("(?:\\([^()]*\\))*\\(*&(\\w+)\\)*|(?:\\([^()]*\\))*CONCAT22\\(\\w+,\\s*&(\\w+)\\)");
    std::map<std::string, std::set<std::string>> starts;
    std::map<std::string, int64_t> steps;
    for (auto& np : nodes) {
        const X& a = np.e;
        if (a.get("node") != "Assign" || py::truthy(a.get("op")) || a.get("target").get("node") != "Name") continue;
        const std::string pointer = name_of(a.get("target")), value = py::strip(expr(a.get("value")));
        if (const re::Match s = START.fullmatch(value)) starts[pointer].insert(s.has(1) ? s.group(1) : s.group(2));
        if (const re::Match s = STEP.fullmatch(value); s && s.group(1) == pointer) steps[pointer] = py::int_parse(s.group(2), 0);
        if (const re::Match s = FIELD.fullmatch(value); s && s.group(1) == pointer) bytes[pointer] = py::int_parse(s.group(2), 16);
    }
    std::map<std::string, int64_t> out;
    for (const auto& [pointer, step] : steps) {
        const auto from = starts.find(pointer);
        if (from == starts.end()) continue;
        const re::Match p = re::rx("(?m)^  (\\w+?)(\\d)?\\s*(?:__far\\s*)?(\\*+)\\s*" + re::escape(pointer) + ";").search(declared);
        if (!p) continue;
        const int64_t each = p.group(3).size() > 1 ? 2 : p.has(2) ? elem_of_width(p.group(2), 2) : elem16(p.group(1));
        for (const std::string& local : from->second) out[local] = std::max(out[local], step * each);
    }
    for (const auto& [pointer, step] : bytes)
        if (const auto from = starts.find(pointer); from != starts.end())
            for (const std::string& local : from->second) out[local] = std::max(out[local], step);
    return out;
}

// The locals a variable is set to, by themselves, and whether to their address: `p = &x`, `p = &x[0]`; `p = x`, an array's address too (which of them are
// arrays their declarations say: the name's own type may be the pointer it is used as).
static std::map<std::string, bool> kept_places(const Nodes& nodes) {
    std::map<std::string, bool> out;
    const auto plain = [](X e) {
        while (e.get("node") == "Paren" || e.get("node") == "Cast") e = e.get("x");
        return e;
    };
    for (const auto& np : nodes) {
        const X& a = np.e;
        if (a.get("node") != "Assign" || py::truthy(a.get("op")) || a.get("target").get("node") != "Name") continue;
        X from = plain(a.get("value"));
        const bool address = from.get("node") == "Unary" && from.get("op") == "&";
        if (address) from = plain(from.get("x"));
        if (address && from.get("node") == "Index" && from.get("index").get("node") == "Lit" && lit(from.get("index")) == "0") from = plain(from.get("arr"));
        if (from.get("node") == "Name") out[name_of(from)] |= address;
    }
    return out;
}

// The locals set to a number by themselves, or an array's first element, and the number: `x = 0x1e`, `x[0] = 0x1e`.
static std::map<std::string, std::int64_t> numbers_set(const Nodes& nodes) {
    std::map<std::string, std::int64_t> out;
    for (const auto& np : nodes) {
        const X& a = np.e;
        if (a.get("node") != "Assign" || py::truthy(a.get("op"))) continue;
        X target = a.get("target");
        if (target.get("node") == "Index" && target.get("index").get("node") == "Lit" && lit(target.get("index")) == "0") target = target.get("arr");
        if (target.get("node") != "Name") continue;
        X value = a.get("value");
        while (value.get("node") == "Paren" || value.get("node") == "Cast") value = value.get("x");
        if (value.get("node") == "Lit" && value.get("value").is_int()) out.emplace(name_of(target), value.get("value").as_int());
    }
    return out;
}

void p_buffer_fields(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex LOCAL16("(?m)^  (\\w+?)(\\d)?(\\s+__(?:far|near32)\\s*\\*+\\s*|\\s*\\*+\\s*|\\s+)(\\w*Stack_([0-9a-f]+))( \\[(\\d+)\\])?;\\s*$");
    std::vector<X> locs = live_locals();
    if (locs.empty()) return;
    Locals lv(nodes, locs);
    std::string before = lv.region;
    std::string region = before;
    auto replace = [&](const std::string& o, const std::string& n) { region = py::replace(region, o, n, 1); };
    struct D {
        int64_t off, size;
        bool is_array;
        std::string line, typ;
    };
    // (a record's size is what the decompiler found, not what the last digit of its name says: `s_sub_4_51A8_puStack_20` is four bytes)
    std::map<std::string, int64_t> records;
    const auto record_size = [](const X& t) { return t.get("kind") == "record" && t.get("size").is_int() ? t.get("size").as_int() : 0; };
    for (const X& v : locs) {
        X t = dict_or_empty(v.get("type"));
        if (t.get("kind") == "array") t = dict_or_empty(t.get("elem"));
        if (const int64_t n = record_size(t); n > 0) records[loc_name(v)] = n;
    }
    std::map<std::string, int64_t> record_types;   // (by the type's name, as declared)
    const auto elem_size = [&](const std::string& typ) {
        const auto it = record_types.find(py::strip(typ));
        return it == record_types.end() ? elem16(typ) : it->second;
    };
    std::vector<std::pair<std::string, D>> decl;
    auto dfind = [&](const std::string& n) -> D* {
        for (auto& x : decl)
            if (x.first == n) return &x.second;
        return nullptr;
    };
    auto dset = [&](const std::string& n, const D& d) {
        D* x = dfind(n);
        if (x) *x = d;
        else decl.push_back({n, d});
    };
    auto dpop = [&](const std::string& n) {
        for (size_t k = 0; k < decl.size(); k++)
            if (decl[k].first == n) {
                decl.erase(decl.begin() + k);
                return;
            }
    };
    for (auto& mm : LOCAL16.finditer(region)) {
        std::string typ = mm.group(1), width = mm.has(2) ? mm.group(2) : "", stars = py::strip(mm.has(3) ? mm.group(3) : ""), name = mm.group(4),
                    off = mm.group(5), count = mm.has(7) ? mm.group(7) : "";
        // (a far pointer -- `char __far *_pcStack_e`, Windows 1.01 NOTEPAD's -- is four bytes: inside a buffer's bytes it is folded into the buffer too)
        const auto record = stars.empty() ? records.find(name) : records.end();
        if (record != records.end()) record_types[typ + width] = record->second;
        int64_t elem = stars.find("__far") != std::string::npos || stars.find("__near32") != std::string::npos ? 4 : !stars.empty() ? 2 : record != records.end() ? record->second : !width.empty() ? elem_of_width(width, 2) : elem16(typ);
        int64_t size = !count.empty() ? py::int_parse(count, 10) * elem : elem;
        dset(name, {py::int_parse(off, 16), size, !count.empty(), mm.group(0), typ + width + (stars.empty() ? "" : " " + stars)});
    }
    std::vector<std::pair<int64_t, int64_t>> open;   // (where a pointer steps on from a local, and by how much)
    for (const auto& [name, step] : open_walks(nodes, before)) {
        if (const D* d = dfind(name); d && !d->is_array) open.push_back({d->off, step});
    }
    std::set<std::string> walked;
    // A local used wider than it is -- `_iStack_6 = CONCAT22(dx, iStack_6)`, a far pointer's two words kept in iStack_6 and iStack_4 (SETUPX's 4:4968) -- is as
    // long as that: what lies in it is part of it (the two words apart, the compiler laid them out where it liked), and the wide use reads it through
    // its address.
    const auto widen = [&](const std::string& whole, const std::string& name, int64_t within) {
        const auto used = lv.occurs(whole);
        const D* found = dfind(name);
        if (used.empty() || !found) return;
        const D d = *found;
        const X ty = used[0].first.get("type");
        const std::string kind = py::truthy(ty) ? py::str_of(ty.get("kind")) : std::string(), named = py::truthy(ty) ? py::str_of(ty.get("name")) : std::string();
        const bool word = kind == "i16" || kind == "u16" || (kind == "class" && named == "xunknown2");
        const std::string wide = word ? (kind == "u16" ? "uint2" : "int2") : kind == "u32" ? "uint4" : "int4";
        int64_t need = within + (word ? 2 : 4);
        if (d.size <= 0 || need > d.off) return;
        const int64_t elem = d.is_array ? elem_size(d.typ) : d.size;
        std::string arr = name;
        if (d.size < need) {
            if (!d.is_array) arr = "a" + name;
            if (arr != name && dfind(arr)) return;
            // what lies in it is part of it, a buffer of its own too (and it reaches as far as the last of them)
            std::vector<std::pair<std::string, D>> parts;
            for (bool more = true; more;) {
                more = false;
                for (const auto& [part, pd] : decl) {
                    if (part == name || pd.off > d.off || pd.off <= d.off - need || std::any_of(parts.begin(), parts.end(), [&](const auto& p) { return p.first == part; })) continue;
                    parts.push_back({part, pd});
                    need = std::max(need, d.off - pd.off + pd.size);
                    more = true;
                }
            }
            const int64_t count = (need + elem - 1) / elem;
            const std::string line = d.is_array ? resized(d.line, count) : "  " + d.typ + " " + arr + " [" + std::to_string(count) + "];";
            replace(d.line, line);
            if (!d.is_array) {
                lv.rename(name, [arr]() { return local_text(arr) + "[0]"; });
                dpop(name);
            }
            for (const auto& [part, pd] : parts) {
                const std::string t = pd.typ.empty() ? "int2" : pd.typ;
                const int64_t at_byte = d.off - pd.off;
                const bool array = pd.is_array;
                replace(pd.line, "");
                lv.rename(part, [t, arr, at_byte, array]() {
                    return std::string(array ? "((" : "(*(") + pops(t + " *") + ")((uint1 *)" + local_text(arr) + " + 0x" + pyx(at_byte) + "))";
                });
                dpop(part);
            }
            dset(arr, {d.off, elem * count, true, line, d.typ});
            walked.insert(arr);
        }
        const bool array = d.is_array || arr != name;
        lv.rename(whole, [arr, wide, array, within]() {
            const std::string from = (array ? "" : "&") + local_text(arr);
            return "(*(" + wide + " *)" + (within ? "((uint1 *)" + from + " + 0x" + pyx(within) + ")" : from) + ")";
        });
    };
    for (const auto& [name, d] : std::vector<std::pair<std::string, D>>(decl)) {
        const std::string whole = "_" + name;
        if (py::startswith(name, "_")) continue;
        if (dfind(whole)) {   // (a far pointer far_locals declared for it: its two words, where they are set or read alone, are its halves)
            if (dfind(whole)->off != d.off || dfind(whole)->size != 4) continue;
            for (const auto& [part, pd] : std::vector<std::pair<std::string, D>>(decl)) {
                const int64_t at_byte = d.off - pd.off;
                if (part == whole || pd.is_array || at_byte < 0 || at_byte + pd.size > 4 || pd.size <= 0 || lv.addressed(part)) continue;
                const std::string t = pd.typ.empty() ? "int2" : pd.typ;
                replace(pd.line, "");
                lv.rename(part, [t, whole, at_byte]() {
                    return "(*(" + pops(t + " *") + (at_byte ? ")((uint1 *)&" + local_text(whole) + " + 0x" + pyx(at_byte) + "))" : ")&" + local_text(whole) + ")");
                });
                dpop(part);
            }
            continue;
        }
        widen(whole, name, 0);
    }
    // (the same where no local begins there: `stack0xfff8`, a long over the last word of aiStack_a and the first of axStack_6 -- SETUPX's 4:4048)
    for (const auto& [n, place] : lv.unnamed) {
        for (const auto& [name, d] : std::vector<std::pair<std::string, D>>(decl)) {
            if (d.off < place || place <= d.off - d.size || d.typ.find("__far") != std::string::npos) continue;
            widen(n, name, d.off - place);
            break;
        }
    }
    // A record that says its own size: its first field is set to a number, and that many bytes from it are in the frame (Windows' `cbSize`).
    std::vector<std::pair<int64_t, int64_t>> sized;   // (its place and its end)
    for (const auto& [name, bytes] : numbers_set(nodes)) {
        const D* const d = dfind(name);
        constexpr std::int64_t kSmallest = 8, kSavedBp = 2;
        if (!d || d->size < 2 || bytes < kSmallest || bytes <= d->size || bytes > d->off - kSavedBp || !lv.passed(name) || !(d->is_array || lv.addressed(name))) continue;
        sized.push_back({d->off, d->off - bytes});
    }
    // A local a loop walks from is as long as the loop goes: what lies in that is part of it, and what is just before it (the record's first word, set
    // beside the loop) one record with it, where its address is passed on. Kept as locals of their own, the compiler laid them out where it liked, and the loop
    // wrote over the others, the saved registers and the return address.
    for (const Walked& w : walked_locals(nodes)) {
        const D* found = dfind(w.local);
        if (!found) continue;
        const D d = *found;
        if (w.value && !d.is_array) continue;
        const re::Match p = re::rx("(?m)^  (\\w+?)(\\d)?\\s*(?:__far\\s*)?\\*+\\s*" + re::escape(w.pointer) + ";").search(before);
        if (!p) continue;
        const int64_t extent = w.count * (p.has(2) ? elem_of_width(p.group(2), 2) : elem16(p.group(1)));
        if (extent <= d.size || extent > d.off || d.size <= 0) continue;
        // (an array taken for shorter than the loop, whose other fields are set by themselves after it: SETUPX's 22:00B2 clears 13 words from axStack_3c [10], and
        // its word before that, whose address it keeps, is the record's first)
        if (d.is_array) {
            const int64_t elem = elem_size(d.typ), n = elem > 0 ? (extent + elem - 1) / elem : 0;
            if (n == 0) continue;
            const std::string longer = resized(d.line, n);
            replace(d.line, longer);
            dset(w.local, {d.off, n * elem, true, longer, d.typ});
            walked.insert(w.local);
            continue;
        }
        const int64_t count = (extent + d.size - 1) / d.size;
        const std::string arr = "a" + w.local, line = "  " + d.typ + " " + arr + " [" + std::to_string(count) + "];";
        if (dfind(arr)) continue;
        replace(d.line, line);
        lv.rename(w.local, [arr]() { return local_text(arr) + "[0]"; });
        dpop(w.local);
        dset(arr, {d.off, d.size * count, true, line, d.typ});
        walked.insert(arr);
    }
    std::map<int64_t, std::string> by_off;
    for (auto& nd : decl)
        if (!nd.second.is_array) by_off[nd.second.off] = nd.first;
    auto order = decl;
    std::stable_sort(order.begin(), order.end(), [](const std::pair<std::string, D>& a, const std::pair<std::string, D>& b) {
        return -a.second.off < -b.second.off;
    });
    for (auto& nd : order) {
        const std::string& name = nd.first;
        D d = nd.second;
        if (d.is_array || !dfind(name) || !lv.addressed(name)) continue;
        Strs run{name};
        int64_t atb = d.off - d.size;
        while (by_off.count(atb)) {
            const std::string& other = by_off[atb];
            D* od = dfind(other);
            int64_t osize = od ? od->size : 0;
            // (any type of the same width: Windows 1.01 CALC's first triangle for Polygon is a WORD and five ints -- kept apart, the compiler laid
            // them out where it liked and Polygon read three points of other things)
            if (!(osize == d.size && std::find(run.begin(), run.end(), other) == run.end() && od && !od->is_array && !lv.addressed(other))) break;
            run.push_back(other);
            atb -= d.size;
        }
        if (run.size() < 2) continue;
        std::string arr = "a" + name;
        std::string t = d.typ.empty() ? "int2" : d.typ;
        replace(d.line, "  " + t + " " + arr + " [" + std::to_string(run.size()) + "];");
        for (size_t k = 0; k < run.size(); k++) {
            const D* rd = dfind(run[k]);
            const std::string own = rd->typ.empty() ? "int2" : rd->typ;
            if (k) replace(rd->line, "");
            int kk = (int)k;
            if (own == t) lv.rename(run[k], [arr, kk]() { return local_text(arr) + "[" + std::to_string(kk) + "]"; });
            else lv.rename(run[k], [arr, kk, own]() { return "(*(" + pops(own + " *") + ")&" + local_text(arr) + "[" + std::to_string(kk) + "])"; });
            dpop(run[k]);
        }
        dset(arr, {d.off, d.size * (int64_t)run.size(), true, "  " + t + " " + arr + " [" + std::to_string(run.size()) + "];", d.typ});
    }
    // An array of these grows up to the next of them, or to the frame's top, where that is no more than so many bytes.
    constexpr std::int64_t kFrameTop = 2, kLargestGrown = 0x400;
    std::vector<std::pair<std::string, D>> arrays;
    for (auto& nd : decl)
        if (nd.second.is_array && (walked.count(nd.first) || lv.passed(nd.first))) arrays.push_back(nd);
    // A scalar whose address is passed on and whose last byte is just below such an array is the first bytes of one buffer
    // with it: the callee writes through both (SUWIN 6:0664 hands lstrcpyn [bp-398h] for a token of the command line; its
    // first byte was a char of its own, apart from the rest of the buffer, and the copy wrote over the frame). It is kept in
    // the packed frame, at its place, as a field of its own.
    // (nor need the rest be passed on: `char buf[128] = "";` sets the first and clears the others, and lstrcpy is given the first's address -- NETDI's 35:0D48)
    for (auto& nd : decl) {
        const D& d = nd.second;
        const auto follows = [&](const auto& a) { return a.second.is_array && a.second.off == d.off - d.size; };
        // (one whose address is kept, not passed itself, too where a loop clears the rest)
        const bool cleared = std::any_of(decl.begin(), decl.end(), [&](const auto& a) { return follows(a) && walked.count(a.first) != 0; });
        if (d.is_array || !lv.addressed(nd.first) || (!lv.passed(nd.first) && !cleared)) continue;
        const bool below = std::any_of(arrays.begin(), arrays.end(), follows);
        const auto rest = below ? decl.end() : std::find_if(decl.begin(), decl.end(), follows);
        if (rest != decl.end()) arrays.push_back(*rest);
        if (below || rest != decl.end()) arrays.push_back(nd);
        if (below || rest != decl.end()) continue;
        // (or some more of its first bytes set by themselves, each just below the next, up to the array: `buf[0] = '\\'; *(int *)(buf + 1) = ..`, SETUPX's 22:38A4)
        std::vector<std::pair<std::string, D>> run;
        int64_t atb = d.off - d.size, bytes = d.size;
        while (by_off.count(atb) && bytes < 16) {
            const D* od = dfind(by_off[atb]);
            if (!od || od->is_array || od->size <= 0) break;
            run.push_back({by_off[atb], *od});
            atb -= od->size;
            bytes += od->size;
        }
        const auto last = std::find_if(decl.begin(), decl.end(), [&](const auto& a) { return a.second.is_array && a.second.off == atb; });
        if (run.empty() || last == decl.end()) continue;
        const auto held = [&](const std::string& n) { return std::any_of(arrays.begin(), arrays.end(), [&](const auto& a) { return a.first == n; }); };
        if (!held(last->first)) arrays.push_back(*last);
        for (const auto& r : run)
            if (!held(r.first)) arrays.push_back(r);
        if (!held(nd.first)) arrays.push_back(nd);
    }
    // A scalar whose address is passed on, followed in the frame by scalars this function only stores to, is the head of a
    // record the callee reads through that address: SUWIN 8:0FD4 fills {DWORD 0; WORD 1; DWORD buffer} at [bp-0Ch] and hands
    // 8:0000 its address, which reads es:[bx+4] and es:[bx+6]; laid out as three locals, the compiler put them where it
    // liked. They are kept in the packed frame, each at its place. Only where no buffer is passed on: a passed buffer reaches to the
    // frame's top, over such scalars, and fields of their own would cut it short (USER's 42:04F5 hands its RECT to a callee that
    // wrote past it; with the scalars apart its C, run beside the original, returned another dialog).
    const bool buffers_passed = !arrays.empty();
    // (a buffer lower in the frame, that is; one above it is not reached into: SYSDETMG's 5:AB04 hands DMSQUERYIOMEM its record of an address and a length below
    // five buffers of its own)
    std::int64_t lowest_buffer = 0;
    for (const auto& a : arrays) lowest_buffer = std::max(lowest_buffer, a.second.off);
    auto only_stored = [&](const std::string& n) {
        auto occ = lv.occurs(n);
        if (occ.empty()) return false;
        for (auto& ef : occ) {
            if (ef.second != "plain") return false;
            const X& up = parent_of(lv.parent, ef.first);
            if (up.is_none() || up.get("node") != "Assign" || py::truthy(up.get("op")) || !same(at(up, "target"), ef.first)) return false;
        }
        return true;
    };
    auto in_arrays = [&](const std::string& n) {
        return std::any_of(arrays.begin(), arrays.end(), [&](const auto& a) { return a.first == n; });
    };
    // ... and the other way about: the callee fills the record, and this function reads scalars above its head that it never sets itself --
    // NETDI's 10:017C hands 10:0034 [bp-0DCh] and reads [bp-0DAh], [bp-80h], [bp-7Eh] ... of what it left. The callee may write all of the
    // record, so the frame is kept up to its top.
    auto only_read = [&](const std::string& n) {
        auto occ = lv.occurs(n);
        if (occ.empty()) return false;
        for (auto& ef : occ) {
            if (ef.second != "plain") return false;
            X e = ef.first;
            X up = parent_of(lv.parent, e);
            while (!up.is_none() && (up.get("node") == "Select" || up.get("node") == "Paren")) {
                e = up;
                X next = parent_of(lv.parent, up);
                up = next;
            }
            if (up.is_none()) continue;
            if (up.get("node") == "Assign" && same(at(up, "target"), e)) return false;
            if (up.get("node") == "Unary" && (up.get("op") == "&" || up.get("op") == "++" || up.get("op") == "--")) return false;
        }
        return true;
    };
    bool to_the_top = false;
    if (!buffers_passed)
        for (auto& nd : decl) {
            const D& d = nd.second;
            if (d.is_array || in_arrays(nd.first) || !lv.passed(nd.first) || !lv.addressed(nd.first)) continue;
            std::vector<std::pair<std::string, D>> rest;
            int64_t atb = d.off - d.size;
            for (auto& od : order) {
                if (od.second.off > atb || !dfind(od.first)) continue;
                if (od.second.is_array || in_arrays(od.first) || lv.addressed(od.first) || !only_read(od.first)) break;
                rest.push_back({od.first, *dfind(od.first)});
                atb = od.second.off - od.second.size;
            }
            if (rest.empty()) continue;
            arrays.push_back(nd);
            arrays.insert(arrays.end(), rest.begin(), rest.end());
            to_the_top = true;
        }
    for (auto& nd : decl) {
        const D& d = nd.second;
        if (lowest_buffer > d.off || d.is_array || in_arrays(nd.first) || !lv.passed(nd.first) || !lv.addressed(nd.first)) continue;
        std::vector<std::pair<std::string, D>> rest;
        int64_t atb = d.off - d.size;
        while (by_off.count(atb)) {
            const std::string& other = by_off[atb];
            const D* od = dfind(other);
            if (!od || od->is_array || in_arrays(other) || lv.addressed(other) || !only_stored(other)) break;
            rest.push_back({other, *od});
            atb -= od->size;
        }
        if (rest.empty()) continue;
        arrays.push_back(nd);
        arrays.insert(arrays.end(), rest.begin(), rest.end());
    }
    // A text's first bytes set by themselves and then measured from the first (`path[0] = drive; path[1] = ':'; path[2] = '\\'; getcwd(path + 3); .. strlen(path)`,
    // NETDI's 35:2402), and a table of records walked to its empty last one (its 36:15F8): what follows the local a pointer steps on from is one object with it,
    // up to the text's array, the table's up to the frame's top.
    for (const auto& [place, step] : open) {
        const auto first = std::find_if(decl.begin(), decl.end(), [&](const auto& a) { return a.second.off == place && a.second.size > 0; });
        if (first == decl.end()) continue;
        const std::string name = first->first;
        const D d = first->second;
        const bool table = step > 2;
        std::vector<std::pair<std::string, D>> run{{name, d}};
        for (int64_t atb = d.off - d.size; atb > 0;) {
            const auto next = std::find_if(decl.begin(), decl.end(), [&](const auto& a) { return a.second.off == atb && a.second.size > 0; });
            if (next == decl.end()) break;
            run.push_back(*next);
            atb -= next->second.size;
            if (!table && next->second.is_array) break;
        }
        if (run.size() < 2 || (!table && !run.back().second.is_array)) continue;
        for (const auto& r : run)
            if (!in_arrays(r.first)) arrays.push_back(r);
    }
    // A local whose address is kept or passed on, with scalars above it that are set and never read by name: they are read through that address, and are one
    // record with it, with all that lies between (a field may be read by name as well, `style.f_6 = style.f_4 >> 15`), and with what comes next where room is left. USER's 21:17CE makes up the window metrics so where it is given none: apart, its C handed on whatever the frame
    // held, and Windows' scroll bars were 1736h wide.
    const std::map<std::string, bool> kept = kept_places(nodes);
    for (const auto& nd : decl) {
        const D& d = nd.second;
        const auto place = kept.find(nd.first);
        if (d.off <= 0 || lowest_buffer > d.off || ((place == kept.end() || !(place->second || d.is_array)) && !(lv.passed(nd.first) && (d.is_array || lv.addressed(nd.first))))) continue;
        std::vector<std::pair<std::string, D>> rest;
        std::size_t of_record = 0;   // (how many of them, up to the last one never read)
        int64_t atb = d.off - d.size;
        bool last = true;
        for (const auto& od : order) {
            const D* const next = od.first == nd.first ? nullptr : dfind(od.first);
            if (!next || next->off <= 0 || next->off >= d.off) continue;
            if (next->off > atb || next->is_array || lv.addressed(od.first)) {
                last = false;
                break;
            }
            rest.push_back({od.first, *next});
            atb = next->off - next->size;
            if (only_stored(od.first)) of_record = rest.size();
        }
        if (of_record == 0) continue;
        if (of_record < rest.size() && rest[of_record].second.off < rest[of_record - 1].second.off - rest[of_record - 1].second.size) ++of_record;
        if (of_record < rest.size()) last = false;
        rest.resize(of_record);
        // (not where a segment is stored in a room between: the words of a far pointer, which segment_stores puts in a record of their own)
        rest.push_back(nd);
        const auto stored_in_a_room = [&](const std::vector<std::int64_t>& places) {
            return std::any_of(places.begin(), places.end(), [&](std::int64_t place) {
                return place < d.off && place > rest[of_record - 1].second.off &&
                       std::none_of(rest.begin(), rest.end(), [&](const auto& r) { return place <= r.second.off && place > r.second.off - r.second.size; });
            });
        };
        if (stored_in_a_room(now->f.ss_stores) || stored_in_a_room(now->f.ds_stores)) continue;
        for (const auto& r : rest)
            if (!in_arrays(r.first)) arrays.push_back(r);
        if (last) to_the_top = true;
    }
    // A scalar whose address is passed on, with others of any width against it: one record, as those of one width are (above). USER's 16:0CDE sets a far
    // pointer's offset at [bp-0Eh], its selector and a count, a long to the decompiler, and passes the first one's address: apart, the routine it was for
    // took the pointer's selector from whatever lay beside it, and Windows died with a blue screen as it started.
    // (not one a buffer below it grows over, see the sizes given further down; one with a field after it does not: COMMCTRL's 8:56D8 fills a record to draw a
    // column's heading, and its rectangle above that was two longs 26 bytes apart: Device Manager's columns had no headings)
    const auto grown_over = [&](const D& d) {
        const std::pair<std::string, D>* below = nullptr;
        for (const auto& a : arrays)
            if (a.second.off > d.off && (!below || a.second.off < below->second.off)) below = &a;
        if (!below || !below->second.is_array) return false;
        std::int64_t end = kFrameTop;
        for (const auto& a : arrays)
            if (a.second.off < below->second.off) end = std::max(end, a.second.off);
        return below->second.off - end <= kLargestGrown;
    };
    for (const auto& nd : decl) {
        const D& d = nd.second;
        if (d.is_array || d.size <= 0 || grown_over(d) || in_arrays(nd.first) || !lv.addressed(nd.first) || !lv.passed(nd.first)) continue;
        std::vector<std::pair<std::string, D>> run{nd};
        for (int64_t atb = d.off - d.size; atb > 0;) {
            const auto next = std::find_if(decl.begin(), decl.end(), [&](const auto& a) { return a.second.off == atb && a.second.size > 0; });
            if (next == decl.end() || next->second.is_array || in_arrays(next->first) || lv.address_taken(next->first)) break;
            run.push_back(*next);
            atb -= next->second.size;
        }
        if (run.size() > 1) arrays.insert(arrays.end(), run.begin(), run.end());
    }
    // A scalar whose address is passed on, with room after it that nothing names: the first bytes of a buffer the callee fills, up to the next local. NETDI's
    // 5:045E gives IPGetProfileString 40h bytes at [bp-4Ah] and uses the first six by name; of six bytes, the text went over the variables beside it.
    for (auto& nd : decl) {
        const D& d = nd.second;
        if (d.is_array || d.size <= 0 || in_arrays(nd.first) || !lv.addressed(nd.first) || !lv.passed(nd.first)) continue;
        std::vector<std::pair<std::string, D>> run{nd};
        int64_t atb = d.off - d.size;
        const auto at_place = [&](const auto& a) { return a.second.off == atb && a.second.size > 0; };
        for (auto next = std::find_if(decl.begin(), decl.end(), at_place); next != decl.end() && !next->second.is_array && !in_arrays(next->first);
             next = std::find_if(decl.begin(), decl.end(), at_place)) {
            run.push_back(*next);
            atb -= next->second.size;
        }
        const std::pair<std::string, D>* after = nullptr;   // (the first thing past the room)
        bool over = false;
        for (const auto& other : decl) {
            if (std::any_of(run.begin(), run.end(), [&](const auto& r) { return r.first == other.first; }) || other.second.off <= 0) continue;
            if (other.second.off > atb && other.second.off - other.second.size < d.off) over = true;
            if (other.second.off <= atb && (!after || other.second.off > after->second.off)) after = &other;
        }
        constexpr std::int64_t kRoom = 8;   // (less is what the compiler left between two locals)
        if (over || atb - (after ? after->second.off : 0) < kRoom) continue;
        for (const auto& r : run) arrays.push_back(r);
        if (!after) to_the_top = true;
        // (and what lies against that one: SETUPX's 2:7EEA clears its record whole in a loop, up to the segment of the far pointer at its end)
        while (after && !in_arrays(after->first)) {
            arrays.push_back(*after);
            const std::int64_t end = after->second.off - after->second.size;
            const auto next = std::find_if(decl.begin(), decl.end(), [&](const auto& a) { return end > 0 && a.second.off == end && a.second.size > 0; });
            after = next != decl.end() ? &*next : nullptr;
        }
    }
    // All that lies in a record that says its size is of it, whether it is read, set or both: USER's GetMenuString gives a menu item of 1Eh bytes whose last word
    // holds the text's room, set before the call and read after it. Kept apart, the callee wrote the length over the saved SI, and Whiteboard died of it.
    int64_t sized_end = -1;   // (the last one's end, where a field of it that nothing names may lie)
    for (const auto& [place, end] : sized) {
        std::vector<std::pair<std::string, D>> run;
        bool begins = false, whole = true;
        for (const auto& nd : decl) {
            const D& d = nd.second;
            if (d.size <= 0 || d.off <= end || d.off - d.size >= place) continue;
            begins |= d.off == place;
            whole &= d.off <= place && d.off - d.size >= end;
            run.push_back(nd);
        }
        if (!begins || !whole) continue;
        for (const auto& r : run)
            if (!in_arrays(r.first)) arrays.push_back(r);
        sized_end = sized_end < 0 ? end : std::min(sized_end, end);
    }
    for (size_t k = arrays.size(); k-- > 0;)   // (one found by two of these ways is there once)
        if (std::find_if(arrays.begin(), arrays.begin() + k, [&](const auto& x) { return x.first == arrays[k].first; }) != arrays.begin() + k) arrays.erase(arrays.begin() + k);
    if (arrays.empty()) {
        if (region != before) now->locals_text = region;
        return;
    }
    auto afind = [&](const std::string& n) -> D* {
        for (auto& x : arrays)
            if (x.first == n) return &x.second;
        return nullptr;
    };
    // (one that begins inside another is part of it: SYSDETMG's 4:3EDE clears a table of three records whole and steps through their fourth words, and kept beside
    // the table those words were not the table's)
    for (size_t k = arrays.size(); k-- > 0;) {
        const D part = arrays[k].second;
        const std::string own = arrays[k].first;
        const bool inside = std::any_of(arrays.begin(), arrays.end(), [&](const auto& x) {
            return x.first != own && x.second.is_array && x.second.off > part.off && part.off > x.second.off - x.second.size;
        });
        if (inside) arrays.erase(arrays.begin() + k);
    }
    auto snapshot = arrays;
    for (auto& ad : snapshot) {
        const std::string& owner = ad.first;
        D a = *afind(owner);
        if (!a.is_array) continue;   // (a scalar at a buffer's start keeps its size)
        int64_t mx = kFrameTop;
        for (auto& x : arrays)
            if (x.first != owner && x.second.off < a.off) mx = std::max(mx, x.second.off);
        int64_t need = a.off - mx;
        if (a.size < need && need <= kLargestGrown) {
            std::string newline = resized(a.line, (need + elem_size(a.typ) - 1) / elem_size(a.typ));
            replace(a.line, newline);
            *afind(owner) = {a.off, need, true, newline, a.typ};
        }
    }
    auto byname = decl;
    std::sort(byname.begin(), byname.end(), [](const std::pair<std::string, D>& a, const std::pair<std::string, D>& b) { return a.first < b.first; });
    for (auto& nd : byname) {
        const std::string& name = nd.first;
        const D& d = nd.second;
        if (afind(name) || lv.occurs(name).empty()) continue;
        std::string owner;
        for (auto& x : arrays)
            if (x.second.is_array && x.second.off > d.off && d.off >= x.second.off - x.second.size) {
                owner = x.first;
                break;
            }
        if (owner.empty()) continue;
        D a = *afind(owner);
        int64_t atb = a.off - d.off;
        replace(d.line, "");
        std::string t = d.typ.empty() ? "int2" : d.typ;
        auto place = [t, owner, atb]() { return "(" + pops(t + " *") + ")((uint1 *)" + local_text(owner) + " + 0x" + pyx(atb) + ")"; };
        if (d.is_array) lv.rename(name, [place]() { return "(" + place() + ")"; });
        else lv.rename(name, [place]() { return "(*" + place() + ")"; });
        int64_t need = atb + (d.is_array ? d.size : elem_size(d.typ));
        if (need > a.size) {
            std::string newline = resized(a.line, (need + elem_size(a.typ) - 1) / elem_size(a.typ));
            replace(a.line, newline);
            *afind(owner) = {a.off, need, true, newline, a.typ};
        }
    }
    // A local in the room between two of them is part of the record that room makes of them: USER's 7:4D34 fills a menu item of 30 bytes, sets the pointer to its
    // text at [bp-16h] and gives the first one's address; that pointer kept apart, each item of the Start menu showed the text at whatever address lay there.
    if (arrays.size() >= 2) {
        const std::vector<std::pair<std::string, D>> fixed = arrays;
        for (const auto& nd : decl) {
            const D& d = nd.second;
            const int64_t end = d.off - d.size;
            if (d.size <= 0 || end <= 0 || afind(nd.first) || lv.occurs(nd.first).empty()) continue;
            const auto over = [&](const auto& x) { return x.first != nd.first && x.second.off > end && x.second.off - x.second.size < d.off; };
            if (std::any_of(decl.begin(), decl.end(), over) || std::any_of(fixed.begin(), fixed.end(), over)) continue;
            const bool above = std::any_of(fixed.begin(), fixed.end(), [&](const auto& x) { return x.second.off <= end; });
            const bool below = std::any_of(fixed.begin(), fixed.end(), [&](const auto& x) { return x.second.off - x.second.size >= d.off; });
            if (above && below) arrays.push_back(nd);
        }
    }
    // Room after the last of them that nothing names, up to the next local, is the buffer's own, and so are the locals lying between: SYSDETMG's 2:9998 has
    // a path of 104h bytes at [bp-108h] filled for it and names the first four; SETUPX's 22:3D64 has a record of 3Ah bytes and names three words. Declared
    // as those alone, what the callee wrote went over the saved DS and the return address, and Setup stopped.
    int64_t room_after = 0;
    if (arrays.size() >= 2 && !to_the_top) {
        constexpr std::int64_t kRoom = 8;   // (less is what the compiler left between two locals)
        const auto last = std::min_element(arrays.begin(), arrays.end(), [](const auto& a, const auto& b) { return a.second.off < b.second.off; });
        int64_t end = last->second.off - last->second.size;
        std::vector<std::pair<std::string, D>> run;
        for (bool more = true; more;) {
            more = false;
            for (const auto& nd : decl) {
                if (nd.second.off != end || end <= 0 || nd.second.size <= 0 || nd.second.is_array || afind(nd.first) || lv.addressed(nd.first)) continue;
                run.push_back(nd);
                end -= nd.second.size;
                more = true;
                break;
            }
        }
        std::int64_t next = 0;
        for (const auto& nd : decl)
            if (nd.second.off <= end && !afind(nd.first)) next = std::max(next, nd.second.off);
        if (end - next >= kRoom) {
            room_after = end - next;
            arrays.insert(arrays.end(), run.begin(), run.end());
        }
    }
    if (arrays.size() >= 2 || ((to_the_top || sized_end >= 0) && !arrays.empty())) {
        auto ord = arrays;
        std::stable_sort(ord.begin(), ord.end(), [](const std::pair<std::string, D>& a, const std::pair<std::string, D>& b) {
            return -a.second.off < -b.second.off;
        });
        Strs fields;
        bool ok = true;
        std::optional<int64_t> atb;
        for (size_t k = 0; k < ord.size(); k++) {
            const D& d = ord[k].second;
            if (atb && *atb > d.off) fields.push_back("    uint1 codebreaker_gap" + std::to_string(k) + " [" + std::to_string(*atb - d.off) + "];");
            else if (atb && *atb < d.off) {
                ok = false;
                break;
            }
            // (an array of no whole number of elements ends in bytes: VER's VerQueryValue has a record it names the first four bytes of, and a word at 0Ah in it;
            // three doublewords there put that word at 0Ch, and what VerQueryValue gave back was two bytes off)
            const int64_t each = d.is_array ? elem_size(d.typ) : 1, over = each > 1 ? d.size % each : 0;
            if (over > 0 && d.size > each) {
                fields.push_back("  " + py::strip(resized(d.line, d.size / each)));
                fields.push_back("    uint1 codebreaker_gap" + std::to_string(k) + "b [" + std::to_string(over) + "];");
            } else fields.push_back("  " + py::strip(d.line));
            atb = d.off - d.size;
        }
        if (room_after > 0 && !to_the_top && atb) fields.push_back("    uint1 codebreaker_rest [" + std::to_string(room_after) + "];");
        else if (!to_the_top && sized_end >= 0 && atb && *atb > sized_end) fields.push_back("    uint1 codebreaker_rest [" + std::to_string(*atb - sized_end) + "];");
        if (to_the_top && atb && *atb > 0) fields.push_back("    uint1 codebreaker_rest [" + std::to_string(*atb) + "];");
        if (ok) {
            for (auto& x : ord) replace(x.second.line, "");
            region = "\n  _Packed struct {\n" + py::join("\n", fields) + "\n  } codebreaker_frame;\n" + (py::startswith(region, "\n") ? region.substr(1) : region);
            for (auto& x : arrays) {
                std::string n = x.first;
                lv.rename(n, [n]() { return "codebreaker_frame." + n; });
            }
        }
    }
    region += "\n";
    while (region.find("\n\n\n") != std::string::npos) region = py::replace(region, "\n\n\n", "\n\n");
    now->locals_text = region.substr(0, region.size() - 1);
}

// ---------------------------------------------------------------------------------------------- far reads, near to far
namespace {

bool far_place(const X& x) {
    static const re::Regex FP("\\(\\(\\w+ __far \\*\\)(?:MK_FP\\(.*\\)|\\(.*\\))\\)", re::S), FC("\\w+ __far \\*");
    auto it = now->whole.find(id(x));
    if (it != now->whole.end()) return (bool)FP.fullmatch(py::strip(it->second(x)));
    if (x.get("node") == "Paren") {
        X inner = at(x, "x");
        // (some bytes on from one: `*(BYTE **)((BYTE __far *)a1 + 4)`, KRNL386's 3:3CF4)
        if (inner.get("node") == "Binary" && !in_whole(inner) && (inner.get("op") == "+" || inner.get("op") == "-")) inner = at(inner, "left");
        return inner.get("node") == "Cast" && !in_whole(inner) && (bool)FC.fullmatch(cast_type(inner));
    }
    return false;
}

}  // namespace

void p_far_reads(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex NEAR("(\\w+(?: \\w+)?(?: ?\\*)*?) ?\\*");
    ParentMap parent = parents(nodes);
    for (auto& np : nodes) {
        const X& e = np.e;
        const X& p = np.p;
        if (at(e, "node") != "Cast" || !mark(e).empty() || !x_unary_parent(e, parent, "*") || x_arrow_of(p, parent) || !x_star_as_read(p, parent)) continue;
        if (now->ss_casts.count(id(e))) {
            if (now->has("far_addresses")) now->far_read.insert(id(e));
            continue;
        }
        if (in_whole(e)) continue;
        std::string ty = cast_type(e);
        re::Match near = NEAR.fullmatch(ty);
        // (a type whose own outer pointer is far already; not `WORD __far * *`, a near pointer to far ones: SYSDETMG's sub_2_2B90 read its list's node
        // through that cast at its offset in DS)
        if (!near || py::endswith(ty, "__far *") || ty.find("__near32") != std::string::npos || !far_place(at(e, "x"))) continue;
        if (near.group(1) + " *" == ty)
            now->marks[id(e)] = "_far";
        else {
            size_t k = near.group(1).size();
            std::string t = ty.substr(0, k) + " __far" + ty.substr(k);
            rewrite(e, [t](const X& c) { return "(" + pops(t) + ")" + x_written(at(c, "x"), &c); });
        }
    }
}

namespace {

bool parenthesized(const std::string& t0) {
    std::string t = py::strip(t0);
    if (!py::startswith(t, "(") || !py::endswith(t, ")")) return false;
    int depth = 0;
    for (size_t k = 0; k < t.size(); k++) {
        if (t[k] == '(') depth++;
        else if (t[k] == ')') depth--;
        if (depth == 0) return k == t.size() - 1;
    }
    return false;
}

}  // namespace

void p_near_to_far(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex FAR("(\\w+(?: \\w+)?) __far \\*"), BASE("\\((\\w+) [+-] .*", re::S);
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Cast" || in_whole(e)) continue;
        re::Match far = FAR.fullmatch(cast_type(e));
        if (!far) continue;
        std::string inner = x_written(at(e, "x"), &e);
        if (!parenthesized(inner) || !x_near_number(inner)) continue;
        if (const re::Match on = BASE.fullmatch(py::strip(inner)); on && now->far.count(on.group(1))) continue;   // (on from a far pointer: far already)
        std::string t = far.group(1);
        rewrite(e, [t](const X& c) { return "(" + pops(cast_type(c)) + ")(" + pops(t + " *") + ")" + x_written(at(c, "x"), &c); });
    }
}

// ---------------------------------------------------------------------------------------------- the 32-bit path's own
namespace {

bool ends_statement(const X& e0, const ParentMap& parent) {
    X e = e0;
    X up = parent_of(parent, e);
    while (!up.is_none() && up.get("node") == "Assign" && same(at(up, "value"), e)) {
        e = up;
        X u2 = parent_of(parent, up);
        up = u2;
    }
    return !up.is_none() && up.get("node") == "ExprStmt" && same(at(up, "expr"), e);
}

std::string raw_now(const X& x) {
    now->bare.insert(id(x));
    struct Done {
        Id i;
        ~Done() { now->bare.erase(i); }
    } done{id(x)};
    return expr(x);
}

}  // namespace

void p_code_pointers(Nodes& nodes, const std::set<std::string>&) {
    const std::set<std::string>* functions = now->f.functions;
    if (functions == nullptr || functions->empty()) return;
    ParentMap parent = parents(nodes);
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") == "Assign" && !py::truthy(e.get("op")) && at(e, "value").get("node") == "Name" && !in_whole(at(e, "value")) &&
            functions->count(name_of(at(e, "value"))) && ends_statement(e, parent))
            rewrite(at(e, "value"), [](const X& x) { return "(code *)" + name_of(x); });
    }
}

void p_compare_as_numbers(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex PL("[A-Za-z_][\\w ]*?\\*+\\s*(\\w+)(?: \\[\\d+\\])?");
    const X& doc = now->doc;
    std::set<std::string> ptrs;
    for (auto& v : now->locals) {
        if (!now->drop.count(sym_name_of(v).value_or("\x01None"))) {
            re::Match m = PL.fullmatch(decl_now(v));
            if (m) ptrs.insert(m.group(1));
        }
    }
    for (auto& p : stmts(doc.get("params"))) {
        std::string pn = param_name(p);
        if (re::rx("\\*+\\s*" + re::escape(pn) + "$").search(type_text(p.get("type"), pn))) ptrs.insert(pn);
    }
    // operand: 0 None, 1 '' (cast to a number), 2 a cast to a pointer type, 3 a variable
    struct Opd {
        int kind;
        std::string name;
    };
    std::function<Opd(const X&)> operand = [&](const X& n) -> Opd {
        if (in_whole(n)) return {0, ""};
        if (n.get("node") == "Cast") {
            std::string ct = cast_type(n);
            if (ct == "int4" || ct == "uint4") {
                const X v = at(n, "x");
                return v.get("node") != "Cast" && operand(v).kind != 0 ? Opd{1, ""} : Opd{0, ""};
            }
        }
        if (n.get("node") == "Cast" && py::endswith(py::replace(cast_type(n), " ", ""), "*")) return {2, ""};
        if (n.get("node") == "Name" && !field_sym(n)) return {3, name_of(n)};
        return {0, ""};
    };
    // In a 32-bit module: 0 no address, 1 a pointer, 2 an array's or a function's name, which no cast of the other side alone makes comparable
    // (`(uint4)piVar5 < _f.aiStack_100`, `(uint4)pcVar1 == sub_01168C`: the compiler refused some hundred functions of Windows 95 for it).
    static const re::Regex ARRAY_LINE("[A-Za-z_][\\w ]*?[\\s*]+(\\w+) \\[\\d+\\]");
    std::set<std::string> arrays_named;
    if (!now->sixteen)
        for (auto& v : now->locals)
            if (const re::Match m = ARRAY_LINE.fullmatch(decl_now(v)); m && !now->drop.count(sym_name_of(v).value_or("\x01None"))) arrays_named.insert(m.group(1));
    std::function<int(const X&)> address_kind = [&](const X& n) -> int {
        if (in_whole(n)) return 0;
        if (n.get("node") == "Paren") return address_kind(at(n, "x"));
        if (n.get("node") == "Cast") return py::endswith(py::replace(cast_type(n), " ", ""), "*") ? 1 : 0;
        if (n.get("node") == "Name" && !field_sym(n)) {
            const std::string name = name_of(n);
            if (arrays_named.count(name) || (now->f.functions != nullptr && now->f.functions->count(name))) return 2;
            return ptrs.count(name) ? 1 : 0;
        }
        if (n.get("node") == "Binary" && (n.get("op") == "+" || n.get("op") == "-")) {
            const int left = address_kind(at(n, "left")), right = address_kind(at(n, "right"));
            return (left != 0) != (right != 0) ? 1 : 0;
        }
        return 0;
    };
    const auto number_cast = [&](const X& n) {
        if (in_whole(n) || n.get("node") != "Cast") return false;
        const std::string type = cast_type(n);
        return type == "int4" || type == "uint4";
    };
    IdSet seen = seen_now();
    for (auto& np : nodes) {
        const X& e = np.e;
        const X op = e.get("op");
        if (at(e, "node") != "Binary" ||
            !(op == "<=" || op == ">=" || op == "<" || op == ">" || op == "==" || op == "!=") || in_whole(e) || !seen.count(id(e)))
            continue;
        X sides[2] = {at(e, "left"), at(e, "right")};
        if (!now->sixteen) {
            const int kinds[2] = {address_kind(sides[0]), address_kind(sides[1])};
            const bool both = kinds[0] != 0 && kinds[1] != 0 && (kinds[0] == 2 || kinds[1] == 2);
            const bool one = (kinds[0] != 0 && number_cast(sides[1])) || (kinds[1] != 0 && number_cast(sides[0]));
            if (both || one) {
                for (int k = 0; k < 2; k++)
                    if (kinds[k] != 0) rewrite(sides[k], [](const X& x) { return x.get("node") == "Binary" ? "(uint4)(" + raw_now(x) + ")" : "(uint4)" + raw_now(x); });
                continue;
            }
        }
        Opd names[2] = {operand(sides[0]), operand(sides[1])};
        bool has_none = names[0].kind == 0 || names[1].kind == 0;
        bool has_cast = names[0].kind == 2 || names[1].kind == 2;
        bool has_empty = names[0].kind == 1 || names[1].kind == 1;
        if (has_none || (has_cast && !has_empty)) continue;
        bool ptr[2];
        for (int k = 0; k < 2; k++) ptr[k] = names[k].kind == 2 || (names[k].kind == 3 && ptrs.count(names[k].name));
        if (ptr[0] != ptr[1])
            for (int k = 0; k < 2; k++)
                if (ptr[k]) rewrite(sides[k], [](const X& x) { return "(uint4)" + raw_now(x); });
    }
}

// A library's stack is not in its data segment. A near pointer compared with the address of a local as pointers has DS compared with SS too, and they are
// never the same; the original compares the offsets (NETDI's 17:0CB2, `strstr(name, prefix) == name`: a network card's page of resources stayed empty).
void p_stack_compares(Nodes& nodes, const std::set<std::string>&) {
    if (!now->sixteen || !now->f.stack_apart) return;
    // whether it is the address of something on the stack (`&xStack_94`, `&a3`, an array's name), or a near pointer that is none.
    std::set<std::string> on_stack, stack_arrays, ptrs;
    for (auto& v : now->locals)
        if (const std::string name = sym_name_of(v).value_or(""); !name.empty()) {
            on_stack.insert(name);
            if (v.get("type").get("kind") == "array") stack_arrays.insert(name);
            else if (v.get("type").get("kind") == "ptr") ptrs.insert(name);
        }
    for (auto& p : stmts(now->doc.get("params"))) {
        on_stack.insert(param_name(p));
        if (p.get("type").get("kind") == "ptr") ptrs.insert(param_name(p));
    }
    std::function<bool(const X&)> stack_address = [&](const X& n) -> bool {
        const X node = n.get("node");
        if (node == "Paren") return stack_address(at(n, "x"));
        if (node == "Name") return !field_sym(n) && stack_arrays.count(name_of(n)) != 0;
        if (node == "Binary" && (n.get("op") == "+" || n.get("op") == "-")) return stack_address(at(n, "left"));
        if (node != "Unary" || n.get("op") != "&" || py::truthy(n.get("postfix"))) return false;
        X base = at(n, "x");
        while (base.get("node") == "Paren") base = at(base, "x");
        return base.get("node") == "Name" && !field_sym(base) && on_stack.count(name_of(base)) != 0;
    };
    std::function<bool(const X&)> near_pointer = [&](const X& n) -> bool {
        const X node = n.get("node");
        if (node == "Paren") return near_pointer(at(n, "x"));
        if (node == "Binary" && (n.get("op") == "+" || n.get("op") == "-")) return near_pointer(at(n, "left"));
        if (node == "Cast") {
            const std::string type = cast_type(n);
            return py::endswith(py::replace(type, " ", ""), "*") && type.find("__far") == std::string::npos && !py::startswith(type, "code");
        }
        return node == "Name" && !field_sym(n) && ptrs.count(name_of(n)) != 0 && now->far.count(name_of(n)) == 0;
    };
    const IdSet seen = seen_now();
    for (auto& np : nodes) {
        const X& e = np.e;
        const X op = e.get("op");
        if (at(e, "node") != "Binary" || !(op == "<=" || op == ">=" || op == "<" || op == ">" || op == "==" || op == "!=") || in_whole(e) || !seen.count(id(e))) continue;
        const X sides[2] = {at(e, "left"), at(e, "right")};
        if (!(stack_address(sides[0]) && near_pointer(sides[1])) && !(stack_address(sides[1]) && near_pointer(sides[0]))) continue;
        for (const X& side : sides) rewrite(side, [](const X& x) { return x.get("node") == "Binary" ? "(uint2)(" + raw_now(x) + ")" : "(uint2)" + raw_now(x); });
    }
}

void p_keep_frame(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex FL("(?m)^  ([A-Za-z_][\\w ]*?(?:\\s*\\*+\\s*|\\s))([a-z]+Stack_([0-9a-f]+))(?: \\[(\\d+)\\])?;[ \\t]*$"),
        AMP("&\\s*\\Z");
    std::vector<X> locs = live_locals();
    if (locs.empty()) return;
    Locals lv(nodes, locs);
    std::string region = lv.region;
    auto found = FL.finditer(region);
    if (found.empty()) return;
    std::set<std::string> names;
    for (auto& m : found) names.insert(m.group(2));
    IdSet seen = now->seen;
    bool esp = false;
    for (auto& np : nodes)
        if (at(np.e, "node") == "Name" && name_of(np.e) == ENTRY_SP && seen.count(id(np.e))) esp = true;
    if (!esp)
        for (auto& kv : now->shown.items)
            if (kv.second.find(ENTRY_SP) != std::string::npos) esp = true;
    ParentMap parent = parents(nodes);
    auto addressed = [&](const X& e) {
        if (x_unary_parent(e, parent, "&")) return true;
        const X& up = parent_of(parent, e);
        if (!up.is_none() && in_whole(up)) {
            Opt pre = prefix_of(e);
            return pre && !pre->empty() && (bool)AMP.search(*pre);
        }
        return false;
    };
    bool any_arr = false;
    for (auto& m : found) any_arr = any_arr || (m.has(4) && !m.group(4).empty());
    bool any_addr = false;
    if (!esp && !any_arr)
        for (auto& np : nodes)
            // (`_axStack_10`: the local read wider than it is, with those behind it)
            if (at(np.e, "node") == "Name" && seen.count(id(np.e)) && ((names.count(name_of(np.e)) && addressed(np.e)) || (py::startswith(name_of(np.e), "_") && names.count(name_of(np.e).substr(1))))) {
                any_addr = true;
                break;
            }
    if (!(esp || any_arr || any_addr)) return;
    const std::map<std::string, std::int64_t>* sizes = now->f.struct_sizes;
    struct Item {
        int64_t off, size;
        std::string ty, name, arr;
        bool has_arr;
    };
    std::vector<Item> items;
    for (auto& m : found) {
        std::string ty = py::join(" ", py::split_ws(m.group(1)));
        int64_t size;
        if (py::endswith(ty, "*")) size = 4;
        else {
            auto it = SIZEOF.find(ty);
            if (it != SIZEOF.end()) size = it->second;
            else {
                if (sizes == nullptr) return;
                const auto s = sizes->find(ty);
                if (s == sizes->end() || s->second == 0) return;
                size = s->second;
            }
        }
        bool has = m.has(4) && !m.group(4).empty();
        int64_t count = has ? py::int_parse(m.group(4), 10) : 1;
        items.push_back({py::int_parse(m.group(3), 16), size * count, ty, m.group(2), has ? m.group(4) : "", has});
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.off != b.off) return a.off > b.off;
        if (a.size != b.size) return a.size > b.size;
        if (a.ty != b.ty) return a.ty > b.ty;
        return a.name > b.name;
    });
    Strs fields;
    std::optional<int64_t> pos;
    for (auto& it : items) {
        int64_t addr = -it.off;
        if (pos) {
            int64_t gap = addr - *pos;
            if (gap < 0) return;
            if (gap) fields.push_back("uint1 _gap_" + pyx(it.off) + "[" + std::to_string(gap) + "];");
        }
        fields.push_back(it.ty + " " + it.name + (it.has_arr ? "[" + it.arr + "]" : std::string()) + ";");
        pos = addr + it.size;
    }
    if (pos && *pos < 0) fields.push_back("uint1 _rest[" + std::to_string(-*pos) + "];");
    std::string decl = "  struct { " + py::join(" ", fields) + " } _f;   /* locals at their offsets in the original's frame */";
    bool first = true;
    now->locals_text = FL.sub_fn([&](const re::Match&) {
        if (first) {
            first = false;
            return decl;
        }
        return std::string();
    }, region);
    now->frame = names;
    if (esp) now->frame.insert(ENTRY_SP);
}

namespace {

bool read_through(const X& u, const ParentMap& parent) {
    static const char* PRIM[] = {"char", "short", "int", "long", "unsigned", "signed", "double", "float", "void", "bool"};
    const X& up = parent_of(parent, u);
    if (!up.is_none() && up.get("node") == "Cast" && same(up.get("x"), u) && !in_whole(up)) {
        std::string ty = cast_type(up);
        if (ty.find('*') != std::string::npos) return true;
        auto ws = py::split_ws(ty);
        if (ws.empty()) py::raise("out of range", "list index out of range");
        for (auto p : PRIM)
            if (ws.back() == p) return true;
        return false;
    }
    return true;
}

std::string global_now(const std::string& name) {
    auto it = now->alias.find(name);
    return it == now->alias.end() ? name : it->second;
}

}  // namespace

void p_globals_through(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex RAM("([a-z]+)Ram([0-9a-f]{8})");
    const std::set<std::string>* called = now->f.called_through;
    if (called == nullptr) return;
    ParentMap parent = parents(nodes);
    for (auto& np : nodes) {
        const X& e = np.e;
        const X& p = np.p;
        if (at(e, "node") != "Name" || in_whole(e) || p.is_none() || in_whole(p)) continue;
        std::string nm = name_of(e);
        if (!RAM.fullmatch(nm) || called->count(nm) || (nm[0] != 'i' && nm[0] != 'u' && nm[0] != 'x')) continue;
        std::string kind = nm[0] == 'i' ? "int4" : nm[0] == 'u' ? "uint4" : "xunknown4";
        if (p.get("node") == "Unary" && p.get("op") == "*" && !py::truthy(p.get("postfix")) && read_through(p, parent))
            rewrite(e, [kind](const X& x) { return "(" + kind + " *)" + global_now(name_of(x)); });
        else if (p.get("node") == "Index" && same(p.get("arr"), e))
            rewrite(e, [kind](const X& x) { return "((" + kind + " *)" + global_now(name_of(x)) + ")"; });
    }
}

// A local that is a number where it is declared and a pointer where it is used (the stack has two of the source's variables at one place):
// `*_f.xStack_18` is `*(int4 *)_f.xStack_18`. DISK.SYS, WINPRINT, MODEM.
void p_locals_through(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex NUMBER("(u?int4|xunknown4) (\\w+)");
    if (now->f.called_through == nullptr) return;   // (of flat 32-bit code)
    std::map<std::string, std::string> numbers;
    for (const X& v : now->locals)
        if (const re::Match m = NUMBER.fullmatch(py::strip(decl_now(v)))) numbers[m.group(2)] = m.group(1);
    if (numbers.empty()) return;
    for (auto& np : nodes) {
        const X& e = np.e;
        const X& p = np.p;
        if (at(e, "node") != "Name" || in_whole(e) || p.is_none() || in_whole(p)) continue;
        const auto number = numbers.find(name_of(e));
        if (number == numbers.end()) continue;
        const bool index = p.get("node") == "Index" && same(p.get("arr"), e);
        const X type = e.get("type");
        const bool pointer = type.is_dict() && type.get("kind") == "ptr";
        // (`xStack_8 + 6` of such a pointer is six of what it points to on, not six bytes: DISK's IoSetPartitionInformation wrote the type at 6, not 18h)
        const bool steps = pointer && p.get("node") == "Binary" && (p.get("op") == "+" || p.get("op") == "-");
        if (!index && !steps && !(p.get("node") == "Unary" && p.get("op") == "*" && !py::truthy(p.get("postfix")))) continue;
        const std::string to = "(" + (pointer ? py::strip(type_text(type, "")) : number->second + " *") + ")";
        rewrite(e, [to, index](const X& x) { return index ? "(" + to + raw_now(x) + ")" : to + raw_now(x); });
    }
}

// `_axStack_10`: the decompiler's name for a local taken at another width than its own. Where the frame's locals keep their places it is the bytes there,
// `*(int4 *)&_f.axStack_10`; elsewhere it stays undeclared, and the function does not build.
// (A place no local begins at has a name by itself, `stack0xffffffd9` or `_Stack_20`: 27h and 20h below the frame's end, which is the end of `_f`.)
void p_wide_locals(Nodes& nodes, const std::set<std::string>&) {
    if (now->f.called_through == nullptr || now->frame.empty()) return;
    static const re::Regex PLACE("stack0x([0-9a-f]{8})|_?Stack_([0-9a-f]+)"), OWN("\\w*Stack_([0-9a-f]+)(?:_\\d+)?");
    std::int64_t longest = 0;
    for (const std::string& n : now->frame)
        if (const re::Match m = OWN.fullmatch(n)) longest = std::max<std::int64_t>(longest, std::stoll(m.group(1), nullptr, 16));
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Name" || in_whole(e)) continue;
        const std::string name = name_of(e);
        if (name == ENTRY_SP && !now->frame.count(name)) {
            rewrite(e, [](const X&) { return std::string("((int4)&_f + (int4)sizeof(_f))"); });
            continue;
        }
        if (const re::Match m = PLACE.fullmatch(name); m && !now->frame.count(name)) {
            const std::int64_t below = !m.group(1).empty() ? 0x100000000LL - std::stoll(m.group(1), nullptr, 16) : std::stoll(m.group(2), nullptr, 16);
            const X type = e.get("type");
            std::string text = type.is_dict() && type.get("kind") != "array" && type.get("kind") != "fn" ? py::strip(type_text(type, "")) : std::string();
            if (text.empty() && np.p.get("node") == "Unary" && np.p.get("op") == "&") text = "uint1";   // (its address alone: `i < &stack0xffffffe0`)
            if (below <= 0 || below > longest || text.empty()) continue;
            const std::string spot = "*(" + text + (text.back() == '*' ? "*)" : " *)") + "((char *)&_f + " + std::to_string(longest - below) + ")";
            rewrite(e, [spot](const X&) { return spot; });
            continue;
        }
        if (!py::startswith(name, "_") || !now->frame.count(name.substr(1))) continue;
        const X type = e.get("type");
        if (!type.is_dict()) continue;
        const std::string text = py::strip(type_text(type, ""));
        if (text.empty() || type.get("kind") == "array" || type.get("kind") == "fn") continue;
        rewrite(e, [text, name](const X&) { return "*(" + text + (text.back() == '*' ? "*)&_f." : " *)&_f.") + name.substr(1); });
    }
}

// A structure of the size of a number, given a number or compared with one: `p[0x37] = (s_X)(q + 0x36)`. C has no such cast: the four bytes are the number's,
// `*(int4 *)&p[0x37] = (int4)(q + 0x36)`. The adapters' lists of Windows NT's network drivers.
void p_struct_numbers(Nodes& nodes, const std::set<std::string>&) {
    if (now->f.called_through == nullptr || now->f.struct_sizes == nullptr) return;
    const auto as_wide = [&](const std::string& name) -> std::string {   // the number as wide as a structure
        const auto size = now->f.struct_sizes->find(name);
        return size != now->f.struct_sizes->end() && (size->second == 1 || size->second == 2 || size->second == 4) ? "int" + std::to_string(size->second) : std::string();
    };
    const auto number_of = [&](const X& type) -> std::string {
        if (!type.is_dict() || type.get("kind") == "ptr" || type.get("kind") == "array") return {};   // (a structure has a kind of its own, or is a name)
        return as_wide(py::strip(type_text(type, "")));
    };
    static const re::Regex POINTER("(\\w+) ?\\* ?(\\w+)");
    std::map<std::string, std::string> declared;   // the locals declared as pointers to such a structure -> the number
    for (const X& v : now->locals)
        if (const re::Match m = POINTER.fullmatch(py::strip(decl_now(v))))
            if (const std::string number = as_wide(m.group(1)); !number.empty()) declared[m.group(2)] = number;
    const auto place = [](const X& e) { return e.get("node") == "Index" || (e.get("node") == "Unary" && e.get("op") == "*"); };
    // (what is at a place: by the pointer's declaration first, for the place may have the type of what is made of it)
    const auto held = [&](const X& e) -> std::string {
        const X pointer = at(e, e.get("node") == "Index" ? "arr" : "x");
        if (pointer.get("node") == "Name")
            if (const auto known = declared.find(name_of(pointer)); known != declared.end()) return known->second;
        if (const X own = e.get("type"); own.is_dict()) return number_of(own);
        const X type = pointer.get("type");
        return type.is_dict() && type.get("kind") == "ptr" ? number_of(type.get("to")) : std::string();
    };
    const auto as_number = [&](const X& e, const std::string& number) {
        if (place(e) && !in_whole(e)) rewrite(e, [number](const X& x) { return "*(" + number + " *)&" + raw_now(x); });
    };
    static const re::Regex HELD("(\\w+) (\\w+)");
    std::map<std::string, std::string> locals;   // the locals that are such a structure themselves: `sVar2 = p[3]; if (sVar2 == 0)`
    for (const X& v : now->locals)
        if (const re::Match m = HELD.fullmatch(py::strip(decl_now(v))))
            if (const std::string number = as_wide(m.group(1)); !number.empty()) locals[m.group(2)] = number;
    for (auto& np : nodes) {
        const X& e = np.e;
        const X& p = np.p;
        if (in_whole(e)) continue;
        if (at(e, "node") == "Name" && !(p.get("node") == "Unary" && p.get("op") == "&") && p.get("node") != "Select")
            if (const auto known = locals.find(name_of(e)); known != locals.end()) {
                rewrite(e, [number = known->second](const X& x) { return "*(" + number + " *)&" + raw_now(x); });
                if (p.get("node") == "Assign" && !in_whole(p)) {   // (the other side is one as well: `sVar2 = *p`)
                    const X other = same(p.get("target"), e) ? at(p, "value") : at(p, "target");
                    if (place(other) && !held(other).empty()) as_number(other, held(other));
                }
                continue;
            }
        if (place(e) && !p.is_none() && !in_whole(p)) {   // (handed to a function, or worked with: `NdisDeregisterAdapter(p[0x3f])`)
            const bool given = p.get("node") == "Call" && !same(p.get("target"), e);
            const bool stored = p.get("node") == "Assign" && same(p.get("value"), e) && (!place(at(p, "target")) || held(at(p, "target")).empty());
            if (given || stored || p.get("node") == "Binary" || p.get("node") == "Return")
                if (const std::string number = held(e); !number.empty()) as_number(e, number);
        }
        if (at(e, "node") == "Assign" && !py::truthy(e.get("op"))) {   // (`_f.axStack_8 = SUB42(x, 0)`)
            const X target = at(e, "target"), value = at(e, "value"), type = target.get("type");
            static const re::Regex SET_WHOLE("\\w*?([1248]) *\\[(\\d+)\\]");
            const re::Match m = target.get("node") == "Name" && type.is_dict() && type.get("kind") == "array" ? SET_WHOLE.fullmatch(py::strip(type_text(type, ""))) : re::Match();
            const int bytes = m ? std::stoi(m.group(1)) * std::stoi(m.group(2)) : 0;
            if ((bytes == 1 || bytes == 2 || bytes == 4) && value.get("node") == "Call" && !in_whole(target))
                rewrite(target, [bytes](const X& t) { return "*(int" + std::to_string(bytes) + " *)" + raw_now(t); });
            continue;
        }
        if (at(e, "node") != "Cast") continue;
        // (an array of 2 or 4 bytes, set as one number: `_f.axStack_8 = (xunknown1 [4])0x5` is `*(int4 *)_f.axStack_8 = 0x5`; compared with one the same)
        if (const X type = e.get("type"); type.is_dict() && type.get("kind") == "array" && !p.is_none() && !in_whole(p) &&
            ((p.get("node") == "Assign" && same(p.get("value"), e)) || (p.get("node") == "Binary" && (p.get("op") == "==" || p.get("op") == "!=")))) {
            static const re::Regex NUMBERS("\\w*?([1248]) *\\[(\\d+)\\]");
            const re::Match m = NUMBERS.fullmatch(py::strip(type_text(type, "")));
            const int bytes = m ? std::stoi(m.group(1)) * std::stoi(m.group(2)) : 0;
            if (bytes == 1 || bytes == 2 || bytes == 4) {
                const std::string number = "int" + std::to_string(bytes);
                const X x = at(e, "x");
                rewrite(e, [number, x](const X&) { return "(" + number + ")(" + expr(x) + ")"; });
                const X target = p.get("node") == "Assign" ? at(p, "target") : same(p.get("left"), e) ? at(p, "right") : at(p, "left");
                if (!in_whole(target)) rewrite(target, [number](const X& t) { return "*(" + number + " *)" + raw_now(t); });
            }
            continue;
        }
        if (const std::string number = number_of(e.get("type")); !number.empty()) {
            const X x = at(e, "x");
            rewrite(e, [number, x](const X&) { return "(" + number + ")(" + expr(x) + ")"; });
            if (p.is_none() || in_whole(p)) continue;
            if (p.get("node") == "Assign") as_number(at(p, "target"), number);
            if (p.get("node") == "Binary") as_number(same(p.get("left"), e) ? at(p, "right") : at(p, "left"), number);
        } else if (const X x = at(e, "x"); place(x)) {   // (`(int4)p[0x37]`)
            if (const std::string of = held(x); !of.empty()) as_number(x, of);
        }
    }
}

// What C has no word for in 32-bit code: a step from a pointer to code (`pcVar4 + 2` is two bytes on), a value read through a number that is an address, and a
// number of no known kind made a floating one -- the processor's `fild` takes it with its sign, where C would take `(float8)x` of an unsigned x.
void p_flat_steps(Nodes& nodes, const std::set<std::string>&) {
    if (now->f.called_through == nullptr) return;
    static const re::Regex CODE("code \\*"), KIND("xunknown([248])"), THROUGH("\\(?\\*\\(uint4 \\*\\).*", re::S);
    for (auto& np : nodes) {
        const X& e = np.e;
        const X& p = np.p;
        if (in_whole(e)) continue;
        const X type = e.get("type");
        if (at(e, "node") == "Name" && type.is_dict() && p.get("node") == "Binary" && !in_whole(p) && (p.get("op") == "+" || p.get("op") == "-") && CODE.fullmatch(py::strip(type_text(type, "")))) {
            rewrite(e, [](const X& x) { return "(char *)" + raw_now(x); });
        } else if (at(e, "node") == "Unary" && e.get("op") == "*" && !py::truthy(e.get("postfix")) && type.is_dict() && in_whole(at(e, "x")) && THROUGH.fullmatch(expr(at(e, "x")))) {
            const std::string to = py::strip(type_text(type, ""));
            const X x = at(e, "x");
            if (!to.empty() && type.get("kind") != "array" && type.get("kind") != "fn") rewrite(e, [to, x](const X&) { return "*(" + to + (to.back() == '*' ? "*)" : " *)") + expr(x); });
        } else if (at(e, "node") == "Cast" && type.is_dict() && py::startswith(py::strip(type_text(type, "")), "float")) {
            const X x = at(e, "x"), from = x.get("type"), conv = e.get("conv");
            if (conv.is_str() && conv.str() == "bitcast") continue;   // (its bits as they are)
            const re::Match m = from.is_dict() ? KIND.fullmatch(py::strip(type_text(from, ""))) : re::Match();
            if (!m) continue;
            const std::string start = "(" + py::strip(type_text(type, "")) + ")(int" + m.group(1) + ")(";
            rewrite(e, [start, x](const X&) { return start + expr(x) + ")"; });
        }
    }
}

void p_same_cast(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex CASTED("\\(\\s*(\\w+)\\s*\\)(.*)", re::S), INT("u?int\\d"), VAL("[\\w.>\\-]+");
    const std::set<std::string>* pointers = now->f.pointer_globals;
    if (pointers == nullptr || pointers->empty()) return;
    for (auto& np : nodes) {
        const X& e = np.e;
        const X op = e.get("op");
        if (at(e, "node") != "Binary" || !(op == "<=" || op == ">=" || op == "<" || op == ">" || op == "==" || op == "!=") || in_whole(e)) continue;
        std::pair<X, X> pairs[2] = {{at(e, "right"), at(e, "left")}, {at(e, "left"), at(e, "right")}};
        for (auto& go : pairs) {
            const X &gg = go.first, &other = go.second;
            if (gg.get("node") != "Name" || in_whole(gg) || !pointers->count(name_of(gg))) continue;
            Opt ty, value;
            if (in_whole(other)) {
                re::Match m = CASTED.fullmatch(expr(other));
                if (m) {
                    ty = m.group(1);
                    value = m.group(2);
                }
            } else if (other.get("node") == "Cast") {
                ty = cast_type(other);
                value = expr(at(other, "x"));
            }
            if (ty && !ty->empty() && INT.fullmatch(*ty) && VAL.fullmatch(*value)) {
                std::string t = *ty;
                rewrite(gg, [t](const X& x) { return "(" + t + ")" + name_of(x); });
                break;
            }
        }
    }
}

// The offset of a place compared with a near pointer: `puVar3 == &((S __far *)p)->f_48`, the offset half of a far comparison, whose segments are compared beside
// it. The compiler makes the near pointer a far one of DS, which no other segment's place is: the end of a list was never found (NetMeeting's MNMFT, 2:1238).
static void p_offset_compares(Nodes& nodes) {
    static const re::Regex FAR_PLACE("&\\(\\([\\w ]+ __far \\*\\).*"), NEAR("(?:\\([\\w ]+ \\*\\))?(\\w+)");
    std::set<std::string> nears;
    for (const X& v : now->locals) {
        const std::string d = decl_now(v);
        if (d.find('*') != std::string::npos && d.find("__far") == std::string::npos && d.find("__near32") == std::string::npos) nears.insert(sym_name_of(v).value_or(std::string()));
    }
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Binary" || in_whole(e) || (e.get("op") != "==" && e.get("op") != "!=")) continue;
        const X left = at(e, "left"), right = at(e, "right");
        const auto meets = [&](const X& place, const X& pointer) {
            if (place.get("node") != "Unary" || place.get("op") != "&" || in_whole(pointer) || !FAR_PLACE.fullmatch(expr(place))) return false;
            const re::Match m = NEAR.fullmatch(expr(pointer));
            return m && nears.count(m.group(1)) != 0;
        };
        if (!meets(left, right) && !meets(right, left)) continue;
        rewrite(e, [left, right, op = py::str_of(e.get("op"))](const X&) { return "((uint2)" + expr(left) + " " + op + " (uint2)" + expr(right) + ")"; });
    }
}

// A place in the frame with SS after it is a far pointer given in two words, the offset one of them. The compiler, with SS not the data's segment, makes the
// address of a local a far one, and a callee without a prototype got three words (NETDI's 23:0000, 42:00A0).
void p_offsets_as_numbers(Nodes& nodes, const std::set<std::string>& arrays) {
    if (!now->sixteen) return;
    p_offset_compares(nodes);
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Call" || in_whole(e)) continue;
        const std::vector<X> args = stmts(e.get("args"));
        for (std::size_t k = 0; k + 1 < args.size(); ++k) {
            const X& a = args[k];
            const bool place = (a.get("node") == "Unary" && a.get("op") == "&") || (a.get("node") == "Name" && !field_sym(a) && arrays.count(name_of(a)) != 0);
            if (!place) continue;
            const std::string segment = py::strip(expr(args[k + 1]));
            if (segment != "unaff_SS" && segment != "codebreaker_ss()") continue;
            const auto as_is = now->whole.find(id(a));
            const std::optional<Rewrite> before = as_is != now->whole.end() ? std::optional<Rewrite>(as_is->second) : std::nullopt;
            if (before && py::startswith((*before)(a), "(int2)")) continue;
            now->whole[id(a)] = [before](const X& x) { return "(int2)" + (before ? (*before)(x) : raw_now(x)); };
            now->mut++;
        }
    }
}

void p_fit_calls(Nodes& nodes, const std::set<std::string>&) {
    if (now->sixteen)
        for (auto& np : nodes) {
            const X& e = np.e;
            if (at(e, "node") != "Call" || in_whole(e)) continue;
            const X t = e.get("target");
            if (t.is_none() || t.get("node") != "Name" || in_whole(t)) continue;
            const std::string callee = x_callee_of(name_of(t), stmts(e.get("args")).size());
            if (callee != name_of(t)) rewrite(t, [callee](const X&) { return callee; });
        }
    const std::map<std::string, std::int64_t>* takes = now->f.takes;
    if (takes == nullptr || takes->empty()) return;
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Call" || in_whole(e)) continue;
        const X t = e.get("target");
        if (!t.is_none() && t.get("node") == "Name" && !in_whole(t) && takes->count(name_of(t)) &&
            static_cast<std::int64_t>(py::truthy(e.get("args")) ? e.get("args").size() : 0) != takes->at(name_of(t)))
            // (-1: a function that hands on, and what it hands on to takes off the arguments of each call; 0: one that takes off none -- the caller does)
            rewrite(t, [n = takes->at(name_of(t))](const X& x) { return (n < 0 ? "((int4 (__stdcall *)())" : n == 0 ? "((int4 (__cdecl *)())" : "((int4 (*)())") + name_of(x) + ")"; });
    }
}

// ---------------------------------------------------------------------------------------------- structures (struct_text's plan)
namespace {

std::pair<Opt, int64_t> struct_kind(const std::string& base, const std::string& stars) {
    static const std::map<std::string, int64_t> SIZE{{"int1", 1}, {"uint1", 1}, {"xunknown1", 1}, {"undefined1", 1}, {"undefined", 1},
                                                     {"bool", 1}, {"char", 1}, {"int2", 2}, {"uint2", 2}, {"xunknown2", 2},
                                                     {"undefined2", 2}, {"int4", 4}, {"uint4", 4}, {"xunknown4", 4},
                                                     {"undefined4", 4}, {"float4", 4}, {"int", 4}, {"int8", 8}, {"uint8", 8},
                                                     {"xunknown8", 8}, {"undefined8", 8}, {"float8", 8}};
    if (stars.size() > 1) return {base + " " + std::string(stars.size() - 1, '*'), 4};
    auto it = SIZE.find(base);
    if (it != SIZE.end()) return {base, it->second};
    return {std::nullopt, 0};
}

}  // namespace

std::optional<Access> struct_access(const X& u, const std::function<bool(const std::string&)>& is_param) {
    if (u.get("node") != "Unary" || u.get("op") != "*" || py::truthy(u.get("postfix")) || at(u, "x").get("node") != "Cast") return std::nullopt;
    const X inner = at(at(u, "x"), "x");
    std::string p;
    if (inner.get("node") == "Name") p = name_of(inner);
    else if (inner.get("node") == "Binary" && inner.get("op") == "+" && at(inner, "left").get("node") == "Name" && at(inner, "right").get("node") == "Lit")
        p = name_of(at(inner, "left"));
    else
        return std::nullopt;
    if (!is_param(p)) return std::nullopt;
    std::string q = re::escape(p);
    re::Match m = re::rx("\\((\\w+) ?(\\*+)\\)(?:\\(" + q + " \\+ (0x[0-9a-fA-F]+|\\d+)\\)|" + q + ")").fullmatch(expr(at(u, "x")));
    if (!m) return std::nullopt;
    return Access{p, m.group(1), m.group(2), m.has(3) && !m.group(3).empty() ? py::int_parse(m.group(3), 0) : 0};
}

void p_struct_fields(Nodes& nodes, const std::set<std::string>&) {
    const std::map<std::string, PlannedStruct>* planned = now->f.struct_fields;
    if (planned == nullptr || planned->empty()) return;
    std::set<std::string>& used = now->out.structs_used ? *now->out.structs_used : now->out.structs_used.emplace();
    for (auto& np : nodes) {
        const X& e = np.e;
        if (in_whole(e)) continue;
        auto a = struct_access(e, [&](const std::string& p) { return planned->count(p) != 0; });
        if (!a) continue;
        const PlannedStruct& plan = planned->at(a->param);
        auto k = struct_kind(a->base, a->stars);
        const auto f = plan.fields.find(a->off);
        if (!k.first || f == plan.fields.end() || f->second.type != *k.first) continue;
        used.insert(plan.structure);
        std::string s = plan.structure, p = a->param;
        int64_t o = a->off;
        rewrite(e, [s, p, o](const X&) { return "((" + s + " *)" + p + ")->f_" + pyx(o); });
    }
}

// ---------------------------------------------------------------------------------------------- halves read through an address
// A half of a 4-byte local or parameter read through its own address widened to a long -- `*(T *)((int4)&x + 2)`, the decompiler's
// reading of `mov ax, [bp-2]` above a far pointer it keeps whole -- is that half: `(T)((uint4)x >> 0x10)` (`+ 0`: `(T)x`). Written
// as it stood, the long is a far address of segment 0 (`(int4)&x` widens a near address), and the read faulted: SUWIN's 2:63CE
// took the selector of the function GetProcAddress gave it so (`xor ax, ax ... mov es, ax / mov ax, es:[si]`) and Setup stopped
// after its License page.
void p_halves_through_address(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex R("\\*\\s*\\(\\s*(\\w+)\\s*\\*\\s*\\)\\s*\\(\\s*\\(\\s*u?int4\\s*\\)\\s*&\\s*(\\w+)\\s*\\+\\s*(0|2)\\s*\\)");
    // (the function's own locals of four bytes alone: of a parameter, or a local of two bytes, `+ 2` is the next word -- USER's 1:2740
    // reads the segment of a far pointer it was passed so, through `void *a1`, and the back end has its own way with that)
    static const re::Regex FOUR("\\b(?:u?int4|xunknown4|LONG|DWORD)\\b|__far\\s*\\*");
    std::set<std::string> mine;
    for (auto& v : now->locals)
        if (FOUR.search(type_text(v.get("type"), loc_name(v)))) mine.insert(loc_name(v));
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") != "Unary" || e.get("op") != "*" || in_whole(e)) continue;
        re::Match m = R.fullmatch(py::strip(expr(e)));
        if (!m || !mine.count(m.group(2))) continue;
        const std::string t = m.group(1), x = m.group(2);
        const bool high = m.group(3) == "2";
        // (the local's name as it is when the text is written: a later pass may move it into the packed frame)
        rewrite(e, [t, x, high](const X&) {
            const std::string v = local_text(x);
            return high ? "(" + t + ")((uint4)" + v + " >> 0x10)" : "(" + t + ")" + v;
        });
    }
}

// ---------------------------------------------------------------------------------------------- PowerPC
void p_wide_address(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex R("0xffffffff([89a-f][0-9a-f]{7})");
    for (auto& np : nodes) {
        const X& e = np.e;
        if (at(e, "node") == "Lit" && !in_whole(e)) {
            re::Match m = R.fullmatch(lit(e));
            if (m) {
                std::string a = m.group(1);
                rewrite(e, [a](const X&) { return "0x" + a; });
            }
        }
    }
}

void p_homed_arguments(Nodes& nodes, const std::set<std::string>&) {
    static const re::Regex HOME("_?([a-z]+)Stack(000000[0-9a-f]{2})");
    const X& doc = now->doc;
    Strs names;
    for (auto& p : stmts(doc.get("params"))) {
        auto ws = py::split_ws(type_text(p.get("type"), param_name(p)));
        if (ws.empty()) py::raise("out of range", "list index out of range");
        names.push_back(py::lstrip_chars(ws.back(), "*"));
    }
    auto slot = [&](const std::string& name) -> Opt {
        re::Match m = HOME.fullmatch(name);
        if (!m) return std::nullopt;
        int64_t off = py::int_parse(m.group(2), 16);
        int64_t k = floordiv(off - 0x10, 8);
        if (0 <= k && k < (int64_t)names.size() && (off % 8 == 0 || off % 8 == 4)) return names[(size_t)k];
        return std::nullopt;
    };
    std::map<std::string, std::string> homes;
    for (auto& v : now->locals) {
        std::string n = sym_name(v);
        if (slot(n)) now->drop.insert(n);
    }
    for (auto& np : nodes)
        if (at(np.e, "node") == "Name") {
            Opt s = slot(name_of(np.e));
            if (s) homes[name_of(np.e)] = *s;
        }
    for (auto& h : homes) now->alias[h.first] = h.second;
    for (auto& np : nodes) {
        const X& e = np.e;
        X x = at(e, "node") == "ExprStmt" ? e.get("expr") : X();
        if (!x.is_none() && x.get("node") == "Assign" && !py::truthy(x.get("op")) && at(x, "target").get("node") == "Name" &&
            at(x, "value").get("node") == "Name" && !in_whole(x) && global_now(name_of(at(x, "target"))) == global_now(name_of(at(x, "value"))))
            now->gone.insert(id(e));
    }
}

}  // namespace cb::translate::ctree
