#include "core/env.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <format>

#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::env {

namespace {

// The short names the rows of env_table.inc use.
constexpr Kind F = Kind::flag, N = Kind::number, P = Kind::path, T = Kind::text, L = Kind::list;
constexpr Effect R = Effect::results, W = Effect::where, S = Effect::speed, D = Effect::diagnostics, X = Effect::test, Y = Effect::system;

const std::vector<Variable>& table() {
    static const std::vector<Variable> rows = [] {
        std::vector<Variable> v = {
#include "core/env_table.inc"
        };
        std::sort(v.begin(), v.end(), [](const Variable& a, const Variable& b) {
            if (a.effect != b.effect) return a.effect < b.effect;
            return a.name < b.name;
        });
        return v;
    }();
    return rows;
}

bool is_family(const Variable& v) { return !v.name.empty() && v.name.back() == '*'; }

// A name that is not in the table is a bug in the program, not in its input: say it and stop, so it cannot go unnoticed.
[[noreturn]] void unlisted(std::string_view name) {
    std::fprintf(stderr, "env: the variable %.*s is read but is not in the table (kernel/Runtime/include/core/env_table.inc): add a row for it\n", static_cast<int>(name.size()), name.data());
    std::fflush(stderr);
    std::abort();
}

void require_listed(std::string_view name) {
    if (find(name) == nullptr) unlisted(name);
}

}  // namespace

std::span<const Variable> variables() { return table(); }

const Variable* find(std::string_view name) {
    for (const Variable& v : table()) {
        if (!is_family(v)) {
            if (v.name == name) return &v;
        } else if (v.name != "CB_*" && name.starts_with(v.name.substr(0, v.name.size() - 1))) {
            return &v;   // (CB_KIT_<NAME>; the CB_<SETTING> family is only read through family(), so that a misspelt CB_ name is still caught)
        }
    }
    return nullptr;
}

std::string_view kind_name(Kind kind) {
    switch (kind) {
        case Kind::flag: return "flag";
        case Kind::number: return "number";
        case Kind::path: return "path";
        case Kind::text: return "text";
        case Kind::list: return "list";
    }
    return "text";
}

std::string_view effect_name(Effect effect) {
    switch (effect) {
        case Effect::results: return "results";
        case Effect::where: return "where";
        case Effect::speed: return "speed";
        case Effect::diagnostics: return "diagnostics";
        case Effect::test: return "test";
        case Effect::system: return "system";
    }
    return "results";
}

// ---- reading ----------------------------------------------------------------------------------------------------------------------

std::optional<std::string> get(std::string_view name) {
    require_listed(name);
    std::optional<std::string> v = fs::get_env(name);
    if (v && v->empty()) return std::nullopt;   // (set to nothing is not set: the same on every platform)
    return v;
}

bool is_set(std::string_view name) { return get(name).has_value(); }

bool is_off(std::string_view value) {
    const std::string s = text::lower(text::trim(value));
    return s == "0" || s == "false" || s == "no" || s == "off" || s == "none";
}

bool is_on(std::string_view value) {
    if (text::trim(value).empty()) return false;
    return !is_off(value);
}

bool flag(std::string_view name, bool fallback) {
    const std::optional<std::string> v = get(name);
    if (!v || text::trim(*v).empty()) return fallback;
    return !is_off(*v);
}

std::string text(std::string_view name, std::string_view fallback) {
    std::optional<std::string> v = get(name);
    return v ? std::move(*v) : std::string(fallback);
}

std::optional<std::filesystem::path> path(std::string_view name) {
    const std::optional<std::string> v = get(name);
    if (!v) return std::nullopt;
    const std::string_view cleaned = text::trim(text::trim(*v), "\"");
    if (cleaned.empty()) return std::nullopt;
    return fs::from_text(std::string(cleaned));
}

std::optional<long long> number(std::string_view name) {
    const std::optional<std::string> v = get(name);
    if (!v) return std::nullopt;
    const std::string_view s = text::trim(*v);
    long long out = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    if (ec != std::errc() || end != s.data() + s.size()) return std::nullopt;
    return out;
}

std::optional<double> decimal(std::string_view name) {
    const std::optional<std::string> v = get(name);
    if (!v) return std::nullopt;
    const std::string_view s = text::trim(*v);
    double out = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    if (ec != std::errc() || end != s.data() + s.size()) return std::nullopt;
    return out;
}

std::vector<std::string> list(std::string_view name) {
    std::vector<std::string> out;
    const std::optional<std::string> v = get(name);
    if (!v) return out;
#ifdef _WIN32
    constexpr char kSeparator = ';';
#else
    constexpr char kSeparator = ':';
#endif
    for (const std::string_view item : text::split(*v, kSeparator))
        if (!text::trim(item).empty()) out.emplace_back(text::trim(item));
    return out;
}

