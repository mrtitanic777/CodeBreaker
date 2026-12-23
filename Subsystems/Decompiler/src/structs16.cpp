// decompile/structs16.cpp -- a 16-bit module's structure behind a table of handles (see structs16.hpp).
#include "decompile/structs16.hpp"

#include <format>
#include <functional>
#include <optional>
#include <set>
#include <string_view>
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
    if (k == "ptr") return t.value("space", "") == "far" || t.value("space", "") == "near32" ? 4 : 2;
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
    const Json* index = nullptr;   // an element of a byte array inside the block, at this index (p + i + k)
    bool address = false;          // the field's address, not the field (`(WORD __far *)((BYTE __far *)p + k)`)
};

// The terms of a sum, through its +.
void s16_terms(const Json& e, std::vector<const Json*>& out) {
    if (e.is_object() && e.value("node", "") == "Binary" && e.value("op", "") == "+" && e.contains("left") && e.contains("right")) {
        s16_terms(e["left"], out);
        s16_terms(e["right"], out);
    } else {
        out.push_back(&e);
    }
}

// `(BYTE __far *)p + k`, `(BYTE __far *)p + i + k`: the pointer, the bytes and the index (one term that is not a number, or none).
struct S16Sum {
    std::string pointer;
    std::int64_t offset = 0;
    const Json* index = nullptr;
};
std::optional<S16Sum> s16_sum(const Json& x, const std::map<std::string, std::string>& pointers) {
    if (x.value("node", "") != "Binary" || x.value("op", "") != "+") return std::nullopt;
    std::vector<const Json*> terms;
    s16_terms(x, terms);
    // (the sum in bytes: its first term a byte pointer)
    const Json& base = *terms[0];
    if (base.value("node", "") != "Cast" || !base.contains("type") || base["type"].value("kind", "") != "ptr" || s16_size(base["type"].value("to", Json())) != 1)
        return std::nullopt;
    S16Sum out;
    out.pointer = s16_name(s16_uncast(base), "local");
    if (out.pointer.empty() || !pointers.contains(out.pointer)) return std::nullopt;
    bool number = false;
    for (std::size_t k = 1; k < terms.size(); ++k) {
        const Json& t = *terms[k];
        if (t.value("node", "") == "Lit" && t.contains("value") && t["value"].is_number_integer() && !number) {
            out.offset = t["value"].get<std::int64_t>();
            number = true;
        } else if (out.index == nullptr && t.value("node", "") != "Lit") {
            out.index = &t;
        } else {
            return std::nullopt;
        }
    }
    if (!number && out.index == nullptr) return std::nullopt;
    return out;
}

// `*(T __far *)((BYTE __far *)p + k)` or `*p`: the field read or written there; `*(BYTE __far *)((BYTE __far *)p + i + k)`: an element
// of a byte array at k; `(T __far *)((BYTE __far *)p + k)` not read through: the field's address.
std::optional<S16Field> s16_field(const Json& n, const std::map<std::string, std::string>& pointers) {
    if (!n.is_object()) return std::nullopt;
    if (n.value("node", "") == "Cast" && n.contains("x") && n.contains("type") && n["type"].is_object() && n["type"].value("kind", "") == "ptr" &&
        n["type"].value("space", "") == "far" && n["type"].contains("to") && s16_size(n["type"]["to"]) > 0) {
        const auto s = s16_sum(n["x"], pointers);
        if (!s || s->index != nullptr) return std::nullopt;
        return S16Field{s->pointer, s->offset, &n["type"]["to"], nullptr, true};
    }
    if (n.value("node", "") != "Unary" || n.value("op", "") != "*" || !n.contains("x")) return std::nullopt;
    // (its type: the Unary's, else what the pointer it reads through points to)
    const Json* type = n.contains("type") && n["type"].is_object() ? &n["type"] : nullptr;
    if (type == nullptr && n["x"].contains("type") && n["x"]["type"].is_object() && n["x"]["type"].contains("to")) type = &n["x"]["type"]["to"];
    if (type == nullptr) return std::nullopt;
    const Json& x = s16_uncast(n["x"]);
    if (const std::string p = s16_name(x, "local"); !p.empty() && pointers.contains(p)) return S16Field{p, 0, type};
    const auto s = s16_sum(x, pointers);
    if (!s || (s->index != nullptr && s16_size(*type) != 1)) return std::nullopt;   // (an array of bytes only: the index is in bytes)
    return S16Field{s->pointer, s->offset, type, s->index};
}

