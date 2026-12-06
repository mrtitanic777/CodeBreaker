#include "build/l2cc/measure.hpp"

#include <algorithm>
#include <chrono>
#include <format>

#include "build/l2cc/l2cc.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/text.hpp"
#include "translate/l2.hpp"

namespace stdfs = std::filesystem;

namespace cb::build::l2cc {

namespace measure_detail {   // (named: the unity batches put other files' helpers beside these)

// How many locals a tree declares (the C back end writes one line for each, then an empty line).
std::size_t ml_locals(const Json& j) {
    std::size_t n = 0;
    if (j.is_object()) {
        if (j.value("node", "") == "Local") ++n;
        for (const auto& [_, v] : j.items()) n += ml_locals(v);
    } else if (j.is_array()) {
        for (const auto& v : j) n += ml_locals(v);
    }
    return n;
}

// A function's text cut in two: its definition with the statements left out (its head, `{`, the declarations of its locals,
// `}`), and its statements. The locals end at the empty line after them: the `locals` lines the tree declares, or, where the
// module's passes declared others, the first empty line after `{` with only declarations above it. None when it is not laid
// out so.
struct MlCut {
    std::string definition, statements;
};

bool ml_declaration(std::string_view l) {
    if (!l.ends_with(";") || l.starts_with("return") || l.find('(') != std::string_view::npos && l.find("codebreaker_") == std::string_view::npos)
        return false;
    return l.find('=') == std::string_view::npos || l.find("codebreaker_") != std::string_view::npos;
}

std::optional<MlCut> ml_cut(const std::string& text, std::size_t locals) {
    const auto lines = text::lines(text);
    std::size_t open = 0;
    while (open < lines.size() && text::trim(lines[open]) != "{") ++open;
    if (open == lines.size()) return std::nullopt;
    std::size_t end = open;   // the last line of the declarations
    if (locals > 0 && open + locals + 1 < lines.size() && text::trim(lines[open + locals + 1]).empty()) {
        end = open + locals;
    } else {
        int fields = 0;   // (inside a structure declared over several lines: the passes' `_Packed struct {` ... `} codebreaker_frame;`)
        for (std::size_t k = open + 1; k < lines.size(); ++k) {
            const std::string_view l = text::trim(lines[k]);
            if (fields > 0) {
                if (l.starts_with("}")) {
                    --fields;
                    if (fields == 0 && !l.ends_with(";")) break;
                } else if (l.ends_with("{")) {
                    ++fields;
                }
                continue;
            }
            if (l.empty()) {
                end = k - 1;
                break;
            }
            if (l.ends_with("{") && (l.find("struct") != std::string_view::npos || l.find("union") != std::string_view::npos) &&
                l.find('(') == std::string_view::npos) {
                ++fields;
                continue;
            }
            if (!ml_declaration(l)) break;   // (no declarations: the statements start at once)
        }
    }
    MlCut cut;
    for (std::size_t k = 0; k <= end; ++k) cut.definition += std::string(lines[k]) + "\n";
    cut.definition += "}\n";
    std::size_t last = lines.size();
    while (last > end + 1 && text::trim(lines[last - 1]).empty()) --last;
    if (last <= end + 1 || text::trim(lines[last - 1]) != "}") return std::nullopt;
    for (std::size_t k = end + 1; k + 1 < last; ++k) cut.statements += std::string(lines[k]) + "\n";
    return cut;
}

// A text as compared: its lines without the spaces at their ends, and no empty lines at its ends.
std::string ml_shape(std::string_view t) {
    std::string out;
    for (const std::string_view line : text::lines(t)) {
        std::string_view l = line;
        while (!l.empty() && (l.back() == ' ' || l.back() == '\t' || l.back() == '\r')) l.remove_suffix(1);
        out += std::string(l) + "\n";
    }
    const std::size_t from = out.find_first_not_of('\n');
    if (from == std::string::npos) return "";
    out.erase(0, from);
    while (out.size() > 1 && out[out.size() - 1] == '\n' && out[out.size() - 2] == '\n') out.pop_back();
    return out;
}

constexpr std::string_view kInclude = "#include \"m.h\"\n\n";

}  // namespace measure_detail

Measured measure(x86cc::Target target, const std::string& header, const std::vector<BuiltFunction>& functions, const stdfs::path& folder,
                 const std::map<std::string, std::string>& environment, Spelling spelling) {
    using namespace measure_detail;
    Measured m;
    auto note = [&m](std::map<std::string, std::size_t>& counts, const std::string& what, const std::string& name) {
        ++counts[what];
        m.functions[what].push_back(name);
    };
    std::error_code ec;
    const bool keep = env::flag("CB_L2CC_KEEP");
    for (const BuiltFunction& f : functions) {
        if (f.stand_in) {   // (not compiled from its text either)
            ++m.text_fails;
            m.functions["not compiled from its text"].push_back(f.name);
            continue;
        }
        if (f.tree == nullptr) {
            note(m.declined, "no tree", f.name);
            continue;
        }
        const std::size_t locals = ml_locals(translate::l2::to_json(*f.tree));
        const std::optional<MlCut> tree_cut = ml_cut(f.tree_text, locals), built_cut = ml_cut(f.text, locals);
        // (the statements decide: a head and locals the module's passes wrote otherwise are the build's own text, compiled as such)
        const bool same_statements = tree_cut && built_cut && ml_shape(tree_cut->statements) == ml_shape(built_cut->statements);
        std::string rewrite;   // what wrote the statements otherwise than the tree's text, if anything
        if (!same_statements) {
            if (keep) {   // (the three texts, to be read)
                stdfs::create_directories(folder / "rewritten");
                fs::write_text(folder / "rewritten" / (f.name + ".tree.c"), f.tree_text);
                fs::write_text(folder / "rewritten" / (f.name + ".passed.c"), f.passed_text);
                fs::write_text(folder / "rewritten" / (f.name + ".built.c"), f.text);
            }
            const std::optional<MlCut> passed_cut = ml_cut(f.passed_text, locals);
            const bool by_passes = !tree_cut || !passed_cut || ml_shape(tree_cut->statements) != ml_shape(passed_cut->statements);
            rewrite = by_passes ? "statements, by the module's passes (written as text by the C back end)" : "statements, by the build's text passes";
            if (!built_cut) {
                note(m.rewritten, rewrite, f.name);
                continue;
            }
        }
        const std::string why = declines(f.tree, target, f.handed);
        if (!why.empty()) {
            note(m.declined, why, f.name);
            continue;
        }
        const std::string& definition = built_cut->definition;
        const bool own_head = !tree_cut || ml_shape(tree_cut->definition) != ml_shape(built_cut->definition);
        const stdfs::path dir = folder / f.name;
        stdfs::remove_all(dir, ec);
        stdfs::create_directories(dir);
        fs::write_text(dir / "m.h", header);
        // (read once before either way is timed: the first open of a file just written pays for the system's look at it, and the
        // way compiled first would pay that for both)
        (void)fs::read_file(dir / "m.h");
        Unit unit{.header = std::string(kInclude), .functions = {const_cast<translate::ir::Node*>(f.tree)}, .period16 = spelling.period16};
        unit.definitions[f.name] = definition;
        if (f.handed != nullptr) unit.handed[f.name] = *f.handed;
        if (!f.words.empty()) unit.words[f.name] = f.words;
        const auto l2_start = std::chrono::steady_clock::now();
        const Result l2 = compile(target, unit, "u.c", f.flags, dir, environment);
        const double l2_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - l2_start).count();
        if (!l2.declined.empty()) {
            if (!rewrite.empty()) note(m.rewritten, rewrite, f.name);
            else note(m.declined, l2.declined.front().substr(l2.declined.front().find(": ") + 2), f.name);
            stdfs::remove_all(dir, ec);
            continue;
        }
        const auto time = stdfs::last_write_time(dir / "u.c");
        std::optional<Bytes> from_l2;
        if (stdfs::exists(dir / "u.obj")) from_l2 = fs::read_file(dir / "u.obj");
        if (keep && from_l2) fs::write_file(dir / "l2.obj", *from_l2);   // (the L2 way's object, to be compared)
        if (keep && !l2.failed.empty()) fs::write_text(dir / "l2.failed.txt", l2.failed);
        if (keep) fs::write_text(dir / "l2.run.txt", l2.run.out + l2.run.err);
        if (keep && f.handed != nullptr) {   // (what the C back end's passes wrote otherwise, by node)
            std::string list;
            for (const translate::native_l2::Handed& h : *f.handed) list += std::format("{} {} {}: {}\n", h.at, h.what, h.node, h.text);
            fs::write_text(dir / "handed.txt", list);
        }
        stdfs::remove(dir / "u.obj", ec);
        std::vector<std::string> args = f.flags;
        args.push_back("u.c");
        const auto text_start = std::chrono::steady_clock::now();
        fs::write_text(dir / "u.c", std::string(kInclude) + f.text + "\n");
        stdfs::last_write_time(dir / "u.c", time);
        const x86cc::Run text = x86cc::compile(target, args, dir, environment);
        const double text_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - text_start).count();
        if (text.exit_code != 0 || !stdfs::exists(dir / "u.obj")) {
            ++m.text_fails;
            m.functions["not compiled from its text"].push_back(f.name);
            if (keep) fs::write_text(dir / "text.run.txt", text.out + text.err);
            if (!keep) stdfs::remove_all(dir, ec);   // (kept, to be looked at: u.c and the compiler's own words)
            continue;
        }
        const Bytes from_text = fs::read_file(dir / "u.obj");
        if (!l2.failed.empty() && !rewrite.empty()) {   // (a name the passes declared or rewrote: what the tree holds is not it)
            note(m.rewritten, rewrite, f.name);
            if (keep) continue;   // (its folder kept, to be looked at)
        } else if (!l2.failed.empty()) {
            const std::string refused = l2.failed.substr(l2.failed.find(": ") + 2);
            note(m.declined, "front end: " + refused, f.name);
        } else if (l2.run.exit_code == 0 && from_l2 && *from_l2 == from_text) {
            ++m.same;
            m.l2_ms += l2_ms;
            m.text_ms += text_ms;
            m.types_made += l2.types_made;
            m.types_read += l2.types_read;
            if (own_head) ++m.own_heads;
            if (!rewrite.empty()) ++m.same_rewritten;
            if (l2.handed > 0) ++m.with_handed;
            if (!f.words.empty()) ++m.with_words;
            m.handed += l2.handed;
        } else if (!rewrite.empty()) {   // (the tree does not hold what the passes wrote: not a fault of the lowering)
            note(m.rewritten, rewrite, f.name);
            if (keep) continue;   // (its folder kept, to be looked at)
        } else {
            ++m.different;
            m.differing.push_back(f.name);
            continue;   // (its folder kept, to be looked at)
        }
        stdfs::remove_all(dir, ec);
    }
    return m;
}

