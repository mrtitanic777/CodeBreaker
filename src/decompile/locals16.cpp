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

}  // namespace cb::decompile::locals16
