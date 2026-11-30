// decompile/farptr16.cpp -- a far pointer taken apart and put together again, as the pointer (see farptr16.hpp).
#include "decompile/farptr16.hpp"

#include <functional>
#include <map>
#include <optional>
#include <set>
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
    if (rest.empty() && fp16_kind(*x) == "ptr") {   // (a far pointer already: itself, or as the type it was read as)
        if (to == byte || to == Json{{"kind", "void"}}) return Json(*x);
        return Json{{"node", "Cast"}, {"type", fp16_far(to)}, {"x", *x}};
    }
    if (to == byte) return sum;
    return Json{{"node", "Cast"}, {"type", fp16_far(to)}, {"x", std::move(sum)}};
}

bool fp16_word_number(const Json& t) {
    if (!t.is_object()) return false;
    const std::string k = t.value("kind", "");
    return k == "i16" || k == "u16" || (k == "class" && t.value("name", "") == "xunknown2");
}
bool fp16_is_param(const Json& n, const std::string& name) {
    return n.is_object() && n.value("node", "") == "Name" && n.contains("sym") && n["sym"].is_object() && n["sym"].value("kind", "") == "param" &&
           n["sym"].value("name", "") == name;
}
const Json& fp16_uncast(const Json& n) {
    const Json* v = &n;
    while (v->is_object() && v->value("node", "") == "Cast" && v->contains("x")) v = &(*v)["x"];
    return *v;
}
bool fp16_mentions(const Json& n, const std::string& name) {
    if (fp16_is_param(n, name)) return true;
    if (n.is_object()) {
        for (const auto& [k, v] : n.items())
            if (fp16_mentions(v, name)) return true;
    } else if (n.is_array()) {
        for (const Json& v : n)
            if (fp16_mentions(v, name)) return true;
    }
    return false;
}

}  // namespace

void callees(const Json& original, std::set<std::string>& out) {
    Json doc = original;
    fp16_walk(doc, [&](Json& n) {
        if (n.value("node", "") == "Call" && n.contains("target") && n["target"].is_object() && n["target"].value("node", "") == "Name")
            out.insert(n["target"].value("sym", Json::object()).value("name", ""));
        return false;
    });
}

