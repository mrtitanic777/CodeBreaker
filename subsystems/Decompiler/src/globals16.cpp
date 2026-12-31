// decompile/globals16.cpp -- a 16-bit module's data-segment globals by name (see globals16.hpp).
#include "decompile/globals16.hpp"

#include <format>
#include <functional>
#include <optional>
#include <set>

#include <nlohmann/json.hpp>

#include "core/json.hpp"

namespace cb::decompile::globals16 {

namespace {

// A near pointer into the data segment. (Its segment is a register's name, or an object: a segment of the module, an import's.)
bool g16_near_ds(const Json& t) {
    if (!t.is_object() || t.value("kind", "") != "ptr" || t.value("space", "") != "near") return false;
    const auto seg = t.find("seg");
    return seg != t.end() && *seg == "ds";
}

// `*(T near DS *)<number>`: a Unary * of a near pointer through DS that is a number (as the Lit itself, or a Cast of one). -> (offset,
// the pointer's `to` type), or nothing.
std::optional<std::pair<std::int64_t, const Json*>> g16_place(const Json& n) {
    if (!n.is_object() || n.value("node", "") != "Unary" || n.value("op", "") != "*") return std::nullopt;
    const auto x = n.find("x");
    if (x == n.end() || !x->is_object()) return std::nullopt;
    const Json* lit = &*x;
    const Json* ptr = nullptr;
    if (lit->value("node", "") == "Cast") {
        ptr = lit->contains("type") ? &(*lit)["type"] : nullptr;
        const auto inner = lit->find("x");
        if (inner == lit->end()) return std::nullopt;
        lit = &*inner;
    }
    if (!lit->is_object() || lit->value("node", "") != "Lit" || !lit->contains("value") || !(*lit)["value"].is_number_integer()) return std::nullopt;
    if (ptr == nullptr) ptr = lit->contains("type") ? &(*lit)["type"] : nullptr;
    if (ptr == nullptr || !g16_near_ds(*ptr)) return std::nullopt;
    const auto to = ptr->find("to");
    if (to == ptr->end()) return std::nullopt;
    return std::make_pair((*lit)["value"].get<std::int64_t>(), &*to);
}

// A type a variable may be: a number of the machine's (signed, unsigned, char, the decompiler's xunknown<n>) or a pointer.
bool g16_variable_type(const Json& t) {
    if (!t.is_object()) return false;
    const std::string kind = t.value("kind", "");
    if (kind == "i8" || kind == "i16" || kind == "i32" || kind == "u8" || kind == "u16" || kind == "u32" || kind == "char" || kind == "bool") return true;
    if (kind == "class") {
        const std::string name = t.value("name", "");
        return name == "xunknown1" || name == "xunknown2" || name == "xunknown4";
    }
    return kind == "ptr";
}

// Bytes a type takes (0: not a variable's).
int g16_size(const Json& t) {
    const std::string kind = t.value("kind", "");
    if (kind == "i8" || kind == "u8" || kind == "char" || kind == "bool") return 1;
    if (kind == "i16" || kind == "u16") return 2;
    if (kind == "i32" || kind == "u32") return 4;
    if (kind == "class") {
        const std::string name = t.value("name", "");
        return name == "xunknown1" ? 1 : name == "xunknown2" ? 2 : name == "xunknown4" ? 4 : 0;
    }
    if (kind == "ptr") return t.value("space", "") == "far" || t.value("space", "") == "near32" ? 4 : 2;
    return 0;
}
// The decompiler's "bytes, nothing more known" (xunknown<n>).
bool g16_bytes(const Json& t) { return t.value("kind", "") == "class" && t.value("name", "").starts_with("xunknown"); }
// A number (not a pointer): what one of another sign or the bytes of its size reads as its own by a cast.
bool g16_number(const Json& t) { return g16_variable_type(t) && t.value("kind", "") != "ptr"; }
bool g16_unsigned(const Json& t) {
    const std::string kind = t.value("kind", "");
    return kind == "u8" || kind == "u16" || kind == "u32" || g16_bytes(t);
}

void g16_walk(Json& n, const std::function<bool(Json&)>& visit) {
    if (n.is_object()) {
        if (visit(n)) return;
        for (auto& [k, v] : n.items()) g16_walk(v, visit);
    } else if (n.is_array()) {
        for (Json& v : n) g16_walk(v, visit);
    }
}

}  // namespace

// ---- a far pointer local held to one address of the data segment: its reads and writes are the place ---------------------------------

int fold_pointers(Json& doc) {
    // (the function's every use of each local: dereferenced, assigned as a statement of its own, or anything else)
    struct Held {
        std::set<std::int64_t> values;   // the addresses assigned
        bool other = false;              // a use that is not `*p`, or an assignment of anything but a DS address
        int derefs = 0;
    };
    std::map<std::string, Held> held;
    bool ds_assigned = false;
    std::set<std::string> plain_locals;   // (declared with nothing more than a name and a type: no frame slot of the build's)
    const auto local_of = [](const Json& n) -> std::string {
        if (!n.is_object() || n.value("node", "") != "Name" || !n.contains("sym") || !n["sym"].is_object() || n["sym"].value("kind", "") != "local") return {};
        return n["sym"].value("name", "");
    };
    const auto far_to = [](const Json& n) -> const Json* {
        if (!n.contains("type") || !n["type"].is_object() || n["type"].value("kind", "") != "ptr" || n["type"].value("space", "") != "far" ||
            !n["type"].contains("to") || !n["type"]["to"].is_object())
            return nullptr;
        return &n["type"]["to"];
    };
    // `(T near DS *)k` through any cast: k
    const auto ds_address = [](const Json& v) -> std::optional<std::int64_t> {
        const Json* x = &v;
        while (x->is_object() && x->value("node", "") == "Cast" && x->contains("x")) x = &(*x)["x"];
        if (!x->is_object() || x->value("node", "") != "Lit" || !x->contains("value") || !(*x)["value"].is_number_integer() || !x->contains("type")) return std::nullopt;
        const Json& t = (*x)["type"];
        if (!g16_near_ds(t)) return std::nullopt;
        const std::int64_t k = (*x)["value"].get<std::int64_t>();
        if (k <= 0 || k > 0xFFFF) return std::nullopt;
        return k;
    };
    const auto plain_assign = [](const Json& st) -> const Json* {
        if (!st.is_object() || st.value("node", "") != "ExprStmt" || !st.contains("expr") || !st["expr"].is_object()) return nullptr;
        const Json& a = st["expr"];
        if (a.value("node", "") != "Assign" || !a.contains("target") || !a.contains("value")) return nullptr;
        if (a.contains("op") && a["op"].is_string() && !a["op"].get<std::string>().empty() && a["op"] != "=") return nullptr;
        return &a;
    };
    std::function<void(const Json&)> scan = [&](const Json& n) {
        if (n.is_array()) {
            for (const Json& v : n) scan(v);
            return;
        }
        if (!n.is_object()) return;
        const std::string node = n.value("node", "");
        if (node == "Local" && n.contains("sym") && n["sym"].is_object()) {
            bool plain = true;
            for (const auto& [k, v] : n.items()) plain = plain && (k == "node" || k == "sym" || k == "type" || k == "origin");
            if (plain) plain_locals.insert(n["sym"].value("name", ""));
            return;
        }
        if (const Json* a = plain_assign(n)) {
            if (const std::string p = local_of((*a)["target"]); !p.empty()) {
                if (const auto k = ds_address((*a)["value"]); k && far_to((*a)["target"]) != nullptr) held[p].values.insert(*k);
                else held[p].other = true;
                if (p == "unaff_DS") ds_assigned = true;
                scan((*a)["value"]);
                return;
            }
        }
        if (node == "Assign" && n.contains("target") && local_of(n["target"]) == "unaff_DS") ds_assigned = true;
        if (node == "Unary" && n.value("op", "") == "*" && !n.value("postfix", false) && n.contains("x"))
            if (const std::string p = local_of(n["x"]); !p.empty() && far_to(n["x"]) != nullptr) {
                ++held[p].derefs;
                return;
            }
        if (const std::string p = local_of(n); !p.empty()) held[p].other = true;
        for (const auto& [k, v] : n.items()) scan(v);
    };
    scan(doc);
    if (ds_assigned) return 0;   // (the address was made far with DS as it was then: one segment only if DS never changes)
    std::map<std::string, std::int64_t> fold;
    for (const auto& [p, h] : held)
        if (!h.other && h.values.size() == 1 && h.derefs > 0 && plain_locals.contains(p)) fold[p] = *h.values.begin();
    if (fold.empty()) return 0;
    int folded = 0;
    // `*p` -> `*(T near DS *)k`; the assignments and the declaration go
    std::function<void(Json&)> rewrite = [&](Json& n) {
        if (n.is_array()) {
            for (auto it = n.begin(); it != n.end();) {
                bool gone = false;
                if (const Json* a = plain_assign(*it)) gone = fold.contains(local_of((*a)["target"]));
                if (it->is_object() && it->value("node", "") == "Local" && it->contains("sym") && (*it)["sym"].is_object())
                    gone = gone || fold.contains((*it)["sym"].value("name", ""));
                if (gone) {
                    it = n.erase(it);
                } else {
                    rewrite(*it);
                    ++it;
                }
            }
            return;
        }
        if (!n.is_object()) return;
        if (n.value("node", "") == "Unary" && n.value("op", "") == "*" && n.contains("x"))
            if (const auto f = fold.find(local_of(n["x"])); f != fold.end()) {
                const Json near = {{"kind", "ptr"}, {"space", "near"}, {"to", *far_to(n["x"])}, {"seg", "ds"}};
                n["x"] = {{"node", "Cast"}, {"type", near},
                          {"x", {{"node", "Lit"}, {"type", near}, {"value", f->second}, {"text", std::format("0x{:x}", f->second)}}}};
                ++folded;
                return;
            }
        for (auto& [k, v] : n.items()) rewrite(v);
    };
    rewrite(doc);
    return folded;
}

void collect(const Json& doc, Uses& uses) {
    Json copy = doc;   // (the walk takes a mutable tree; nothing is changed)
    fold_pointers(copy);   // (as the function will be written: a far pointer held to a global's address is the global)
    g16_walk(copy, [&](Json& n) {
        if (const auto p = g16_place(n)) ++uses[p->first][json::dump(*p->second, json::Style::Compact)];
        return false;
    });
}

Table decide(const Uses& uses, std::int64_t data_size) {
    Table out;
    for (const auto& [offset, types] : uses) {
        if (offset < 0 || offset >= data_size) continue;
        // one type, with what is read or written of it as bytes alone (xunknown<n> of its size) beside it: that type; or numbers of one
        // size and either sign (a word read as int here, as WORD there): the type most of its uses have, the others reading it by a cast
        std::optional<std::string> real, bytes;
        std::optional<int> size;
        bool one = true, numbers = true;
        std::string most;
        std::int64_t most_n = -1;
        for (const auto& [text, n] : types) {
            const Json t = json::parse(text);
            const int s = g16_size(t);
            if (!g16_variable_type(t) || s == 0 || (size && *size != s)) one = numbers = false;
            size = s;
            numbers = numbers && g16_number(t);
            if (!g16_bytes(t) && n > most_n) {
                most = text;
                most_n = n;
            }
            if (g16_bytes(t)) bytes = text;
            else if (real && *real != text) one = false;
            else real = text;
        }
        if (one) {
            out[offset] = {std::format("g_{:04x}", offset), real ? *real : *bytes};
            continue;
        }
        if (numbers && size && most_n >= 0) {
            out[offset] = {std::format("g_{:04x}", offset), most};
            continue;
        }
        // numbers of two sizes, a long and its low word (a file position, or a far pointer's offset beside its segment): the long, its
        // low word read by a cast to the word (the same load); a store of the word alone keeps the place
        std::string wide;
        std::int64_t wide_n = -1;
        bool longs = true;
        for (const auto& [text, n] : types) {
            const Json t = json::parse(text);
            const int s = g16_size(t);
            longs = longs && g16_number(t) && (s == 2 || s == 4);
            if (s == 4 && (g16_bytes(t) ? wide_n < 0 : n > wide_n || g16_bytes(json::parse(wide)))) {   // (a real type over its bytes)
                wide = text;
                wide_n = n;
            }
        }
        if (longs && wide_n >= 0 && offset + 4 <= data_size) out[offset] = {std::format("g_{:04x}", offset), wide};
    }
    return out;
}

std::string c_type(const Json& t) {
    const std::string kind = t.value("kind", "");
    if (kind == "i8") return "int1";
    if (kind == "u8") return "uint1";
    if (kind == "i16") return "int2";
    if (kind == "u16") return "uint2";
    if (kind == "i32") return "int4";
    if (kind == "u32") return "uint4";
    if (kind == "char" || kind == "bool") return kind;
    if (kind == "class") return t.value("name", "xunknown2");
    if (kind == "ptr") {
        const auto to = t.find("to");
        const std::string pointee = to != t.end() && to->is_object() && to->value("kind", "") != "void" ? c_type(*to) : "void";
        return pointee + (t.value("space", "") == "far" ? " __far *" : t.value("space", "") == "near32" ? " __near32 *" : " *");
    }
    return "xunknown2";
}

int name(Json& doc, const Table& table) {
    int named = 0;
    // a use of the place as the global's type, or as its bytes alone where that is the same: a store (the value's bits go in alike), or
    // a load where the global is unsigned (xunknown<n> is unsigned)
    // A use as a number of the other sign: a load reads the global by a cast to the type it was read as (the same bits, the same
    // expression); a plain store stores into it (C converts the value); anything else of it -- its address, ++, a compound assignment,
    // where the sign would change what is done -- keeps the place.
    const auto rename = [&](Json& n, bool stored, bool lvalue) {
        const auto p = g16_place(n);
        if (!p) return false;
        const auto g = table.find(p->first);
        if (g == table.end()) return false;
        const std::string used = json::dump(*p->second, json::Style::Compact);
        const Json global = json::parse(g->second.type);
        bool cast = false;
        if (used != g->second.type) {
            if (g16_bytes(*p->second) && g16_size(*p->second) == g16_size(global) && (stored || g16_unsigned(global))) {
            } else if (g16_number(*p->second) && g16_number(global) && g16_size(*p->second) == g16_size(global) && !lvalue) {
                cast = !stored;
            } else if (g16_number(*p->second) && g16_number(global) && g16_size(*p->second) == 2 && g16_size(global) == 4 && !lvalue && !stored) {
                cast = true;   // (a long's low word, read)
            } else {
                return false;
            }
        }
        Json origin = n.contains("origin") ? n["origin"] : Json();
        Json read_as = *p->second;
        Json name = Json::object();
        name["node"] = "Name";
        if (!origin.is_null()) name["origin"] = origin;
        name["type"] = global;
        name["sym"] = Json{{"kind", "global"}, {"name", g->second.name}};
        n = cast ? Json{{"node", "Cast"}, {"type", std::move(read_as)}, {"x", std::move(name)}} : std::move(name);
        ++named;
        return true;
    };
    std::function<bool(Json&)> walker;
    walker = [&](Json& n) {
        const std::string node = n.value("node", "");
        // (a place kept where it is an lvalue is not then read as a load: its children are walked, not it)
        const auto rest = [&](const char* except) {
            for (auto& [k, v] : n.items())
                if (k != except) g16_walk(v, walker);
            return true;
        };
        if (node == "Assign" && n.contains("target")) {
            const bool compound = n.contains("op") && n["op"].is_string() && !n["op"].get<std::string>().empty() && n["op"] != "=";
            if (!rename(n["target"], true, compound) && g16_place(n["target"])) return rest("target");
            return false;
        }
        if (node == "Unary" && n.contains("x")) {
            const std::string op = n.value("op", "");
            if (op == "&" || op.find("++") != std::string::npos || op.find("--") != std::string::npos) {
                // (its address, or stepped: only as the global's own type)
                if (!rename(n["x"], false, true) && g16_place(n["x"])) return rest("x");
                return false;
            }
        }
        return rename(n, false, false);
    };
    g16_walk(doc, walker);
    return named;
}

namespace {

struct G16Index {
    std::int64_t base = 0;
    int size = 0;
    const Json* elem = nullptr;
    const Json* index = nullptr;
};

std::optional<std::int64_t> g16_lit_value(const Json& n) {
    if (!n.is_object() || n.value("node", "") != "Lit" || !n.contains("value") || !n["value"].is_number_integer()) return std::nullopt;
    std::int64_t v = n["value"].get<std::int64_t>();
    if (v >= 0x8000 && v <= 0xFFFF) v -= 0x10000;   // (an offset as a signed word)
    return v;
}

// `*(T near DS *)(E * n + B)` (either order of the sum) -> its base, n, T, E
std::optional<G16Index> g16_index(const Json& n) {
    if (!n.is_object() || n.value("node", "") != "Unary" || n.value("op", "") != "*" || !n.contains("x")) return std::nullopt;
    const Json& c = n["x"];
    if (c.value("node", "") != "Cast" || !c.contains("type") || !c.contains("x")) return std::nullopt;
    const Json& ptr = c["type"];
    if (!g16_near_ds(ptr) || !ptr.contains("to")) return std::nullopt;
    const Json& sum = c["x"];
    if (sum.value("node", "") != "Binary" || sum.value("op", "") != "+" || !sum.contains("left") || !sum.contains("right")) return std::nullopt;
    for (const auto& [scaled, lit] : {std::pair{&sum["left"], &sum["right"]}, std::pair{&sum["right"], &sum["left"]}}) {
        const auto base = g16_lit_value(*lit);
        if (!base || scaled->value("node", "") != "Binary" || scaled->value("op", "") != "*" || !scaled->contains("left") || !scaled->contains("right")) continue;
        const auto k = g16_lit_value((*scaled)["right"]);
        const int size = g16_size(ptr["to"]);
        if (!k || size < 2 || *k != size || !g16_variable_type(ptr["to"])) continue;
        return G16Index{*base, size, &ptr["to"], &(*scaled)["left"]};
    }
    return std::nullopt;
}

}  // namespace

void collect_tables(const Json& doc, TableUses& uses) {
    Json copy = doc;
    g16_walk(copy, [&](Json& n) {
        if (const auto i = g16_index(n)) ++uses[{i->size, i->base}][json::dump(*i->elem, json::Style::Compact)];
        return false;
    });
}

Arrays decide_tables(const TableUses& uses, std::int64_t data_size, const Table& scalars) {
    Arrays out;
    for (const auto& [where, types] : uses) {
        const auto& [size, base] = where;
        if (base < 0 || base >= data_size || types.size() != 1) continue;
        const std::string name = std::format("g_{:04x}", base);
        bool taken = false;
        for (const auto& [off, g] : scalars) taken = taken || g.name == name;
        if (taken) continue;
        out[base] = {name, types.begin()->first, size};
    }
    return out;
}

int name_tables(Json& doc, const Arrays& arrays, std::int64_t data_size) {
    int named = 0;
    g16_walk(doc, [&](Json& n) {
        const auto i = g16_index(n);
        if (!i) return false;
        // the array, or the one a whole number of elements away from a base outside the segment
        const Array* array = nullptr;
        std::int64_t base = 0;
        if (const auto a = arrays.find(i->base); a != arrays.end()) {
            array = &a->second;
            base = a->first;
        } else if (i->base < 0 || i->base >= data_size) {
            for (const auto& [b, a2] : arrays) {
                if (a2.size != i->size || (b - i->base) % i->size != 0) continue;
                if (array != nullptr) return false;   // (two: which is not known)
                array = &a2;
                base = b;
            }
        }
        if (array == nullptr || json::dump(*i->elem, json::Style::Compact) != array->elem) return false;
        const Json elem = json::parse(array->elem);
        Json index = *i->index;
        const std::int64_t bias = (base - i->base) / i->size;   // E * n + B = base + (E - bias) * n
        if (bias != 0) {
            const Json t = index.contains("type") ? index["type"] : Json{{"kind", "i16"}};
            index = {{"node", "Binary"}, {"type", t}, {"op", bias > 0 ? "-" : "+"}, {"left", std::move(index)},
                     {"right", {{"node", "Lit"}, {"type", t}, {"value", bias > 0 ? bias : -bias}, {"text", std::format("0x{:x}", bias > 0 ? bias : -bias)}}}};
        }
        Json origin = n.contains("origin") ? n["origin"] : Json();
        Json arr = {{"node", "Name"}, {"type", {{"kind", "ptr"}, {"space", "near"}, {"to", elem}, {"seg", "ds"}}}, {"sym", {{"kind", "global"}, {"name", array->name}}}};
        n = {{"node", "Index"}, {"type", elem}, {"arr", std::move(arr)}, {"index", std::move(index)}};
        if (!origin.is_null()) n["origin"] = origin;
        ++named;
        return true;
    });
    return named;
}


// ---- the data segment's addresses: MK_FP(DS, k) is the global at k ------------------------------------------------------------------

int name_addresses(Json& doc, const Table& globals, const Arrays& arrays, std::int64_t data_size, const std::set<std::string>& prototyped,
                   std::set<std::int64_t>& bytes) {
    // (DS: the register on entry, unaff_DS, never assigned in the function -- the module's data segment)
    bool ds_assigned = false, ss_assigned = false;
    std::set<std::string> arrays_local;   // (the function's locals that are arrays)
    std::function<void(const Json&)> scan = [&](const Json& n) {
        if (n.is_object()) {
            if (n.value("node", "") == "Assign" && n.contains("target") && n["target"].value("node", "") == "Name" &&
                n["target"].value("sym", Json::object()).value("name", "") == "unaff_DS")
                ds_assigned = true;
            if (n.value("node", "") == "Assign" && n.contains("target") && n["target"].value("node", "") == "Name" &&
                n["target"].value("sym", Json::object()).value("name", "") == "unaff_SS")
                ss_assigned = true;
            if (n.value("node", "") == "Local" && n.contains("type") && n["type"].value("kind", "") == "array")
                arrays_local.insert(n.value("sym", Json::object()).value("name", ""));
            for (const auto& [k, v] : n.items()) scan(v);
        } else if (n.is_array()) {
            for (const Json& v : n) scan(v);
        }
    };
    scan(doc);
    const auto is_reg = [](const Json& n, const char* reg) {
        const Json* v = &n;
        while (v->is_object() && v->value("node", "") == "Cast" && v->contains("x")) v = &(*v)["x"];
        return v->is_object() && v->value("node", "") == "Name" && v->value("sym", Json::object()).value("kind", "") == "local" &&
               v->value("sym", Json::object()).value("name", "") == reg;
    };
    const auto is_ds = [&](const Json& n) { return !ds_assigned && is_reg(n, "unaff_DS"); };
    const auto is_ss = [&](const Json& n) { return !ss_assigned && is_reg(n, "unaff_SS"); };
    const auto number = [](const Json& n) -> std::optional<std::int64_t> {
        const Json* v = &n;
        while (v->is_object() && v->value("node", "") == "Cast" && v->contains("x")) v = &(*v)["x"];
        if (!v->is_object() || v->value("node", "") != "Lit" || !v->contains("value") || !(*v)["value"].is_number_integer()) return std::nullopt;
        return (*v)["value"].get<std::int64_t>();
    };
    int named = 0;
    // (only an argument of an import called by its prototype: the prototype's far pointer makes the near address far, with DS)
    const auto mk_fp = [&](const Json& n) {
        return n.is_object() && n.value("node", "") == "Call" && n.value("target", Json::object()).value("sym", Json::object()).value("name", "") == "MK_FP" &&
               n.contains("args") && n["args"].is_array() && n["args"].size() == 2 && (is_ds(n["args"][0]) || is_ss(n["args"][0]));
    };
    std::function<void(Json&)> walk;
    const auto address = [&](Json& n) {
        if (is_ss(n["args"][0])) {   // MK_FP(SS, (int)a) -> a, the local array (or &x, a local's address): on the stack, which is SS
            const Json& off = n["args"][1];
            const Json* x = off.value("node", "") == "Cast" && off.contains("x") ? &off["x"] : &off;
            const bool array = x->value("node", "") == "Name" && x->value("sym", Json::object()).value("kind", "") == "local" &&
                               arrays_local.contains(x->value("sym", Json::object()).value("name", ""));
            const bool addr = x->value("node", "") == "Unary" && x->value("op", "") == "&" && x->contains("x") && (*x)["x"].value("node", "") == "Name" &&
                              (*x)["x"].value("sym", Json::object()).value("kind", "") == "local";
            if (!array && !addr) return;
            Json local = *x;
            n = std::move(local);
            ++named;
            return;
        }
        const auto k = number(n["args"][1]);
        if (!k || *k <= 0 || *k >= data_size) return;
        // (a global or an array there keeps the MK_FP: its name is a near place, whose far conversion Watcom folds as a number -- 0:k)
        if (globals.contains(*k) || arrays.contains(*k)) return;
        bytes.insert(*k);
        n = Json({{"node", "Name"}, {"type", {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "u8"}}}}},
                  {"sym", {{"kind", "global"}, {"name", std::format("g_{:04x}", *k)}}}});
        ++named;
    };
    walk = [&](Json& n) {
        if (n.is_array()) {
            for (Json& v : n) walk(v);
            return;
        }
        if (!n.is_object()) return;
        for (auto& [k, v] : n.items()) walk(v);
        if (n.value("node", "") == "Call" && n.contains("args") && n["args"].is_array() &&
            prototyped.contains(n.value("target", Json::object()).value("sym", Json::object()).value("name", "")))
            for (Json& arg : n["args"])
                if (mk_fp(arg)) address(arg);
    };
    walk(doc);
    return named;
}

}  // namespace cb::decompile::globals16
