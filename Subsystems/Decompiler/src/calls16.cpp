// decompile/calls16.cpp -- a 16-bit module's calls to Windows functions in the SDK's argument order (see calls16.hpp).
#include "decompile/calls16.hpp"

#include <cstdint>
#include <format>
#include <functional>
#include <set>

#include <nlohmann/json.hpp>

#include "core/text.hpp"

namespace cb::decompile::calls16 {

namespace {

// The type without the words that do not change its size (const, FAR).
std::string c16_plain(std::string_view type) {
    std::string t;
    for (std::string_view w : text::split(type, ' ')) {
        if (w.empty() || w == "const" || w == "CONST" || w == "FAR" || w == "far" || w == "_far" || w == "__far" || w == "volatile") continue;
        if (!t.empty()) t += ' ';
        t += w;
    }
    return t;
}

bool c16_is_pointer(const std::string& t) {
    if (t.find('*') != std::string::npos) return true;
    if (t == "LPARAM" || t.find(' ') != std::string::npos) return false;
    return (t.size() > 2 && (t.starts_with("LP") || t.starts_with("HP"))) || (t.size() > 4 && t.ends_with("PROC"));
}

bool c16_is_signed(const std::string& t) {
    static const std::set<std::string, std::less<>> kSigned = {"int", "INT", "BOOL", "short", "SHORT", "HFILE", "LONG", "long",
                                                              "LPARAM", "LRESULT", "char", "CHAR"};
    return kSigned.contains(t);
}

void c16_walk(Json& n, const std::function<void(Json&)>& visit) {
    if (n.is_object()) {
        visit(n);
        for (auto& [k, v] : n.items()) c16_walk(v, visit);
    } else if (n.is_array()) {
        for (Json& v : n) c16_walk(v, visit);
    }
}

// The words an argument of this L2 type is pushed as, or nullopt (a type whose size on the stack is not one or two words).
std::optional<int> c16_words(const Json& n) {
    if (!n.is_object() || !n.contains("type") || !n["type"].is_object()) return std::nullopt;
    const Json& t = n["type"];
    const std::string kind = t.value("kind", "");
    if (kind == "i16" || kind == "u16" || kind == "bool" || kind == "char" || kind == "i8" || kind == "u8") return 1;
    if (kind == "i32" || kind == "u32") return 2;
    if (kind == "class") {
        const std::string name = t.value("name", "");
        if (name == "xunknown1" || name == "xunknown2") return 1;
        if (name == "xunknown4") return 2;
        return std::nullopt;
    }
    if (kind == "ptr") {
        const std::string space = t.value("space", "");
        if (space == "far" || space == "near32") return 2;
        if (space == "near") return 1;
    }
    return std::nullopt;
}

bool c16_pointer_typed(const Json& n) { return n.is_object() && n.contains("type") && n["type"].is_object() && n["type"].value("kind", "") == "ptr"; }
bool c16_signed_typed(const Json& n) {
    if (!n.is_object() || !n.contains("type") || !n["type"].is_object()) return false;
    const std::string kind = n["type"].value("kind", "");
    return kind == "i16" || kind == "i8" || kind == "i32" || (kind == "char" && n["type"].value("signed", false));
}

Json c16_far_void() { return {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "void"}}}}; }
Json c16_int_type(const Param& p) {
    if (p.pointer) return c16_far_void();
    if (p.words == 2) return {{"kind", p.is_signed ? "i32" : "u32"}};
    return {{"kind", p.is_signed ? "i16" : "u16"}};
}
Json c16_cast(const Json& type, Json x) { return {{"node", "Cast"}, {"type", type}, {"x", std::move(x)}}; }
Json c16_word(Json x) { return c16_signed_typed(x) || c16_pointer_typed(x) ? c16_cast({{"kind", "u16"}}, std::move(x)) : x; }

// A number, through the casts around it.
std::optional<std::int64_t> c16_number(const Json& n) {
    const Json* v = &n;
    while (v->is_object() && v->value("node", "") == "Cast" && v->contains("x")) v = &(*v)["x"];
    if (!v->is_object() || v->value("node", "") != "Lit" || !v->contains("value") || !(*v)["value"].is_number_integer()) return std::nullopt;
    if (c16_pointer_typed(*v)) return std::nullopt;
    return (*v)["value"].get<std::int64_t>();
}

