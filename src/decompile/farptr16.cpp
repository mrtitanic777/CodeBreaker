// decompile/farptr16.cpp -- a far pointer taken apart and put together again, as the pointer (see farptr16.hpp).
#include "decompile/farptr16.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace cb::decompile::farptr16 {

namespace {

void fp16_walk(Json& n, const std::function<bool(Json&)>& visit) {
    if (n.is_object()) {
        if (visit(n)) return;
        for (auto& [k, v] : n.items()) fp16_walk(v, visit);
    } else if (n.is_array()) {
        for (Json& v : n) fp16_walk(v, visit);
    }
}

// The node without where it came from: two reads of one value compare alike.
Json fp16_bare(const Json& n) {
    if (n.is_object()) {
        Json out = Json::object();
        for (const auto& [k, v] : n.items())
            if (k != "origin") out[k] = fp16_bare(v);
        return out;
    }
    if (n.is_array()) {
        Json out = Json::array();
        for (const Json& v : n) out.push_back(fp16_bare(v));
        return out;
    }
    return n;
}
bool fp16_same(const Json& a, const Json& b) { return fp16_bare(a) == fp16_bare(b); }

std::string fp16_kind(const Json& n) {
    return n.is_object() && n.contains("type") && n["type"].is_object() ? n["type"].value("kind", "") : std::string();
}
bool fp16_four(const Json& n) {   // a value of four bytes: a long, its bytes, a far pointer
    const std::string k = fp16_kind(n);
    if (k == "u32" || k == "i32") return true;
    if (k == "class") return n["type"].value("name", "") == "xunknown4";
    return k == "ptr" && n["type"].value("space", "") == "far";
}
bool fp16_word_type(const Json& n) {
    const std::string k = fp16_kind(n);
    return k == "i16" || k == "u16" || (k == "class" && n["type"].value("name", "") == "xunknown2");
}
bool fp16_lit(const Json& n, long long v) {
    return n.is_object() && n.value("node", "") == "Lit" && n.contains("value") && n["value"].is_number_integer() && n["value"].get<long long>() == v;
}

// (WORD)((DWORD)X >> 16) -> X
const Json* fp16_high(const Json& seg) {
    if (seg.value("node", "") != "Cast" || !fp16_word_type(seg) || !seg.contains("x")) return nullptr;
    const Json& b = seg["x"];
    if (b.value("node", "") != "Binary" || b.value("op", "") != ">>" || !b.contains("left") || !b.contains("right") || !fp16_lit(b["right"], 16)) return nullptr;
    const Json* x = &b["left"];
    if (x->value("node", "") == "Cast" && fp16_four(*x) && x->contains("x") && fp16_four((*x)["x"])) x = &(*x)["x"];
    return fp16_four(*x) ? x : nullptr;
}
// (WORD)X -> X
const Json* fp16_low(const Json& t) {
    if (t.value("node", "") != "Cast" || !fp16_word_type(t) || !t.contains("x") || !fp16_four(t["x"])) return nullptr;
    return &t["x"];
}

void fp16_terms(const Json& e, std::vector<const Json*>& out) {
    if (e.value("node", "") == "Binary" && e.value("op", "") == "+" && e.contains("left") && e.contains("right") && fp16_word_type(e)) {
        fp16_terms(e["left"], out);
        fp16_terms(e["right"], out);
    } else {
        out.push_back(&e);
    }
}

Json fp16_far(const Json& to) { return {{"kind", "ptr"}, {"space", "far"}, {"to", to}}; }

// MK_FP((WORD)((DWORD)X >> 16), (T *)(... + (WORD)X + ...)) -> (T __far *)((BYTE __far *)X + ...)
std::optional<Json> fp16_joined(const Json& call) {
    if (call.value("node", "") != "Call" || !call.contains("args") || !call["args"].is_array() || call["args"].size() != 2) return std::nullopt;
    const Json& target = call.value("target", Json::object());
    if (!target.is_object() || target.value("node", "") != "Name" || target.value("sym", Json::object()).value("name", "") != "MK_FP") return std::nullopt;
    const Json* x = fp16_high(call["args"][0]);
    if (x == nullptr) return std::nullopt;
    const Json* off = &call["args"][1];
    if (off->value("node", "") == "Cast" && fp16_kind(*off) == "ptr" && off->contains("x")) off = &(*off)["x"];
    std::vector<const Json*> terms;
    fp16_terms(*off, terms);
    std::vector<const Json*> rest;
    int low = 0;
    for (const Json* t : terms) {
        const Json* lx = fp16_low(*t);
        if (lx != nullptr && fp16_same(*lx, *x)) ++low;
        else rest.push_back(t);
    }
    if (low != 1) return std::nullopt;
    const Json byte = {{"kind", "u8"}};
    Json to = byte;
    if (call.contains("type") && call["type"].is_object() && call["type"].value("kind", "") == "ptr" && call["type"].contains("to")) to = call["type"]["to"];
    Json sum = {{"node", "Cast"}, {"type", fp16_far(byte)}, {"x", *x}};
    if (!rest.empty()) {
        Json bytes = *rest[0];
        for (std::size_t k = 1; k < rest.size(); ++k)
            bytes = {{"node", "Binary"}, {"type", {{"kind", "i16"}}}, {"op", "+"}, {"left", std::move(bytes)}, {"right", *rest[k]}};
        sum = {{"node", "Binary"}, {"type", fp16_far(byte)}, {"op", "+"}, {"left", std::move(sum)}, {"right", std::move(bytes)}};
    }
    if (to == byte) return sum;
    return Json{{"node", "Cast"}, {"type", fp16_far(to)}, {"x", std::move(sum)}};
}

}  // namespace

int join(Json& doc) {
    int made = 0;
    fp16_walk(doc, [&](Json& n) {
        if (std::optional<Json> j = fp16_joined(n)) {
            n = std::move(*j);
            ++made;
            return false;   // (what it holds is walked: a pointer inside the offset)
        }
        return false;
    });
    return made;
}

}  // namespace cb::decompile::farptr16