// A word of the far pointer p read as a number (FP_SEG(p): `(WORD)((DWORD)p >> 16)`; FP_OFF(p): `(WORD)p`): the value, not the block.
bool s16_number_cast(const Json& n) {
    return n.is_object() && n.value("node", "") == "Cast" && n.contains("type") && n["type"].is_object() && n["type"].value("kind", "") != "ptr" &&
           s16_size(n["type"]) > 0;
}

// The decompiler's own structure for one function's pointer (LZSeek's s_LZSEEK_iVar5) read as the bytes it is, so the module's
// structure is made from it like any other: `p._2_2_` (the pointer's segment word) is FP_SEG(p), `*MK_FP(FP_SEG(p), &((R __far *)p)->f)`
// is `*(T __far *)((BYTE __far *)p + k)` (k the field's offset in R), and `p._2_2_ = FP_SEG(p)`, `p._0_2_ = p` -- a word of the pointer
// stored into itself -- are nothing.
void s16_fold(Json& doc, const std::map<std::string, std::string>& candidates) {
    if (candidates.empty()) return;
    const auto half = [&](const Json& n, const char* which) -> std::string {
        if (!n.is_object() || n.value("node", "") != "Select" || !n.contains("obj") || !n.contains("sym") || !n["sym"].is_object() ||
            n["sym"].value("name", "") != which)
            return {};
        const std::string p = s16_name(n["obj"], "local");
        return candidates.contains(p) ? p : std::string();
    };
    const auto seg_of = [](const std::string& p, const Json& type) {
        const Json u32 = {{"kind", "u32"}};
        return Json{{"node", "Cast"}, {"type", {{"kind", "u16"}}},
                    {"x", {{"node", "Binary"}, {"type", u32}, {"op", ">>"}, {"left", {{"node", "Cast"}, {"type", u32}, {"x", {{"node", "Name"}, {"type", type}, {"sym", {{"kind", "local"}, {"name", p}}}}}}},
                           {"right", {{"node", "Lit"}, {"type", u32}, {"value", 16}, {"text", "0x10"}}}}}};
    };
    // p's own segment, as the decompiler reads it (p._2_2_) or as FP_SEG(p)
    const auto is_seg = [&](const Json& n, const std::string& p) {
        if (half(n, "_2_2_") == p) return true;
        // (FP_SEG(p), as farptr16 writes the word, through any cast)
        if (const Json& call = s16_uncast(n); call.value("node", "") == "Call" && call.value("target", Json::object()).value("sym", Json::object()).value("name", "") == "FP_SEG" &&
                                               call.contains("args") && call["args"].is_array() && call["args"].size() == 1)
            return s16_name(s16_uncast(call["args"][0]), "local") == p;
        const Json& c = n;
        if (c.value("node", "") != "Cast" || !c.contains("x")) return false;
        const Json& b = c["x"];
        return b.value("node", "") == "Binary" && b.value("op", "") == ">>" && b.contains("left") && b.contains("right") &&
               b["right"].value("value", Json()) == Json(16) && s16_name(s16_uncast(b["left"]), "local") == p;
    };
    // (the statements first: a word of p stored into itself)
    std::function<void(Json&)> statements = [&](Json& n) {
        if (n.is_array()) {
            for (auto it = n.begin(); it != n.end();) {
                bool nothing = false;
                if (it->is_object() && it->value("node", "") == "ExprStmt" && it->contains("expr") && (*it)["expr"].value("node", "") == "Assign") {
                    const Json& a = (*it)["expr"];
                    if (const std::string p = half(a["target"], "_2_2_"); !p.empty()) nothing = is_seg(a["value"], p);
                    else if (const std::string q = half(a["target"], "_0_2_"); !q.empty()) nothing = s16_name(s16_uncast(a["value"]), "local") == q;
                }
                if (nothing) it = n.erase(it);
                else {
                    statements(*it);
                    ++it;
                }
            }
        } else if (n.is_object()) {
            for (auto& [k, v] : n.items()) statements(v);
        }
    };
    statements(doc);
    std::function<bool(Json&)> rewrite = [&](Json& n) {
        // (a half still stored into stays the decompiler's: only its reads are FP_SEG(p))
        if (n.value("node", "") == "Assign" && n.contains("target") && n.contains("value") && !half(n["target"], "_2_2_").empty()) {
            s16_walk(n["value"], rewrite);
            return true;
        }
        // *MK_FP(FP_SEG(p), &((R __far *)p)->f)
        if (n.value("node", "") == "Unary" && n.value("op", "") == "*" && n.contains("x")) {
            const Json& call = n["x"];
            // (its type: the Unary's, else -- a store's -- what the MK_FP points to)
            Json read_as = n.contains("type") && n["type"].is_object() ? n["type"] : Json();
            if (read_as.is_null() && call.contains("type") && call["type"].is_object() && call["type"].contains("to")) read_as = call["type"]["to"];
            if (read_as.is_null() || s16_size(read_as) == 0) return false;
            if (call.value("node", "") == "Call" && call.value("target", Json::object()).value("sym", Json::object()).value("name", "") == "MK_FP" &&
                call.contains("args") && call["args"].is_array() && call["args"].size() == 2) {
                const Json& off = call["args"][1];
                if (off.value("node", "") == "Unary" && off.value("op", "") == "&" && off.contains("x") && off["x"].value("node", "") == "Select") {
                    const Json& sel = off["x"];
                    const Json& obj = sel.value("obj", Json::object());
                    const Json& ptr = obj.value("node", "") == "Unary" && obj.value("op", "") == "*" && obj.contains("x") ? s16_uncast(obj["x"]) : obj;
                    const std::string p = s16_name(ptr, "local");
                    const Json* rec = ptr.contains("type") && ptr["type"].is_object() && ptr["type"].contains("to") ? &ptr["type"]["to"] : nullptr;
                    const std::string field = sel.value("sym", Json::object()).value("name", "");
                    if (!p.empty() && candidates.contains(p) && is_seg(call["args"][0], p) && rec != nullptr && rec->value("kind", "") == "record" &&
                        rec->contains("fields")) {
                        for (const Json& f : (*rec)["fields"])
                            if (f.value("name", "") == field && f.contains("offset")) {
                                const Json byte_far = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "u8"}}}};
                                Json sum = {{"node", "Binary"}, {"type", byte_far}, {"op", "+"},
                                            {"left", {{"node", "Cast"}, {"type", byte_far}, {"x", ptr}}},
                                            {"right", {{"node", "Lit"}, {"type", {{"kind", "i16"}}}, {"value", f["offset"]}, {"text", std::format("0x{:x}", f["offset"].get<std::int64_t>())}}}};
                                n["x"] = {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "far"}, {"to", read_as}}}, {"x", std::move(sum)}};
                                return true;
                            }
                    }
                }
            }
        }
        if (const std::string p = half(n, "_2_2_"); !p.empty()) {
            n = seg_of(p, n["obj"].value("type", Json::object()));
            return true;
        }
        return false;
    };
    s16_walk(doc, rewrite);
}