std::optional<std::string> c16_text(const Json& n) {
    if (n.is_object() && n.value("node", "") == "Lit" && n.contains("text") && n["text"].is_string()) return n["text"].get<std::string>();
    return std::nullopt;
}

// One argument as the parameter takes it: a pointer for a pointer, a number for a number, of the parameter's size (the same words).
Json c16_fit(Json arg, const Param& p) {
    if (p.pointer) return c16_pointer_typed(arg) && arg["type"].value("space", "") == "far" ? arg : c16_cast(c16_far_void(), std::move(arg));
    if (c16_pointer_typed(arg)) return c16_cast(c16_int_type(p), std::move(arg));
    return arg;
}

// The two words of a DWORD or a far pointer (low first, as on the stack) as one value.
Json c16_join(Json lo, Json hi, const Param& p) {
    const auto lo_n = c16_number(lo), hi_n = c16_number(hi);
    // (a far pointer's words stay two, numbers or not, but for the null pointer: a number written as a pointer is a near one, which
    // Watcom makes far with DS -- MAKEINTRESOURCE's 0:6283 would be DS:6283 -- and its segment word may be a selector the C back end
    // writes as the segment it is)
    if (p.pointer && lo_n && hi_n && (*lo_n & 0xFFFF) == 0 && (*hi_n & 0xFFFF) == 0) return c16_cast(c16_far_void(), lo);
    // a number's two words one number, where the high one is what a number has (0, or a negative one's FFFF; else it may be a selector
    // the C back end writes as the segment it is: MAKELONG keeps it a word)
    if (lo_n && hi_n && !p.pointer && ((*hi_n & 0xFFFF) == 0 || (*hi_n & 0xFFFF) == 0xFFFF)) {
        const std::uint32_t v = (static_cast<std::uint32_t>(*hi_n & 0xFFFF) << 16) | static_cast<std::uint32_t>(*lo_n & 0xFFFF);
        std::int64_t value = v;
        std::string t;
        if (p.is_signed && v >= 0x80000000u) {
            value = static_cast<std::int64_t>(v) - 0x100000000LL;
            t = std::to_string(value);
        } else if (const auto lt = c16_text(lo); (*hi_n & 0xFFFF) == 0 && lt && *lo_n >= 0 && !lt->starts_with("-")) {
            t = *lt;
        } else {
            t = v < 10 ? std::to_string(v) : std::format("0x{:x}", v);
        }
        return {{"node", "Lit"}, {"type", {{"kind", p.is_signed ? "i32" : "u32"}}}, {"value", value}, {"text", t}};
    }
    if (p.pointer) {
        // (a far pointer to void: the C back end writes it as an argument without a cast to bytes -- the prototype takes it as it is)
        return {{"node", "Call"}, {"type", c16_far_void()},
                {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "MK_FP"}, {"params", Json::array()}}}}},
                {"args", Json::array({std::move(hi), std::move(lo)})}};
    }
    const Json type = c16_int_type(p);
    if (hi_n && (*hi_n & 0xFFFF) == 0) return c16_word(std::move(lo));   // a word, which the prototype widens without its sign
    // lo = X + c, hi = the carry of it ((0xffff - c) < X): (DWORD)X + c
    if (lo.is_object() && lo.value("node", "") == "Binary" && lo.value("op", "") == "+" && lo.contains("left") && lo.contains("right")) {
        const auto c = c16_number(lo["right"]);
        const Json* carry = &hi;
        while (carry->is_object() && carry->value("node", "") == "Cast" && carry->contains("x")) carry = &(*carry)["x"];
        if (c && *c > 0 && *c <= 0xFFFF && carry->is_object() && carry->value("node", "") == "Binary" && carry->value("op", "") == "<" &&
            carry->contains("left") && carry->contains("right") && c16_number((*carry)["left"]) == 0xFFFF - *c &&
            (*carry)["right"].dump() == lo["left"].dump() && c16_words(lo["left"]) == 1) {
            Json sum = {{"node", "Binary"}, {"type", type}, {"op", "+"}, {"left", c16_cast(type, c16_word(lo["left"]))},
                        {"right", {{"node", "Lit"}, {"type", type}, {"value", *c}, {"text", lo["right"].value("text", std::to_string(*c))}}}};
            return sum;
        }
    }
    return {{"node", "Call"}, {"type", {{"kind", "u32"}}},
            {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "CONCAT22"}, {"params", Json::array()}}}}},
            {"args", Json::array({std::move(hi), std::move(lo)})}};
}