int merge_parameters(Json& doc, const calls16::Signatures* known, const std::set<std::string>* called) {
    if (!doc.contains("sym") || !doc["sym"].is_object() || !doc["sym"].contains("type") || !doc["sym"]["type"].is_object()) return 0;
    if (called != nullptr && called->contains(doc["sym"].value("name", ""))) return 0;
    Json& fn = doc["sym"]["type"];
    if (!fn.contains("params") || !fn["params"].is_array() || !doc.contains("params") || !doc["params"].is_array()) return 0;
    Json& typed = fn["params"];
    Json& nodes = doc["params"];
    if (typed.size() != nodes.size()) return 0;
    const Json body = doc.contains("body") ? doc["body"] : Json();
    // what each parameter's uses allow: stored into, its address taken, stepped -- not a pointer's word
    std::set<std::string> touched;
    std::vector<std::pair<std::string, std::string>> together;   // (lo, hi) seen as one far pointer
    Json scan = body;
    fp16_walk(scan, [&](Json& n) {
        const std::string node = n.value("node", "");
        if (node == "Assign" && n.contains("target")) {
            const Json& t = fp16_uncast(n["target"]);
            if (t.is_object() && t.value("node", "") == "Name" && t.contains("sym") && t["sym"].is_object()) touched.insert(t["sym"].value("name", ""));
        }
        if (node == "Unary" && n.contains("x")) {
            const std::string op = n.value("op", "");
            const Json& t = fp16_uncast(n["x"]);
            if ((op == "&" || op.find("++") != std::string::npos || op.find("--") != std::string::npos) && t.is_object() && t.contains("sym") && t["sym"].is_object())
                touched.insert(t["sym"].value("name", ""));
        }
        if (node == "Call" && n.contains("args") && n["args"].is_array()) {
            const Json& target = n.value("target", Json::object());
            const std::string callee = target.is_object() ? target.value("sym", Json::object()).value("name", "") : std::string();
            const Json& args = n["args"];
            if (callee == "MK_FP" && args.size() == 2) {
                // the segment a parameter, the offset mentioning parameters: each of those with it a pair
                const Json& seg = fp16_uncast(args[0]);
                if (seg.is_object() && seg.value("node", "") == "Name" && seg.contains("sym") && seg["sym"].value("kind", "") == "param") {
                    std::string los;
                    for (const Json& t : typed)
                        if (fp16_mentions(args[1], t.value("name", ""))) los += t.value("name", "") + ",";
                    together.emplace_back(los, seg["sym"].value("name", ""));
                }
            } else if (known != nullptr && known->contains(callee)) {
                // (the words as they lie on the stack: the last parameter first, each of two words low first -- a pair only where the
                // prototype has a far pointer, never a LONG's or two parameters' words: _llseek(hf, lOffset, iOrigin))
                const calls16::Signature& sig = known->at(callee);
                std::vector<std::size_t> far_at;   // the stack index of each far pointer's low word
                std::size_t words = 0;
                for (auto p = sig.rbegin(); p != sig.rend(); ++p) {
                    if (p->words == 2 && p->pointer) far_at.push_back(words);
                    words += static_cast<std::size_t>(p->words);
                }
                if (words != args.size()) far_at.clear();
                for (const std::size_t i : far_at) {
                    const Json& lo = fp16_uncast(args[i]);
                    const Json& hi = fp16_uncast(args[i + 1]);
                    if (lo.is_object() && hi.is_object() && lo.value("node", "") == "Name" && hi.value("node", "") == "Name" &&
                        lo.value("sym", Json::object()).value("kind", "") == "param" && hi.value("sym", Json::object()).value("kind", "") == "param")
                        together.emplace_back(lo["sym"].value("name", "") + ",", hi["sym"].value("name", ""));
                }
            }
        }
        return false;
    });
    const auto paired = [&](const std::string& lo, const std::string& hi) {
        for (const auto& [los, h] : together)
            if (h == hi && los.find(lo + ",") != std::string::npos) return true;
        return false;
    };
    int merged = 0;
    for (std::size_t k = 0; k + 1 < typed.size();) {
        const Json& a = typed[k];
        const Json& b = typed[k + 1];
        const std::string lo = a.value("name", ""), hi = b.value("name", "");
        const auto sa = a.value("at", Json::object()).value("stack", -1), sb = b.value("at", Json::object()).value("stack", -1);
        if (!(sa >= 0 && sb == sa + 2 && fp16_word_number(a.value("type", Json())) && fp16_word_number(b.value("type", Json())) &&
              !touched.contains(lo) && !touched.contains(hi) && paired(lo, hi))) {
            ++k;
            continue;
        }
        const Json lo_type = a["type"], hi_type = b["type"];
        const Json far_byte = fp16_far({{"kind", "u8"}});
        const Json pointer = {{"node", "Name"}, {"type", far_byte}, {"sym", {{"kind", "param"}, {"name", lo}}}};
        typed[k]["type"] = far_byte;
        typed.erase(typed.begin() + static_cast<std::ptrdiff_t>(k + 1));
        nodes[k]["type"] = far_byte;
        nodes.erase(nodes.begin() + static_cast<std::ptrdiff_t>(k + 1));
        if (doc.contains("body")) {
            fp16_walk(doc["body"], [&](Json& n) {
                if (fp16_is_param(n, lo)) {
                    n = {{"node", "Cast"}, {"type", lo_type}, {"x", pointer}};
                    return true;
                }
                if (fp16_is_param(n, hi)) {
                    n = {{"node", "Cast"}, {"type", hi_type},
                         {"x", {{"node", "Binary"}, {"type", {{"kind", "u32"}}}, {"op", ">>"}, {"left", {{"node", "Cast"}, {"type", {{"kind", "u32"}}}, {"x", pointer}}},
                                {"right", {{"node", "Lit"}, {"type", {{"kind", "u32"}}}, {"value", 16}, {"text", "0x10"}}}}}};
                    return true;
                }
                return false;
            });
        }
        ++merged;
        ++k;
    }
    return merged;
}

