// decompile/structs16.cpp -- a 16-bit module's structure behind a table of handles (see structs16.hpp).
#include "decompile/structs16.hpp"

#include <format>
#include <functional>
#include <optional>
#include <set>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/json.hpp"
#include "decompile/globals16.hpp"

namespace cb::decompile::structs16 {

namespace {

void s16_walk(Json& n, const std::function<bool(Json&)>& visit) {
    if (n.is_object()) {
        if (visit(n)) return;
        for (auto& [k, v] : n.items()) s16_walk(v, visit);
    } else if (n.is_array()) {
        for (Json& v : n) s16_walk(v, visit);
    }
}

const Json& s16_uncast(const Json& n) {
    const Json* v = &n;
    while (v->is_object() && v->value("node", "") == "Cast" && v->contains("x")) v = &(*v)["x"];
    return *v;
}

std::string s16_name(const Json& n, const char* kind) {
    if (!n.is_object() || n.value("node", "") != "Name" || !n.contains("sym") || !n["sym"].is_object()) return {};
    return n["sym"].value("kind", "") == kind ? n["sym"].value("name", "") : std::string();
}

int s16_size(const Json& t) {
    if (!t.is_object()) return 0;
    const std::string k = t.value("kind", "");
    if (k == "i8" || k == "u8" || k == "char" || k == "bool") return 1;
    if (k == "i16" || k == "u16") return 2;
    if (k == "i32" || k == "u32") return 4;
    if (k == "class") {
        const std::string n = t.value("name", "");
        return n == "xunknown1" ? 1 : n == "xunknown2" ? 2 : n == "xunknown4" ? 4 : 0;
    }
    if (k == "ptr") return t.value("space", "") == "far" ? 4 : 2;
    return 0;
}
bool s16_bytes(const Json& t) { return t.is_object() && t.value("kind", "") == "class" && t.value("name", "").starts_with("xunknown"); }

// The table a far pointer local of the function is the structure of: {pointer: table}.
std::map<std::string, std::string> s16_pointers(const Json& original, const ImportNames& imports) {
    Json doc = original;
    std::map<std::string, int> assigned;
    std::map<std::string, Json> value_of;
    std::map<std::string, std::set<std::string>> stored_in;   // local -> the tables it is stored into
    s16_walk(doc, [&](Json& n) {
        const std::string node = n.value("node", "");
        if (node == "Assign" && n.contains("target") && n.contains("value")) {
            const Json& t = s16_uncast(n["target"]);
            if (const std::string l = s16_name(t, "local"); !l.empty()) {
                ++assigned[l];
                value_of[l] = n["value"];
            }
            if (t.value("node", "") == "Index" && t.contains("arr"))
                if (const std::string g = s16_name(t["arr"], "global"); !g.empty())
                    if (const std::string h = s16_name(s16_uncast(n["value"]), "local"); !h.empty()) stored_in[h].insert(g);
        }
        if (node == "Unary" && n.contains("x")) {
            const std::string op = n.value("op", "");
            if (op == "&" || op.find("++") != std::string::npos || op.find("--") != std::string::npos)
                if (const std::string l = s16_name(s16_uncast(n["x"]), "local"); !l.empty()) assigned[l] += 2;
        }
        return false;
    });
    // for each lock p = GlobalLock(h) in a list of statements, the value of the nearest h = ... before it in that list
    std::map<std::string, Json> read_before;
    const auto assign_of = [](const Json& st) -> const Json* {
        if (!st.is_object() || st.value("node", "") != "ExprStmt" || !st.contains("expr") || st["expr"].value("node", "") != "Assign") return nullptr;
        return &st["expr"];
    };
    std::function<void(const Json&)> lists = [&](const Json& n) {
        if (n.is_array()) {
            for (std::size_t j = 0; j < n.size(); ++j) {
                const Json* a = assign_of(n[j]);
                if (a == nullptr || !a->contains("target") || !a->contains("value")) continue;
                const std::string p = s16_name((*a)["target"], "local");
                const Json& call = s16_uncast((*a)["value"]);
                if (p.empty() || call.value("node", "") != "Call" || !call.contains("args") || !call["args"].is_array() || call["args"].size() != 1) continue;
                const std::string h = s16_name(s16_uncast(call["args"][0]), "local");
                if (h.empty()) continue;
                for (std::size_t b = j; b-- > 0;) {
                    const Json* before = assign_of(n[b]);
                    if (before != nullptr && s16_name((*before)["target"], "local") == h) {
                        read_before[p] = (*before)["value"];
                        break;
                    }
                    // (a statement between that assigns it anywhere inside: not known)
                    bool writes = false;
                    Json copy = n[b];
                    s16_walk(copy, [&](Json& x) {
                        if (x.value("node", "") == "Assign" && x.contains("target") && s16_name(s16_uncast(x["target"]), "local") == h) writes = true;
                        return writes;
                    });
                    if (writes) break;
                }
            }
            for (const Json& v : n) lists(v);
        } else if (n.is_object()) {
            for (const auto& [k, v] : n.items()) lists(v);
        }
    };
    lists(doc);
    std::map<std::string, std::string> out;
    for (const auto& [p, value] : value_of) {
        if (assigned[p] != 1) continue;
        const Json& call = s16_uncast(value);
        if (call.value("node", "") != "Call" || !call.contains("args") || !call["args"].is_array() || call["args"].size() != 1) continue;
        const std::string callee = call.value("target", Json::object()).value("sym", Json::object()).value("name", "");
        const auto real = imports.find(callee);
        if (real == imports.end() || real->second != "GlobalLock") continue;
        const std::string h = s16_name(s16_uncast(call["args"][0]), "local");
        if (h.empty()) continue;
        // the handle's table: one it is stored into, or the one it is read from -- by its one assignment, or (a local the decompiler
        // reuses) by the statement just before the lock that assigns it, in the same list
        std::set<std::string> tables = stored_in[h];
        std::optional<Json> from;
        if (assigned[h] == 1) from = value_of[h];
        else if (const auto r = read_before.find(p); r != read_before.end()) from = r->second;
        if (from) {
            const Json& f = s16_uncast(*from);
            if (f.value("node", "") == "Index" && f.contains("arr"))
                if (const std::string g = s16_name(f["arr"], "global"); !g.empty()) tables.insert(g);
        }
        if (tables.size() == 1) out[p] = *tables.begin();
    }
    return out;
}

struct S16Field {
    std::string pointer;
    std::int64_t offset = 0;
    const Json* type = nullptr;
};

// `*(T __far *)((BYTE __far *)p + k)` or `*p`: the field read or written there.
std::optional<S16Field> s16_field(const Json& n, const std::map<std::string, std::string>& pointers) {
    if (!n.is_object() || n.value("node", "") != "Unary" || n.value("op", "") != "*" || !n.contains("x")) return std::nullopt;
    // (its type: the Unary's, else what the pointer it reads through points to)
    const Json* type = n.contains("type") && n["type"].is_object() ? &n["type"] : nullptr;
    if (type == nullptr && n["x"].contains("type") && n["x"]["type"].is_object() && n["x"]["type"].contains("to")) type = &n["x"]["type"]["to"];
    if (type == nullptr) return std::nullopt;
    const Json& x = s16_uncast(n["x"]);
    if (const std::string p = s16_name(x, "local"); !p.empty() && pointers.contains(p)) return S16Field{p, 0, type};
    if (x.value("node", "") != "Binary" || x.value("op", "") != "+" || !x.contains("left") || !x.contains("right")) return std::nullopt;
    const std::string p = s16_name(s16_uncast(x["left"]), "local");
    const Json& k = x["right"];
    if (p.empty() || !pointers.contains(p) || k.value("node", "") != "Lit" || !k.contains("value") || !k["value"].is_number_integer()) return std::nullopt;
    // (the sum in bytes: its base a byte pointer)
    const Json& base = x["left"];
    if (base.value("node", "") != "Cast" || !base.contains("type") || base["type"].value("kind", "") != "ptr" || s16_size(base["type"].value("to", Json())) != 1)
        return std::nullopt;
    return S16Field{p, k["value"].get<std::int64_t>(), type};
}

// Every use of each pointer is a field, its one assignment, a comparison, a call's argument: the pointers that keep to that.
std::map<std::string, std::string> s16_kept(const Json& original, std::map<std::string, std::string> pointers) {
    Json doc = original;
    std::map<std::string, int> uses, allowed;
    s16_walk(doc, [&](Json& n) {
        if (const std::string l = s16_name(n, "local"); !l.empty() && pointers.contains(l)) ++uses[l];
        if (const auto f = s16_field(n, pointers)) ++allowed[f->pointer];
        const std::string node = n.value("node", "");
        if (node == "Assign" && n.contains("target")) {
            if (const std::string l = s16_name(n["target"], "local"); !l.empty()) ++allowed[l];
            // (copied into another by a cast -- piVar3 = (int __far *)lpMem: the copy is the cast's type)
            if (n.contains("value") && n["value"].value("node", "") == "Cast" && s16_name(n["target"], "local") != s16_name(s16_uncast(n["value"]), "local"))
                if (const std::string l = s16_name(s16_uncast(n["value"]), "local"); !l.empty()) ++allowed[l];
        }
        if (node == "Binary" && (n.value("op", "") == "==" || n.value("op", "") == "!=") && n.contains("left") && n.contains("right"))
            for (const char* side : {"left", "right"})
                if (const std::string l = s16_name(s16_uncast(n[side]), "local"); !l.empty()) ++allowed[l];
        if (node == "Call" && n.contains("args") && n["args"].is_array())
            for (const Json& a : n["args"])
                if (const std::string l = s16_name(s16_uncast(a), "local"); !l.empty()) ++allowed[l];
        return false;
    });
    for (auto it = pointers.begin(); it != pointers.end();) it = uses[it->first] == allowed[it->first] ? std::next(it) : pointers.erase(it);
    return pointers;
}

std::string s16_field_name(std::int64_t offset) { return std::format("f_{:x}", offset); }

}  // namespace

void collect(const Json& doc, const ImportNames& imports, Uses& uses) {
    const auto all = s16_pointers(doc, imports);
    const auto pointers = s16_kept(doc, all);
    Json copy = doc;
    s16_walk(copy, [&](Json& n) {
        if (const auto f = s16_field(n, pointers)) {
            const int size = s16_size(*f->type);
            const std::string& table = pointers.at(f->pointer);
            if (size == 0) uses.conflict[table] = true;
            else ++uses.fields[table][f->offset][{size, json::dump(*f->type, json::Style::Compact)}];
        }
        return false;
    });
}

Structs decide(const Uses& uses) {
    Structs out;
    for (const auto& [table, fields] : uses.fields) {
        if (const auto c = uses.conflict.find(table); c != uses.conflict.end() && c->second) continue;
        Json list = Json::array();
        std::int64_t end = 0;
        bool ok = true;
        for (const auto& [offset, types] : fields) {
            std::set<int> sizes;
            std::string best, bytes;
            std::int64_t best_n = -1;
            for (const auto& [st, n] : types) {
                sizes.insert(st.first);
                if (s16_bytes(json::parse(st.second))) bytes = st.second;
                else if (n > best_n) {
                    best = st.second;
                    best_n = n;
                }
            }
            if (sizes.size() != 1 || offset < end) {   // (two sizes at one offset, or overlapping the field before)
                ok = false;
                break;
            }
            const std::string type = best_n >= 0 ? best : bytes;
            list.push_back({{"name", s16_field_name(offset)}, {"offset", offset}, {"type", json::parse(type)}});
            end = offset + *sizes.begin();
        }
        if (!ok || list.empty()) continue;
        const std::string name = "s_" + (table.starts_with("g_") ? table.substr(2) : table);
        out[table] = {name, {{"kind", "record"}, {"size", end}, {"fields", std::move(list)}, {"name", name}, {"role", "struct"}, {"packed", true}}};
    }
    return out;
}

std::string declaration(const Struct& s) {
    std::string body;
    std::int64_t at = 0;
    for (const Json& f : s.type["fields"]) {
        const std::int64_t off = f["offset"].get<std::int64_t>();
        if (off > at) body += std::format(" uint1 _pad_{:x}[{}];", at, off - at);
        body += " " + globals16::c_type(f["type"]) + " " + f["name"].get<std::string>() + ";";
        at = off + s16_size(f["type"]);
    }
    return "typedef _Packed struct " + s.name + " {" + body + " } " + s.name + ";";
}

int name(Json& doc, const ImportNames& imports, const Structs& structs) {
    auto pointers = s16_kept(doc, s16_pointers(doc, imports));
    for (auto it = pointers.begin(); it != pointers.end();) it = structs.contains(it->second) ? std::next(it) : pointers.erase(it);
    if (pointers.empty()) return 0;
    int named = 0;
    const auto record_ptr = [&](const std::string& p) {
        return Json{{"kind", "ptr"}, {"space", "far"}, {"to", structs.at(pointers.at(p)).type}};
    };
    // (*p: the C back end writes a field of it as p->f)
    const auto through = [&](const std::string& p) {
        return Json{{"node", "Unary"}, {"type", structs.at(pointers.at(p)).type}, {"op", "*"},
                    {"x", {{"node", "Name"}, {"type", record_ptr(p)}, {"sym", {{"kind", "local"}, {"name", p}}}}}};
    };
    const auto field_type = [&](const std::string& p, std::int64_t offset) -> std::optional<Json> {
        for (const Json& f : structs.at(pointers.at(p)).type["fields"])
            if (f["offset"].get<std::int64_t>() == offset) return Json(f["type"]);
        return std::nullopt;
    };
    // the fields, then every name of the pointers retyped
    std::function<bool(Json&)> fields = [&](Json& n) {
        const std::string node = n.value("node", "");
        if (node == "Assign" && n.contains("target") && n.contains("value")) {
            if (const auto f = s16_field(n["target"], pointers)) {
                const auto t = field_type(f->pointer, f->offset);
                if (t && s16_size(*t) == s16_size(*f->type)) {   // (a store: C converts the value)
                    n["target"] = {{"node", "Select"}, {"type", *t}, {"obj", through(f->pointer)}, {"sym", {{"kind", "field"}, {"name", s16_field_name(f->offset)}}}};
                    ++named;
                }
                s16_walk(n["value"], fields);
                return true;
            }
        }
        if (const auto f = s16_field(n, pointers)) {
            const auto t = field_type(f->pointer, f->offset);
            if (!t || s16_size(*t) != s16_size(*f->type)) return false;
            const Json read_as = *f->type;
            Json sel = {{"node", "Select"}, {"type", *t}, {"obj", through(f->pointer)}, {"sym", {{"kind", "field"}, {"name", s16_field_name(f->offset)}}}};
            // (read as another type of its size: by a cast to it, the same load)
            n = read_as == *t ? std::move(sel) : Json{{"node", "Cast"}, {"type", read_as}, {"x", std::move(sel)}};
            ++named;
            return true;
        }
        return false;
    };
    s16_walk(doc, fields);
    s16_walk(doc, [&](Json& n) {
        if (const std::string l = s16_name(n, "local"); !l.empty() && pointers.contains(l)) n["type"] = record_ptr(l);
        if (n.value("node", "") == "Local" && n.contains("sym") && n["sym"].is_object())
            if (const std::string l = n["sym"].value("name", ""); pointers.contains(l)) n["type"] = record_ptr(l);
        // its one assignment: the value as the structure's pointer
        if (n.value("node", "") == "Assign" && n.contains("target") && n.contains("value"))
            if (const std::string l = s16_name(n["target"], "local"); !l.empty() && pointers.contains(l)) {
                Json& v = n["value"];
                if (v.value("node", "") == "Cast") v["type"] = record_ptr(l);
                else v = {{"node", "Cast"}, {"type", record_ptr(l)}, {"x", v}};
            }
        return false;
    });
    return named;
}

}  // namespace cb::decompile::structs16