// Every use of each pointer is a field (or a field's address, or an element of a byte array in it), its one assignment, a comparison, a
// call's argument, a copy by a cast, a word of it read as a number: the pointers that keep to that.
std::map<std::string, std::string> s16_kept(const Json& original, std::map<std::string, std::string> pointers) {
    Json doc = original;
    std::map<std::string, int> uses, allowed;
    std::function<bool(Json&)> visit = [&](Json& n) {
        if (const auto f = s16_field(n, pointers)) {   // (the pointer's one use inside it; the index walked on its own)
            ++uses[f->pointer];
            ++allowed[f->pointer];
            if (f->index != nullptr) {
                Json index = *f->index;
                s16_walk(index, visit);
            }
            return true;
        }
        if (const std::string l = s16_name(n, "local"); !l.empty() && pointers.contains(l)) ++uses[l];
        if (s16_number_cast(n) && n.contains("x"))
            if (const std::string l = s16_name(n["x"], "local"); !l.empty()) ++allowed[l];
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
    };
    s16_walk(doc, visit);
    for (auto it = pointers.begin(); it != pointers.end();) it = uses[it->first] == allowed[it->first] ? std::next(it) : pointers.erase(it);
    return pointers;
}

// The function's pointers that are a table's structure, its decompiler's own structures read as bytes first (s16_fold).
std::map<std::string, std::string> s16_found(Json& doc, const ImportNames& imports) {
    const auto candidates = s16_pointers(doc, imports);
    s16_fold(doc, candidates);
    return s16_kept(doc, s16_pointers(doc, imports));
}