std::optional<std::string> inherited(std::string_view name) {
    std::optional<std::string> v = fs::get_env(name);
    if (v && v->empty()) return std::nullopt;
    return v;
}

std::optional<std::string> family(std::string_view prefix, std::string_view name) {
    const std::string row = std::string(prefix) + "*";
    const bool listed = std::any_of(table().begin(), table().end(), [&](const Variable& v) { return v.name == row; });
    if (!listed) unlisted(row);
    std::optional<std::string> v = fs::get_env(std::string(prefix) + std::string(name));
    if (v && v->empty()) return std::nullopt;
    return v;
}

// ---- the help and the reference page ---------------------------------------------------------------------------------------------

namespace {

struct Group {
    Effect effect;
    std::string_view title;
    std::string_view about;
};

constexpr Group kGroups[] = {
    {Effect::results, "These change the results", "Set them the same way in the runs you compare."},
    {Effect::where, "These say where something is", "A tool, a folder or a file CodeBreaker would otherwise look for itself."},
    {Effect::speed, "These change speed or memory only", "The output is the same."},
    {Effect::diagnostics, "These only add output", "Logs, traces, dumps and kept scratch files."},
    {Effect::test, "These are for tests", "Read only by tests and test harnesses: opt-in proofs, golden updates, sample folders."},
    {Effect::system, "These are the system's own", "Not CodeBreaker's: it reads them to find things."},
};

std::string reader_note(const Variable& v) {
    if (v.reader == "program") return {};
    if (v.reader == "runtime") return "game runtime";
    if (v.reader == "engine") return "decompiler engine";
    if (v.reader == "tool") return "helper program";
    if (v.reader == "output") return "programs CodeBreaker writes";
    return std::string(v.reader);
}

std::string display_name(const Variable& v) {
    if (v.name == "CB_*") return "CB_<SETTING>";
    if (v.name.size() > 1 && v.name.ends_with('*')) return std::string(v.name.substr(0, v.name.size() - 1)) + "<NAME>";
    return std::string(v.name);
}

}  // namespace

std::string help_text() {
    std::string out;
    out += "Environment variables CodeBreaker reads\n\n";
    out += "On/off switches (type flag) follow one rule: not set (or empty) means the switch's own default, which the line says when it is on;\n";
    out += "0, false, no, off or none (any case) means off; anything else (1, true, yes, a name) means on.\n";
    out += "An empty value counts as not set.\n";
    for (const Group& g : kGroups) {
        out += std::format("\n{} -- {}\n\n", g.title, g.about);
        std::size_t width = 0;
        for (const Variable& v : table())
            if (v.effect == g.effect) width = std::max(width, display_name(v).size());
        for (const Variable& v : table()) {
            if (v.effect != g.effect) continue;
            const std::string note = reader_note(v);
            out += std::format("  {:<{}}  {:<6}  {}{}\n", display_name(v), width, kind_name(v.kind), v.meaning, note.empty() ? std::string() : " [" + note + "]");
        }
    }
    return out;
}

std::string reference_page() {
    std::string out;
    out += "# Environment variables\n\n";
    out += "<!-- Generated by `codebreaker help env --markdown`; the table is kernel/Runtime/include/core/env_table.inc. Do not edit this page by hand: the test core.env.the_reference_page_matches_the_table fails when they differ. -->\n\n";
    out += "CodeBreaker reads these environment variables, and no others. Every one is a row of one table in the code\n";
    out += "(`kernel/Runtime/include/core/env_table.inc`), read through one API (`kernel/Runtime/include/core/env.hpp`); `codebreaker help env` prints the same list in your terminal.\n\n";
    out += "**On/off switches** (type `flag`) follow one rule everywhere. Not set, or set to an empty value: the switch's own default (off, unless\n";
    out += "the row says it is on by default). Set to `0`, `false`, `no`, `off` or `none` (any case): off. Set to anything else (`1`, `true`, `yes`, a name): on.\n\n";
    out += "**Types:** `flag` on/off; `number` a whole number (a decimal one where the row says); `path` a file or folder; `text` free text;\n";
    out += "`list` several items separated by `;` on Windows and `:` elsewhere.\n\n";
    out += "Settings of `settings.json` can also be given as `CB_<SETTING>` (the upper-case name: `corpus` is `CB_CORPUS`); the environment wins over the file.\n";
    for (const Group& g : kGroups) {
        out += std::format("\n## {}\n\n{}\n\n| Variable | Type | Meaning |\n| --- | --- | --- |\n", g.title, g.about);
        for (const Variable& v : table()) {
            if (v.effect != g.effect) continue;
            const std::string note = reader_note(v);
            std::string meaning(v.meaning);
            if (!note.empty()) meaning += " *(" + note + ")*";
            out += std::format("| `{}` | {} | {} |\n", display_name(v), kind_name(v.kind), meaning);
        }
    }
    return out;
}

}  // namespace cb::env