// The call's arguments in the header's order, or nullopt where they do not fit the signature.
std::optional<Json> c16_arrange(const Json& args, const Signature& sig, bool build) {
    if (!args.is_array()) return std::nullopt;
    std::vector<Json> out(sig.size());
    std::size_t i = 0;
    for (std::size_t k = sig.size(); k-- > 0;) {
        const Param& p = sig[k];
        if (i >= args.size()) return std::nullopt;
        const std::optional<int> w = c16_words(args[i]);
        if (!w) return std::nullopt;
        if (*w == p.words) {
            if (build) out[k] = c16_fit(args[i], p);
            i += 1;
        } else if (p.words == 2 && *w == 1 && i + 1 < args.size() && c16_words(args[i + 1]) == 1) {
            // (a far pointer whose segment is the number 0 and its offset not -- MAKEINTRESOURCE(n) -- does not fit: Watcom folds
            // MK_FP(0, n) to the number n, which it makes a far pointer with DS)
            const auto seg = c16_number(args[i + 1]), off = c16_number(args[i]);
            if (p.pointer && seg && (*seg & 0xFFFF) == 0 && !(off && (*off & 0xFFFF) == 0)) return std::nullopt;
            // (nor one that is two of the caller's own parameters: a far pointer it was passed as two words, which it pushes on as they
            // are -- made one, it is put together in registers first, longer code that may no longer fit the original's segment; it
            // waits for the parameter to be recovered as the pointer it is)
            const auto param = [](const Json& n) {
                return n.is_object() && n.value("node", "") == "Name" && n.contains("sym") && n["sym"].is_object() && n["sym"].value("kind", "") == "param";
            };
            if (p.pointer && param(args[i]) && param(args[i + 1])) return std::nullopt;
            if (build) out[k] = c16_join(args[i], args[i + 1], p);
            i += 2;
        } else {
            return std::nullopt;
        }
    }
    if (i != args.size()) return std::nullopt;
    Json a = Json::array();
    for (Json& x : out) a.push_back(std::move(x));
    return a;
}

std::string c16_callee(const Json& call) {
    if (!call.contains("target") || !call["target"].is_object() || call["target"].value("node", "") != "Name") return {};
    const Json& sym = call["target"].value("sym", Json::object());
    return sym.is_object() ? sym.value("name", "") : std::string();
}

}  // namespace

std::optional<int> sdk_words(std::string_view type) {
    const std::string t = c16_plain(type);
    if (t.find("NEAR") != std::string::npos || t.find("near") != std::string::npos) return 1;   // (a near pointer: one word)
    if (t.find('*') != std::string::npos) return 2;   // (the 16-bit headers' pointers are far unless they say near)
    static const std::set<std::string, std::less<>> one = {"WORD", "UINT", "int", "INT", "BOOL", "short", "SHORT", "unsigned", "unsigned int",
                                                          "unsigned short", "ATOM", "WPARAM", "BYTE", "char", "CHAR", "HFILE", "HANDLE", "HWND",
                                                          "HDC", "HINSTANCE", "HMODULE", "HGLOBAL", "HLOCAL", "HMENU", "HICON", "HCURSOR", "HBRUSH",
                                                          "HPEN", "HFONT", "HBITMAP", "HRGN", "HPALETTE", "HRSRC", "HTASK", "HGDIOBJ", "HMETAFILE",
                                                          "HACCEL", "HHOOK", "HDWP", "HDRVR", "HKEY", "COLORREF16", "WCHAR", "UCHAR", "LANGID"};
    static const std::set<std::string, std::less<>> two = {"DWORD", "LONG", "LPARAM", "LRESULT", "COLORREF", "ULONG", "long", "unsigned long",
                                                          "FARPROC", "HOOKPROC", "WNDPROC", "DLGPROC", "TIMERPROC", "HPSTR", "HPCSTR", "SEGPTR",
                                                          "LPCATCHBUF", "HKL"};
    if (one.contains(t)) return 1;
    if (two.contains(t)) return 2;
    if (t.size() > 2 && t.starts_with("LP") && t.find(' ') == std::string::npos) return 2;   // LPSTR, LPRECT, LPOFSTRUCT ...
    if (t.size() > 2 && t.starts_with("NP") && t.find(' ') == std::string::npos) return 1;   // NPSTR ...
    return std::nullopt;
}