std::string s16_field_name(std::int64_t offset) { return std::format("f_{:x}", offset); }

// The name the SDK's own spelling gives a value of a handle type (the Hungarian of windows.h: HFILE hf, HWND hwnd ...), or none.
std::string s16_type_name(std::string_view type) {
    static const std::map<std::string, std::string, std::less<>> names = {
        {"HFILE", "hf"},         {"HWND", "hwnd"},       {"HDC", "hdc"},         {"HGLOBAL", "hMem"},   {"HLOCAL", "hLocal"},
        {"HINSTANCE", "hInstance"}, {"HMODULE", "hModule"}, {"HMENU", "hmenu"},  {"HBRUSH", "hbr"},     {"HPEN", "hpen"},
        {"HFONT", "hfont"},      {"HBITMAP", "hbm"},     {"HICON", "hicon"},     {"HCURSOR", "hcur"},   {"HRGN", "hrgn"},
        {"HPALETTE", "hpal"},    {"HRSRC", "hRsrc"},     {"HTASK", "hTask"},     {"ATOM", "atom"},      {"HACCEL", "haccel"}};
    const auto it = names.find(type);
    return it == names.end() ? std::string() : it->second;
}

}  // namespace

std::string handle_name(std::string_view sdk_type) { return s16_type_name(sdk_type); }

void collect(const Json& doc, const ImportNames& imports, Uses& uses, const ParamTypes* params) {
    Json copy = doc;
    const auto pointers = s16_found(copy, imports);
    // each pointer's fields on their own, then added to its table's where they agree with them (a pointer whose fields disagree --
    // two sizes at an offset, an overlap -- is left out: it keeps its type, and the others' structure stands)
    std::map<std::string, Uses> each;
    std::function<bool(Json&)> visit;
    const auto record = [&](const S16Field& f, bool store) {
        const int size = s16_size(*f.type);
        const std::string& table = pointers.at(f.pointer);
        Uses& one = each[f.pointer];
        one.fields[table];
        if (size == 0) one.conflict[table] = true;
        else if (f.index != nullptr) ++one.arrays[table][f.offset][json::dump(*f.type, json::Style::Compact)];
        else {
            ++one.fields[table][f.offset][{size, json::dump(*f.type, json::Style::Compact)}];
            if (store) ++one.stores[table][f.offset][size];
        }
        if (f.index != nullptr) {
            Json index = *f.index;
            s16_walk(index, visit);
        }
    };
    visit = [&](Json& n) {
        // (a field passed to a Windows function: the prototype's parameter type there)
        if (params != nullptr && n.value("node", "") == "Call" && n.contains("args") && n["args"].is_array())
            if (const auto sig = params->find(n.value("target", Json::object()).value("sym", Json::object()).value("name", ""));
                sig != params->end() && sig->second.size() == n["args"].size())
                for (std::size_t i = 0; i < n["args"].size(); ++i)
                    if (const auto f = s16_field(s16_uncast(n["args"][i]), pointers); f && !f->address && f->index == nullptr)
                        ++each[f->pointer].passed[pointers.at(f->pointer)][f->offset][sig->second[i]];
        // (a store into a field: told apart, for a store wider than the field's reads)
        if (n.value("node", "") == "Assign" && n.contains("target") && n.contains("value"))
            if (const auto f = s16_field(n["target"], pointers); f && !f->address) {
                record(*f, true);
                s16_walk(n["value"], visit);
                return true;
            }
        if (const auto f = s16_field(n, pointers)) {
            record(*f, false);
            return true;
        }
        return false;
    };
    s16_walk(copy, visit);
    for (const auto& [pointer, one] : each) {
        const std::string& table = pointers.at(pointer);
        if (const auto c = one.conflict.find(table); c != one.conflict.end() && c->second) continue;
        Uses merged;
        if (const auto f = uses.fields.find(table); f != uses.fields.end()) merged.fields[table] = f->second;
        if (const auto a = uses.arrays.find(table); a != uses.arrays.end()) merged.arrays[table] = a->second;
        if (const auto s = uses.stores.find(table); s != uses.stores.end()) merged.stores[table] = s->second;
        if (const auto s = uses.passed.find(table); s != uses.passed.end()) merged.passed[table] = s->second;
        if (const auto s = one.passed.find(table); s != one.passed.end())
            for (const auto& [offset, types] : s->second)
                for (const auto& [t, n] : types) merged.passed[table][offset][t] += n;
        for (const auto& [offset, types] : one.fields.at(table))
            for (const auto& [t, n] : types) merged.fields[table][offset][t] += n;
        if (const auto s = one.stores.find(table); s != one.stores.end())
            for (const auto& [offset, sizes] : s->second)
                for (const auto& [z, n] : sizes) merged.stores[table][offset][z] += n;
        if (const auto a = one.arrays.find(table); a != one.arrays.end())
            for (const auto& [offset, types] : a->second)
                for (const auto& [t, n] : types) merged.arrays[table][offset][t] += n;
        if (!decide(merged).contains(table)) continue;
        uses.fields[table] = std::move(merged.fields[table]);
        if (merged.arrays.contains(table)) uses.arrays[table] = std::move(merged.arrays[table]);
        if (merged.stores.contains(table)) uses.stores[table] = std::move(merged.stores[table]);
        if (merged.passed.contains(table)) uses.passed[table] = std::move(merged.passed[table]);
    }
}