std::string report(const std::string& module, const Measured& m) {
    std::size_t declined = 0, rewritten = 0;
    for (const auto& [_, n] : m.declined) declined += n;
    for (const auto& [_, n] : m.rewritten) rewritten += n;
    std::string out = std::format(
        "{}: through L2 on the build's path: {} the same, {} different, {} declined, {} rewritten after the tree, {} not compiled from "
        "their text; the same ones compiled in {} ms through L2, {} ms from their text; their casts' types {} made from the tree, {} "
        "read from text; of the same, {} with the head and locals the module's passes wrote, {} whose statements the passes "
        "rewrote to the same code, {} with {} nodes built from the text the C back end's passes gave them, {} with words as the "
        "build's text passes wrote them\n",
        module, m.same, m.different, declined, rewritten, m.text_fails, static_cast<long>(m.l2_ms), static_cast<long>(m.text_ms),
        m.types_made, m.types_read, m.own_heads, m.same_rewritten, m.with_handed, m.handed, m.with_words);
    auto named = [&m](const std::string& what) {   // (the functions, after what)
        const auto it = m.functions.find(what);
        if (it == m.functions.end()) return std::string();
        std::string list;
        for (const std::string& f : it->second) list += (list.empty() ? " (" : ", ") + f;
        return list + ")";
    };
    for (const auto& [what, n] : m.rewritten) out += std::format("  rewritten {}: {}{}\n", n, what, named(what));
    std::vector<std::pair<std::size_t, std::string>> by;
    for (const auto& [what, n] : m.declined) by.emplace_back(n, what);
    std::sort(by.rbegin(), by.rend());
    for (const auto& [n, what] : by) out += std::format("  declined {}: {}{}\n", n, what, named(what));
    if (m.text_fails != 0) out += std::format("  not compiled from their text {}: the build's own text{}\n", m.text_fails, named("not compiled from its text"));
    for (const std::string& d : m.differing) out += "  DIFFERENT " + d + "\n";
    return out;
}

}  // namespace cb::build::l2cc