std::optional<Signature> signature(const std::vector<std::pair<std::string, std::string>>& parameters) {
    Signature out;
    if (parameters.size() == 1 && c16_plain(parameters[0].first) == "void" && parameters[0].second.empty()) return out;
    for (const auto& [type, name] : parameters) {
        const std::optional<int> w = sdk_words(type);
        if (!w) return std::nullopt;
        const std::string t = c16_plain(type);
        out.push_back(Param{*w, *w == 2 && c16_is_pointer(t), c16_is_signed(t)});
    }
    return out;
}

void collect(const Json& original, const Signatures& known, Uses& uses) {
    Json doc = original;   // (the walk takes a mutable tree; nothing is changed)
    c16_walk(doc, [&](Json& n) {
        if (n.value("node", "") != "Call") return;
        const std::string callee = c16_callee(n);
        const auto sig = known.find(callee);
        if (sig == known.end()) return;
        const bool fits = n.contains("args") && c16_arrange(n["args"], sig->second, false).has_value();
        const auto [at, fresh] = uses.try_emplace(callee, fits);
        if (!fresh) at->second = at->second && fits;
    });
}

Signatures decide(const Signatures& known, const Uses& uses) {
    Signatures out;
    for (const auto& [symbol, fits] : uses)
        if (fits)
            if (const auto sig = known.find(symbol); sig != known.end()) out.emplace(symbol, sig->second);
    return out;
}

int order(Json& doc, const Signatures& in_sdk_order, std::set<std::string>* misfits, const ConstantName* constants, std::set<std::string>* named) {
    int made = 0;
    c16_walk(doc, [&](Json& n) {
        if (n.value("node", "") != "Call") return;
        const auto sig = in_sdk_order.find(c16_callee(n));
        if (sig == in_sdk_order.end()) return;
        if (std::optional<Json> args = n.contains("args") ? c16_arrange(n["args"], sig->second, true) : std::nullopt) {
            if (constants != nullptr && *constants) {
                // (a number the SDK names as this parameter's: written by its name, its value the same)
                for (std::size_t k = 0; k < args->size(); ++k) {
                    Json& a = (*args)[k];
                    const Param& p = sig->second[k];
                    if (p.pointer || a.value("node", "") != "Lit" || c16_pointer_typed(a) || !a.contains("value") || !a["value"].is_number_integer()) continue;
                    const std::int64_t mask = p.words == 2 ? 0xFFFFFFFFLL : 0xFFFFLL;
                    const std::optional<std::string> name = (*constants)(sig->first, k, sig->second.size(), a["value"].get<std::int64_t>() & mask);
                    if (!name || name->empty()) continue;
                    a["text"] = *name;
                    if (named != nullptr)
                        for (std::string_view part : text::split(*name, '|')) named->emplace(text::trim(part));
                }
            }
            n["args"] = std::move(*args);
            ++made;
        } else if (misfits != nullptr) {
            misfits->insert(sig->first);
        }
    });
    return made;
}

int name_results(Json& doc, const ResultName& name_of, std::set<std::string>* named) {
    int made = 0;
    c16_walk(doc, [&](Json& n) {
        if (n.value("node", "") != "Return" || !n.contains("expr") || !n["expr"].is_object()) return;
        Json& v = n["expr"];
        if (v.value("node", "") != "Lit" || c16_pointer_typed(v) || !v.contains("value") || !v["value"].is_number_integer()) return;
        std::int64_t value = v["value"].get<std::int64_t>();
        const std::optional<int> w = c16_words(v);
        if (w == 1 && value >= 0x8000 && value <= 0xFFFF) value -= 0x10000;   // (a word: its value as a signed one)
        const std::optional<std::string> name = name_of(value);
        if (!name || name->empty()) return;
        v["text"] = *name;
        if (named != nullptr) named->insert(*name);
        ++made;
    });
    return made;
}

std::string declaration(const std::string& symbol, const Signature& sig) {
    std::vector<std::string> types;
    for (const Param& p : sig)
        types.emplace_back(p.pointer ? "void __far *" : p.words == 2 ? (p.is_signed ? "int4" : "uint4") : (p.is_signed ? "int2" : "uint2"));
    return "extern uint4 __far __pascal " + symbol + "(" + (types.empty() ? std::string("void") : text::join(types, ", ")) + ");";
}

std::string pascal_symbol(std::string_view c_name) { return text::upper(c_name); }

}  // namespace cb::decompile::calls16
