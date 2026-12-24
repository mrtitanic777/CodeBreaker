// decompile/locals16.cpp -- a 16-bit function's locals named for what they are (see locals16.hpp).
#include "decompile/locals16.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <set>
#include <vector>

#include <nlohmann/json.hpp>

namespace cb::decompile::locals16 {

namespace {

// The Windows functions whose result a programmer names, and the SDK's name for that result.
constexpr std::array<std::pair<std::string_view, std::string_view>, 46> kResults = {{
    {"GlobalAlloc", "hMem"},          {"GlobalReAlloc", "hMem"},         {"GlobalHandle", "hMem"},        {"LocalAlloc", "hLocal"},
    {"LocalReAlloc", "hLocal"},       {"GlobalLock", "lpMem"},           {"LocalLock", "pLocal"},         {"GlobalSize", "cbMem"},
    {"OpenFile", "hf"},               {"_lopen", "hf"},                  {"_lcreat", "hf"},               {"LZOpenFile", "hf"},
    {"LZInit", "hf"},                 {"_lread", "cbRead"},              {"_lwrite", "cbWritten"},        {"LZRead", "cbRead"},
    {"_llseek", "lPos"},              {"LZSeek", "lPos"},                {"lstrlen", "cch"},              {"LoadString", "cch"},
    {"GetDC", "hdc"},                 {"GetWindowDC", "hdc"},            {"BeginPaint", "hdc"},           {"CreateCompatibleDC", "hdc"},
    {"CreateDC", "hdc"},              {"CreateWindow", "hwnd"},          {"CreateWindowEx", "hwnd"},      {"GetDlgItem", "hwnd"},
    {"GetParent", "hwndParent"},      {"GetFocus", "hwndFocus"},         {"GetActiveWindow", "hwndActive"}, {"FindWindow", "hwnd"},
    {"GetDesktopWindow", "hwndDesktop"}, {"LoadLibrary", "hModule"},     {"GetModuleHandle", "hModule"},  {"GetProcAddress", "lpfn"},
    {"FindResource", "hRsrc"},        {"LoadResource", "hRes"},          {"LockResource", "lpRes"},       {"SelectObject", "hOld"},
    {"CreatePen", "hpen"},            {"CreateSolidBrush", "hbr"},       {"CreateFontIndirect", "hfont"}, {"LoadIcon", "hicon"},
    {"LoadCursor", "hcur"},           {"AllocSelector", "sel"},
}};

// a1, a2 ... : a parameter the decompiler numbered
bool l16_numbered_param(std::string_view n) {
    if (n.size() < 2 || n[0] != 'a') return false;
    for (std::size_t i = 1; i < n.size(); ++i)
        if (n[i] < '0' || n[i] > '9') return false;
    return true;
}

bool l16_placeholder(std::string_view n) {
    // iVar2, piVar1, uStack_8, axStack_1c, local_8 -- not the registers on entry (in_AX, unaff_DS) nor anything the build reads by name
    const auto var = n.find("Var");
    if (var != std::string_view::npos && var >= 1 && var <= 3 && var + 3 < n.size()) {
        bool lower = true, digits = true;
        for (std::size_t i = 0; i < var; ++i) lower = lower && n[i] >= 'a' && n[i] <= 'z';
        for (std::size_t i = var + 3; i < n.size(); ++i) digits = digits && n[i] >= '0' && n[i] <= '9';
        if (lower && digits) return true;
    }
    const auto stack = n.find("Stack_");
    if (stack != std::string_view::npos && stack <= 3 && stack + 6 < n.size()) {
        bool lower = true, hex = true;
        for (std::size_t i = 0; i < stack; ++i) lower = lower && n[i] >= 'a' && n[i] <= 'z';
        for (std::size_t i = stack + 6; i < n.size(); ++i) hex = hex && ((n[i] >= '0' && n[i] <= '9') || (n[i] >= 'a' && n[i] <= 'f'));
        return lower && hex;
    }
    return false;
}

void l16_walk(Json& n, const std::function<void(Json&)>& visit) {
    if (n.is_object()) {
        visit(n);
        for (auto& [k, v] : n.items()) l16_walk(v, visit);
    } else if (n.is_array()) {
        for (Json& v : n) l16_walk(v, visit);
    }
}

// The local a Name node is, or "".
std::string l16_local(const Json& n) {
    if (!n.is_object() || n.value("node", "") != "Name") return {};
    const auto sym = n.find("sym");
    if (sym == n.end() || !sym->is_object() || sym->value("kind", "") != "local") return {};
    return sym->value("name", "");
}

// The parameter or local a Name node is, or "".
std::string l16_variable(const Json& n) {
    if (!n.is_object() || n.value("node", "") != "Name") return {};
    const auto sym = n.find("sym");
    if (sym == n.end() || !sym->is_object()) return {};
    const std::string kind = sym->value("kind", "");
    return kind == "local" || kind == "param" ? sym->value("name", "") : std::string();
}

// A value without the casts around it.
const Json& l16_bare(const Json& n) {
    const Json* v = &n;
    while (v->is_object() && (v->value("node", "") == "Cast" || v->value("node", "") == "Paren") && v->contains("x")) v = &(*v)["x"];
    return *v;
}

bool l16_mentions(const Json& n, const std::string& local) {
    bool found = false;
    Json copy = n;
    l16_walk(copy, [&](Json& x) { found = found || l16_local(x) == local; });
    return found;
}

// `L = L + 1` / `L = L + -1` / `L = L - 1`, or L++ / L--: the local it steps, or "".
std::string l16_step(const Json& n) {
    if (!n.is_object()) return {};
    const std::string node = n.value("node", "");
    if (node == "Unary") {
        const std::string op = n.value("op", "");
        if ((op.find("++") != std::string::npos || op.find("--") != std::string::npos) && n.contains("x")) return l16_local(l16_bare(n["x"]));
        return {};
    }
    if (node != "Assign" || !n.contains("target") || !n.contains("value")) return {};
    const std::string target = l16_local(n["target"]);
    const Json& v = l16_bare(n["value"]);
    if (target.empty() || v.value("node", "") != "Binary" || !v.contains("left") || !v.contains("right")) return {};
    const std::string op = v.value("op", "");
    const Json& right = l16_bare(v["right"]);
    const bool one = right.value("node", "") == "Lit" && right.contains("value") && right["value"].is_number_integer() &&
                     (right["value"].get<long long>() == 1 || right["value"].get<long long>() == -1);
    return (op == "+" || op == "-") && one && l16_local(l16_bare(v["left"])) == target ? target : std::string();
}

}  // namespace

std::string result_name(std::string_view function) {
    for (const auto& [f, n] : kResults)
        if (f == function) return std::string(n);
    return {};
}

std::map<std::string, std::string> plan(const Json& original, const ImportNames& imports, const structs16::ParamTypes* types) {
    Json doc = original;   // (the walks take a mutable tree; nothing is changed)
    // every name the function has, of whatever kind: a new one must be none of them
    std::set<std::string> taken;
    std::set<std::string> locals;
    std::set<std::string> params;   // (the parameters the decompiler numbered)
    l16_walk(doc, [&](Json& n) {
        if (const auto sym = n.find("sym"); sym != n.end() && sym->is_object()) {
            const std::string nm = sym->value("name", "");
            // (a structure's field is a name of its own space: lpMem->hf beside a local hf)
            if (sym->value("kind", "") != "field") taken.insert(nm);
            if (sym->value("kind", "") == "local" && l16_placeholder(nm)) locals.insert(nm);
            if (sym->value("kind", "") == "param" && l16_numbered_param(nm)) params.insert(nm);
        }
    });
    // what each placeholder holds: the kinds of every value assigned to it
    std::map<std::string, std::set<std::string>> holds;
    l16_walk(doc, [&](Json& n) {
        if (n.value("node", "") != "Assign" || !n.contains("target") || !n.contains("value")) return;
        const std::string target = l16_local(n["target"]);
        if (!locals.contains(target)) return;
        const Json& v = l16_bare(n["value"]);
        std::string kind;
        if (v.value("node", "") == "Call" && v.contains("target")) {
            const std::string callee = v["target"].value("sym", Json::object()).value("name", "");
            const auto real = imports.find(callee);
            kind = result_name(real != imports.end() ? real->second : callee);
        }
        holds[target].insert(kind.empty() ? std::string("?") : kind);
    });
    // which count: stepped by one in a loop whose condition reads it (in the order the loops come)
    std::vector<std::string> counters;
    l16_walk(doc, [&](Json& n) {
        const std::string node = n.value("node", "");
        if (node != "While" && node != "DoWhile" && node != "For") return;
        std::set<std::string> stepped;
        l16_walk(n, [&](Json& x) {
            const std::string s = l16_step(x);
            if (!s.empty() && locals.contains(s)) stepped.insert(s);
        });
        const Json cond = n.contains("cond") ? n["cond"] : Json();
        for (const std::string& s : stepped)
            if (!cond.is_null() && l16_mentions(cond, s) && std::find(counters.begin(), counters.end(), s) == counters.end()) counters.push_back(s);
    });
    std::map<std::string, std::string> renames;
    const auto give = [&](const std::string& from, const std::string& base) {
        for (int k = 1; k < 100; ++k) {
            const std::string to = k == 1 ? base : std::format("{}{}", base, k);
            if (!taken.contains(to)) {
                renames[from] = to;
                taken.insert(to);
                return;
            }
        }
    };
    for (const auto& [local, kinds] : holds)
        if (kinds.size() == 1 && *kinds.begin() != "?") give(local, *kinds.begin());
    // what each is passed as: the handle type of the SDK's prototype at every pass of it to a Windows function (and none of another type)
    if (types != nullptr) {
        std::map<std::string, std::set<std::string>> passed;   // {variable: the SDK types it is passed as; "" for a pass that names none}
        l16_walk(doc, [&](Json& n) {
            if (n.value("node", "") != "Call" || !n.contains("args") || !n["args"].is_array()) return;
            const auto sig = types->find(n.value("target", Json::object()).value("sym", Json::object()).value("name", ""));
            if (sig == types->end() || sig->second.size() != n["args"].size()) return;
            for (std::size_t i = 0; i < n["args"].size(); ++i) {
                const std::string v = l16_variable(l16_bare(n["args"][i]));
                if (!v.empty() && (locals.contains(v) || params.contains(v))) passed[v].insert(structs16::handle_name(sig->second[i]));
            }
        });
        for (const auto& [v, names] : passed)
            if (names.size() == 1 && !names.begin()->empty() && !renames.contains(v)) give(v, *names.begin());
    }
    static constexpr std::array<const char*, 3> kCounters = {"i", "j", "k"};
    std::size_t next = 0;
    for (const std::string& c : counters) {
        if (renames.contains(c)) continue;
        give(c, kCounters[std::min(next, kCounters.size() - 1)]);
        ++next;
    }
    return renames;
}

int name(Json& doc, const ImportNames& imports, const structs16::ParamTypes* types) {
    const std::map<std::string, std::string> renames = plan(doc, imports, types);
    if (renames.empty()) return 0;
    l16_walk(doc, [&](Json& n) {
        if (const auto sym = n.find("sym"); sym != n.end() && sym->is_object() && (sym->value("kind", "") == "local" || sym->value("kind", "") == "param")) {
            if (const auto r = renames.find(sym->value("name", "")); r != renames.end()) (*sym)["name"] = r->second;
        }
    });
    return static_cast<int>(renames.size());
}

std::string sdk_variable_type(std::string_view sdk_type) {
    std::string t;   // (without the words that do not change the type: FAR, const, NEAR)
    std::size_t at = 0;
    while (at < sdk_type.size()) {
        const std::size_t end = std::min(sdk_type.find(' ', at), sdk_type.size());
        const std::string_view w = sdk_type.substr(at, end - at);
        at = end + 1;
        if (w.empty() || w == "const" || w == "CONST" || w == "FAR" || w == "far" || w == "NEAR" || w == "near") continue;
        if (!t.empty()) return {};   // (two words: not one of the names)
        t = std::string(w);
    }
    if (t == "BOOL" || t == "HFILE" || t == "GLOBALHANDLE" || t == "LOCALHANDLE" || t == "ATOM") return t;
    if (t.size() < 3 || t[0] != 'H') return {};
    for (const char c : t)
        if (c < 'A' || c > 'Z') return {};
    return t;   // HWND, HDC, HANDLE, HMENU, HBRUSH ...
}

namespace {

bool l16_signed_type(std::string_view t) { return t == "BOOL" || t == "HFILE"; }

// A type of one word: "i16" (signed), "u16" or "" for another.
std::string l16_word(const Json& type) {
    if (!type.is_object()) return {};
    const std::string kind = type.value("kind", "");
    if (kind == "i16" || kind == "u16") return kind;
    if (kind == "class" && type.value("name", "") == "xunknown2") return "u16";
    return {};
}

// Every use of `var` the same code whether it is signed or not (see types()).
bool l16_bits_only(const Json& doc, const std::string& var) {
    bool ok = true;
    std::function<void(const Json&, const Json*, const std::string&)> visit = [&](const Json& n, const Json* parent, const std::string& key) {
        if (!ok) return;
        if (n.is_array()) {
            for (const Json& v : n) visit(v, parent, key);
            return;
        }
        if (!n.is_object()) return;
        if (n.value("node", "") == "Name" && l16_variable(n) == var) {
            const std::string p = parent != nullptr ? parent->value("node", "") : std::string();
            const std::string op = parent != nullptr ? parent->value("op", "") : std::string();
            bool safe = false;
            if (p == "Assign") safe = key == "target" || (key == "value" && parent->contains("target") && !l16_word((*parent)["target"].value("type", Json())).empty());
            else if (p == "Call") safe = key == "args";
            else if (p == "Binary") safe = op == "==" || op == "!=";
            else if (p == "Unary") safe = op == "!";
            else if (p == "If" || p == "While" || p == "DoWhile" || p == "For") safe = key == "cond";
            else if (p == "Cast") safe = !l16_word(parent->value("type", Json())).empty();
            else if (p == "Return") safe = true;   // (a function's result of a word: its own declaration says how it is read)
            else if (p == "Local" || p == "Param") safe = true;
            if (!safe) ok = false;
            return;
        }
        for (const auto& [k, v] : n.items()) visit(v, &n, k);
    };
    visit(doc, nullptr, "");
    return ok;
}

}  // namespace

std::map<std::string, std::string> types(const Json& original, const ResultTypes& results, const structs16::ParamTypes* params) {
    Json doc = original;   // (the walks take a mutable tree; nothing is changed)
    // each variable of one word, and whether the decompiler made it signed
    std::map<std::string, std::string> word;   // {variable: "i16" | "u16"}
    l16_walk(doc, [&](Json& n) {
        const std::string node = n.value("node", "");
        if (node != "Local" && node != "Param") return;
        const auto sym = n.find("sym");
        if (sym == n.end() || !sym->is_object()) return;
        const std::string kind = sym->value("kind", ""), nm = sym->value("name", "");
        if ((kind == "local" && l16_placeholder(nm)) || (kind == "param" && l16_numbered_param(nm)))
            if (const std::string w = l16_word(n.value("type", Json())); !w.empty()) word[nm] = w;
    });
    if (word.empty()) return {};
    // what each holds: the result types of the Windows functions assigned to it ("?" for anything else but a number)
    std::map<std::string, std::set<std::string>> holds;
    l16_walk(doc, [&](Json& n) {
        if (n.value("node", "") != "Assign" || !n.contains("target") || !n.contains("value")) return;
        const std::string target = l16_variable(n["target"]);
        if (!word.contains(target)) return;
        const Json& v = l16_bare(n["value"]);
        if (v.value("node", "") == "Lit") return;
        std::string type;
        if (v.value("node", "") == "Call" && v.contains("target"))
            if (const auto r = results.find(v["target"].value("sym", Json::object()).value("name", "")); r != results.end()) type = sdk_variable_type(r->second);
        holds[target].insert(type.empty() ? std::string("?") : type);
    });
    // what each is passed as: the prototype's type at every pass ("" for a pass at a type that is not one of the names)
    std::map<std::string, std::set<std::string>> passed;
    if (params != nullptr)
        l16_walk(doc, [&](Json& n) {
            if (n.value("node", "") != "Call" || !n.contains("args") || !n["args"].is_array()) return;
            const auto sig = params->find(n.value("target", Json::object()).value("sym", Json::object()).value("name", ""));
            if (sig == params->end() || sig->second.size() != n["args"].size()) return;
            for (std::size_t i = 0; i < n["args"].size(); ++i) {
                const std::string v = l16_variable(l16_bare(n["args"][i]));
                if (word.contains(v)) passed[v].insert(sdk_variable_type(sig->second[i]));
            }
        });
    std::map<std::string, std::string> typed;
    for (const auto& [v, w] : word) {
        std::set<std::string> said;
        bool unknown = false;
        if (const auto h = holds.find(v); h != holds.end())
            for (const std::string& t : h->second) {
                if (t == "?") unknown = true;
                else said.insert(t);
            }
        const auto p = passed.find(v);
        if (p != passed.end()) said.insert(p->second.begin(), p->second.end());
        // (one type said, and by a pass where something else is assigned to it too)
        if (said.size() != 1 || said.begin()->empty() || (unknown && p == passed.end())) continue;
        const std::string& t = *said.begin();
        const bool now_signed = w == "i16";
        if (now_signed != l16_signed_type(t) && !l16_bits_only(doc, v)) continue;
        typed[v] = t;
    }
    return typed;
}

}  // namespace cb::decompile::locals16