Structs decide(const Uses& uses) {
    Structs out;
    for (const auto& [table, fields] : uses.fields) {
        if (const auto c = uses.conflict.find(table); c != uses.conflict.end() && c->second) continue;
        // a byte array inside the block runs from its offset to the next field's: the bytes indexed there, and no field reads inside it
        std::map<std::int64_t, std::pair<std::string, std::int64_t>> arrays;   // offset -> (element type, count)
        if (const auto a = uses.arrays.find(table); a != uses.arrays.end())
            for (const auto& [offset, types] : a->second) {
                if (fields.contains(offset) || types.size() != 1) continue;
                std::optional<std::int64_t> next;
                if (const auto f = fields.upper_bound(offset); f != fields.end()) next = f->first;
                if (const auto o = a->second.upper_bound(offset); o != a->second.end() && (!next || o->first < *next)) next = o->first;
                if (!next) continue;   // (the last: how far it runs is not known)
                arrays[offset] = {types.begin()->first, *next - offset};
            }
        Json list = Json::array();
        std::int64_t end = 0;
        bool ok = true;
        std::map<std::int64_t, std::map<std::pair<int, std::string>, std::int64_t>> all = fields;
        for (const auto& [offset, a] : arrays) all[offset] = {{{static_cast<int>(a.second), "array"}, 1}};
        for (const auto& [offset, types] : all) {
            if (const auto a = arrays.find(offset); a != arrays.end()) {
                if (offset < end) {
                    ok = false;
                    break;
                }
                list.push_back({{"name", s16_field_name(offset)}, {"offset", offset},
                                {"type", {{"kind", "array"}, {"elem", json::parse(a->second.first)}, {"count", a->second.second}}}});
                end = offset + a->second.second;
                continue;
            }
            std::map<int, std::int64_t> sizes;   // size -> uses
            for (const auto& [st, n] : types) sizes[st.first] += n;
            const int narrow = sizes.begin()->first;
            // (a wider size only stored into, overlapping nothing after: the narrower field, stored through its address)
            int widest = narrow;
            const auto stored = [&](int z) -> std::int64_t {
                const auto s = uses.stores.find(table);
                if (s == uses.stores.end()) return 0;
                const auto o = s->second.find(offset);
                if (o == s->second.end()) return 0;
                const auto c = o->second.find(z);
                return c == o->second.end() ? 0 : c->second;
            };
            bool sizes_ok = true;
            for (const auto& [z, n] : sizes)
                if (z != narrow) {
                    if (stored(z) != n) sizes_ok = false;
                    widest = std::max(widest, z);
                }
            if (const auto next = all.upper_bound(offset); next != all.end() && next->first < offset + widest) sizes_ok = false;
            if (!sizes_ok || offset < end) {   // (two sizes at one offset read, or overlapping the field before or after)
                ok = false;
                break;
            }
            std::string best, bytes;
            std::int64_t best_n = -1;
            for (const auto& [st, n] : types) {
                if (st.first != narrow) continue;
                if (s16_bytes(json::parse(st.second))) bytes = st.second;
                else if (n > best_n) {
                    best = st.second;
                    best_n = n;
                }
            }
            const std::string type = best_n >= 0 ? best : bytes;
            list.push_back({{"name", s16_field_name(offset)}, {"offset", offset}, {"type", json::parse(type)}});
            end = offset + narrow;
        }
        if (!ok || list.empty()) continue;
        // a field passed to Windows only as one handle type: the SDK's name for it, where no other field would have that name
        if (const auto ps = uses.passed.find(table); ps != uses.passed.end()) {
            std::map<std::string, int> given;
            std::map<std::int64_t, std::string> want;
            for (const auto& [offset, types] : ps->second)
                if (types.size() == 1)
                    if (const std::string n = s16_type_name(types.begin()->first); !n.empty()) {
                        want[offset] = n;
                        ++given[n];
                    }
            for (Json& f : list)
                if (const auto w = want.find(f["offset"].get<std::int64_t>()); w != want.end() && given[w->second] == 1 && f["type"].value("kind", "") != "array")
                    f["name"] = w->second;
        }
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
        if (f["type"].value("kind", "") == "array") {
            const std::int64_t count = f["type"]["count"].get<std::int64_t>();
            body += std::format(" {} {}[0x{:x}];", globals16::c_type(f["type"]["elem"]), f["name"].get<std::string>(), count);
            at = off + count * s16_size(f["type"]["elem"]);
            continue;
        }
        body += " " + globals16::c_type(f["type"]) + " " + f["name"].get<std::string>() + ";";
        at = off + s16_size(f["type"]);
    }
    return "typedef _Packed struct " + s.name + " {" + body + " } " + s.name + ";";
}

