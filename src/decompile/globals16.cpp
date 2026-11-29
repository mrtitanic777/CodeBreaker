// decompile/globals16.cpp -- a 16-bit module's data-segment globals by name (see globals16.hpp).
#include "decompile/globals16.hpp"

#include <format>
#include <functional>
#include <optional>

#include <nlohmann/json.hpp>

#include "core/json.hpp"

namespace cb::decompile::globals16 {

namespace {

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
    if (ptr == nullptr || !ptr->is_object() || ptr->value("kind", "") != "ptr" || ptr->value("space", "") != "near" || ptr->value("seg", "") != "ds")
        return std::nullopt;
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
    if (kind == "ptr") return t.value("space", "") == "far" ? 4 : 2;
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

void collect(const Json& doc, Uses& uses) {
    Json copy = doc;   // (the walk takes a mutable tree; nothing is changed)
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
        return pointee + (t.value("space", "") == "far" ? " __far *" : " *");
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
    if (!ptr.is_object() || ptr.value("kind", "") != "ptr" || ptr.value("space", "") != "near" || ptr.value("seg", "") != "ds" || !ptr.contains("to")) return std::nullopt;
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

}  // namespace cb::decompile::globals16