int join(Json& doc) {
    int made = 0;
    // a far pointer's words kept in locals: S = (WORD)((DWORD)P >> 16) and O = P (or (WORD)P), each assigned once in the function, P a
    // parameter or a local assigned once -- inside an MK_FP S is that segment and (int)O that offset, wherever they are read (they hold
    // nothing else), so the MK_FP is P's own words and is joined below
    {
        std::map<std::string, int> assigned;
        std::map<std::string, const Json*> value_of;
        Json scan = doc;
        fp16_walk(scan, [&](Json& n) {
            if (n.value("node", "") == "Assign" && n.contains("target")) {
                const Json& t = fp16_uncast(n["target"]);
                if (t.is_object() && t.value("node", "") == "Name" && t.contains("sym") && t["sym"].is_object()) ++assigned[t["sym"].value("name", "")];
            }
            if (n.value("node", "") == "Unary" && n.contains("x")) {
                const std::string op = n.value("op", "");
                const Json& t = fp16_uncast(n["x"]);
                if ((op == "&" || op.find("++") != std::string::npos || op.find("--") != std::string::npos) && t.is_object() && t.contains("sym") &&
                    t["sym"].is_object())
                    assigned[t["sym"].value("name", "")] += 2;   // (its address taken, or stepped: not one value)
            }
            return false;
        });
        std::map<std::string, Json> seg_of, off_of;   // S -> P, O -> P
        fp16_walk(scan, [&](Json& n) {
            if (n.value("node", "") != "Assign" || !n.contains("target") || !n.contains("value")) return false;
            const Json& t = n["target"];
            if (t.value("node", "") != "Name" || !t.contains("sym") || t["sym"].value("kind", "") != "local") return false;
            const std::string name = t["sym"].value("name", "");
            if (assigned[name] != 1) return false;
            const auto once = [&](const Json& x) {
                if (x.value("node", "") != "Name" || !x.contains("sym")) return false;
                const std::string kind = x["sym"].value("kind", "");
                const auto a = assigned.find(x["sym"].value("name", ""));
                const int times = a == assigned.end() ? 0 : a->second;
                return fp16_kind(x) == "ptr" && x["type"].value("space", "") == "far" && ((kind == "param" && times == 0) || (kind == "local" && times == 1));
            };
            const Json& v = n["value"];
            if (const Json* x = fp16_high(v); x != nullptr && once(*x)) seg_of[name] = *x;
            else if (const Json& u = fp16_uncast(v); once(u)) off_of[name] = u;
            return false;
        });
        if (!seg_of.empty() && !off_of.empty()) {
            const auto local_name = [](const Json& n) -> std::string {
                return n.value("node", "") == "Name" && n.contains("sym") && n["sym"].value("kind", "") == "local" ? n["sym"].value("name", "") : std::string();
            };
            fp16_walk(doc, [&](Json& n) {
                if (n.value("node", "") != "Call" || !n.contains("args") || !n["args"].is_array() || n["args"].size() != 2) return false;
                if (n.value("target", Json::object()).value("sym", Json::object()).value("name", "") != "MK_FP") return false;
                const auto s = seg_of.find(local_name(fp16_uncast(n["args"][0])));
                if (s == seg_of.end()) return false;
                // the offset's (int)O terms, O holding the same pointer
                bool any = false;
                fp16_walk(n["args"][1], [&](Json& t) {
                    if (t.value("node", "") == "Cast" && fp16_word_type(t) && t.contains("x")) {
                        const auto o = off_of.find(local_name(t["x"]));
                        if (o != off_of.end() && fp16_same(o->second, s->second)) {
                            t["x"] = o->second;
                            any = true;
                            return true;
                        }
                    }
                    return false;
                });
                if (any) {
                    const Json p = s->second;
                    n["args"][0] = {{"node", "Cast"}, {"type", {{"kind", "i16"}}},
                                    {"x", {{"node", "Binary"}, {"type", {{"kind", "u32"}}}, {"op", ">>"},
                                           {"left", {{"node", "Cast"}, {"type", {{"kind", "u32"}}}, {"x", p}}},
                                           {"right", {{"node", "Lit"}, {"type", {{"kind", "u32"}}}, {"value", 16}, {"text", "0x10"}}}}}};
                }
                return false;
            });
        }
    }
    fp16_walk(doc, [&](Json& n) {
        if (std::optional<Json> j = fp16_joined(n)) {
            n = std::move(*j);
            ++made;
            return false;   // (what it holds is walked: a pointer inside the offset)
        }
        return false;
    });
    // what is left of a far pointer's words read alone, by the period's names: (WORD)((DWORD)p >> 16) is FP_SEG(p), (WORD)p FP_OFF(p)
    // (the very expressions m.h defines them as); both compared with 0 together, the pointer compared with 0
    const auto word_of = [](const char* which, const Json& p, const Json& as) {
        Json call = {{"node", "Call"}, {"type", {{"kind", "u16"}}},
                     {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", which}, {"params", Json::array()}}}}},
                     {"args", Json::array({p})}};
        if (as.is_object() && as.value("kind", "") == "u16") return call;
        return Json{{"node", "Cast"}, {"type", as}, {"x", std::move(call)}};
    };
    // (where a word's sign changes nothing -- compared for equality, passed as an argument -- it is the word alone)
    const auto bare_word = [](Json& side) {
        if (side.value("node", "") == "Cast" && side.contains("x") && side["x"].value("node", "") == "Call") {
            const std::string f = side["x"].value("target", Json::object()).value("sym", Json::object()).value("name", "");
            if (f == "FP_SEG" || f == "FP_OFF") {
                Json call = side["x"];
                side = std::move(call);
            }
        }
    };
    // FP_SEG(p) == 0 && FP_OFF(p) == 0 (or != 0 ||) -> p == 0 (p != 0)
    const auto word_zero = [](const Json& e, const std::string& op) -> std::pair<std::string, const Json*> {
        if (e.value("node", "") != "Binary" || e.value("op", "") != op || !e.contains("left") || !e.contains("right") || !fp16_lit(e["right"], 0)) return {"", nullptr};
        const Json& c = e["left"];
        if (c.value("node", "") != "Call" || !c.contains("args") || c["args"].size() != 1) return {"", nullptr};
        return {c.value("target", Json::object()).value("sym", Json::object()).value("name", ""), &c["args"][0]};
    };
    fp16_walk(doc, [&](Json& n) {
        if (n.value("node", "") != "Cast") return false;
        if (const Json* x = fp16_high(n); x != nullptr && fp16_kind(*x) == "ptr") {
            n = word_of("FP_SEG", *x, n["type"]);
            ++made;
            return true;
        }
        if (const Json* x = fp16_low(n); x != nullptr && fp16_kind(*x) == "ptr") {
            n = word_of("FP_OFF", *x, n["type"]);
            ++made;
            return true;
        }
        return false;
    });
    fp16_walk(doc, [&](Json& n) {
        const std::string node = n.value("node", "");
        if (node == "Binary" && (n.value("op", "") == "==" || n.value("op", "") == "!=") && n.contains("left") && n.contains("right")) {
            bare_word(n["left"]);
            bare_word(n["right"]);
        }
        if (node == "Call" && n.contains("args") && n["args"].is_array())
            for (Json& a : n["args"]) bare_word(a);
        return false;
    });
    fp16_walk(doc, [&](Json& n) {
        const std::string node = n.value("node", "");
        if (node == "Binary" && (n.value("op", "") == "&&" || n.value("op", "") == "||") && n.contains("left") && n.contains("right")) {
            const std::string cmp = n.value("op", "") == "&&" ? "==" : "!=";
            const auto a = word_zero(n["left"], cmp), b = word_zero(n["right"], cmp);
            if (a.second != nullptr && b.second != nullptr && ((a.first == "FP_SEG" && b.first == "FP_OFF") || (a.first == "FP_OFF" && b.first == "FP_SEG")) &&
                fp16_same(*a.second, *b.second)) {
                const Json p = *a.second;
                n = {{"node", "Binary"}, {"type", {{"kind", "bool"}}}, {"op", cmp}, {"left", p},
                     {"right", {{"node", "Lit"}, {"type", {{"kind", "i16"}}}, {"value", 0}, {"text", "0"}}}};   // (0: the null pointer, 0:0)
                ++made;
                return true;
            }
        }
        return false;
    });
    return made;
}

}  // namespace cb::decompile::farptr16