int name(Json& doc, const ImportNames& imports, const Structs& structs) {
    // (the decompiler's own structures folded only for the pointers of a table that has one)
    auto candidates = s16_pointers(doc, imports);
    for (auto it = candidates.begin(); it != candidates.end();) it = structs.contains(it->second) ? std::next(it) : candidates.erase(it);
    if (candidates.empty()) return 0;
    s16_fold(doc, candidates);
    auto pointers = s16_kept(doc, s16_pointers(doc, imports));
    for (auto it = pointers.begin(); it != pointers.end();) it = structs.contains(it->second) ? std::next(it) : pointers.erase(it);
    // (a pointer every access of which is a field of the structure, of its size; one the module's structure left out keeps its type)
    {
        std::set<std::string> misfit;
        Json scan = doc;
        std::function<bool(Json&)> check = [&](Json& n) {
            bool store = false;
            std::optional<S16Field> f;
            if (n.value("node", "") == "Assign" && n.contains("target") && n.contains("value"))
                if (auto t = s16_field(n["target"], pointers); t && !t->address) {
                    f = t;
                    store = true;
                    s16_walk(n["value"], check);
                }
            if (!f) f = s16_field(n, pointers);
            if (!f) return false;
            bool fits = false;
            const Json& all_fields = structs.at(pointers.at(f->pointer)).type["fields"];
            for (const Json& field : all_fields) {   // (a wide store reaching the next field fits nothing)
                const std::int64_t at = field["offset"].get<std::int64_t>();
                if (at > f->offset && at < f->offset + s16_size(*f->type)) misfit.insert(f->pointer);
            }
            for (const Json& field : all_fields) {
                if (field["offset"].get<std::int64_t>() != f->offset) continue;
                const bool array = field["type"].value("kind", "") == "array";
                // (a store wider than the field: through its address, as decide allowed it)
                fits = f->index != nullptr ? array && s16_size(field["type"]["elem"]) == s16_size(*f->type)
                                           : !array && (s16_size(field["type"]) == s16_size(*f->type) || (store && s16_size(field["type"]) < s16_size(*f->type)));
            }
            if (!fits) misfit.insert(f->pointer);
            if (f->index != nullptr) {
                Json index = *f->index;
                s16_walk(index, check);
            }
            return true;
        };
        s16_walk(scan, check);
        for (const std::string& p : misfit) pointers.erase(p);
    }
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
    const auto field_name = [&](const std::string& p, std::int64_t offset) -> std::string {
        for (const Json& f : structs.at(pointers.at(p)).type["fields"])
            if (f["offset"].get<std::int64_t>() == offset) return f["name"].get<std::string>();
        return s16_field_name(offset);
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
            if (const auto f = s16_field(n["target"], pointers); f && !f->address) {
                const auto t = field_type(f->pointer, f->offset);
                const bool array = t && t->value("kind", "") == "array";
                Json sel = {{"node", "Select"}, {"type", t ? *t : Json()}, {"obj", through(f->pointer)}, {"sym", {{"kind", "field"}, {"name", field_name(f->pointer, f->offset)}}}};
                if (t && f->index == nullptr && !array && s16_size(*t) == s16_size(*f->type)) {   // (a store: C converts the value)
                    n["target"] = std::move(sel);
                    ++named;
                } else if (t && f->index == nullptr && !array && s16_size(*t) < s16_size(*f->type)) {   // *(WORD __far *)&p->f_3 = ...
                    const Json wide = *f->type;
                    Json addr = {{"node", "Unary"}, {"type", {{"kind", "ptr"}, {"space", "far"}, {"to", *t}}}, {"op", "&"}, {"x", std::move(sel)}};
                    n["target"] = {{"node", "Unary"}, {"type", wide}, {"op", "*"},
                                   {"x", {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "far"}, {"to", wide}}}, {"x", std::move(addr)}}}};
                    ++named;
                } else if (t && f->index != nullptr && array && s16_size((*t)["elem"]) == s16_size(*f->type)) {
                    Json index = *f->index;
                    s16_walk(index, fields);
                    const Json elem = (*t)["elem"];
                    n["target"] = {{"node", "Index"}, {"type", elem}, {"arr", std::move(sel)}, {"index", std::move(index)}};
                    ++named;
                }
                s16_walk(n["value"], fields);
                return true;
            }
        }
        if (const auto f = s16_field(n, pointers)) {
            const auto t = field_type(f->pointer, f->offset);
            if (!t) return false;
            const Json read_as = *f->type;
            Json sel = {{"node", "Select"}, {"type", *t}, {"obj", through(f->pointer)}, {"sym", {{"kind", "field"}, {"name", field_name(f->pointer, f->offset)}}}};
            const bool array = t->value("kind", "") == "array";
            if (f->index != nullptr) {   // p->f[i]
                if (!array || s16_size((*t)["elem"]) != s16_size(read_as)) return false;
                Json index = *f->index;
                s16_walk(index, fields);
                const Json elem = (*t)["elem"];
                Json at = {{"node", "Index"}, {"type", elem}, {"arr", std::move(sel)}, {"index", std::move(index)}};
                n = read_as == elem ? std::move(at) : Json{{"node", "Cast"}, {"type", read_as}, {"x", std::move(at)}};
                ++named;
                return true;
            }
            if (array || s16_size(*t) != s16_size(read_as)) return false;
            if (f->address) {   // &p->f, as the pointer it was read as
                const Json far_to = {{"kind", "ptr"}, {"space", "far"}, {"to", *t}};
                Json addr = {{"node", "Unary"}, {"type", far_to}, {"op", "&"}, {"x", std::move(sel)}};
                n = read_as == *t ? std::move(addr) : Json{{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "far"}, {"to", read_as}}}, {"x", std::move(addr)}};
                ++named;
                return true;
            }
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
