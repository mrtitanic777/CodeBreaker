// build/module_gate.cpp -- the gate: each function of a 16-bit module rebuilt from C is run beside the original's, on its own, every call
// out answered alike on both sides; one that does not do what the original does is rebuilt from its own instructions instead. A function's
// verdict is kept in the build cache by everything that makes it, so a function the same as in an earlier build is not run again.

#include <algorithm>
#include <set>

#include "base/cache.hpp"
#include "build/module_internal.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"

namespace cb::build::module {

namespace stdfs = std::filesystem;

namespace internal {

std::map<std::string, std::string> gate_keys(const Services& services, const stdfs::path& module, const std::vector<std::string>& names,
                                             const decompile::c_text::Module16& m) {
    static const Regex called_name(R"(\b([A-Za-z_]\w*)\s*\()");
    const std::string module_key = base::cache::key({fs::read_file(module)});
    // (everything else the verdicts depend on -- the compiler and its options, what each Windows call removes, the branch-guided inputs the checker
    // runs, the explorers, the emulators -- is the gate's stamp)
    const std::string tools = base::cache::key({services.gate_stamp ? services.gate_stamp() : std::string(), "build/module gate16 cb 5", env::flag("CB_FILL") ? "structures filled" : "",
                                                                                   env::get("CB_SEQ").has_value() ? "message sequences " + *env::get("CB_SEQ") : ""});
    const std::string header = base::cache::key({m.made.header()});
    // (and the description's lines for the function and for each it calls: the checker answers a call as the description says the callee does --
    // what it removes, what it returns -- so a callee described anew is a verdict to make again)
    std::map<std::string, std::string> name_line;
    if (m.description) {
        for (const std::string& line : m.description->lines) {
            const std::vector<std::string_view> p = text::split(line, '\t');
            if ((p[0] == "F" || p[0] == "X") && p.size() > 2) name_line[std::string(p[2])] = line;
        }
    }
    const OrderedMap<std::string, std::string> texts = m.made.texts();
    // (CB_C_FROM's text for a function is what is compiled: left out, a body tried by hand left its verdict to the decompiler's own C)
    const std::optional<std::string> by_hand = env::get("CB_C_FROM");
    std::map<std::string, std::string> out;
    for (const std::string& n : names) {
        const std::string* text = texts.find(n);
        std::set<std::string> called = {n};
        if (text != nullptr) {
            called_name.for_each_match(*text, [&](const RegexMatch& match) {
                called.emplace(match.group(1));
                return true;
            });
        }
        std::vector<std::string> deps;
        for (const std::string& c : called) {
            if (const auto line = name_line.find(c); line != name_line.end()) deps.push_back(line->second);
        }
        std::sort(deps.begin(), deps.end());
        if (by_hand && !by_hand->empty()) {
            if (const stdfs::path file = stdfs::path(*by_hand) / (n + ".c"); stdfs::exists(file)) deps.push_back("by hand: " + fs::read_text(file));
        }
        out[n] = base::cache::key({module_key, tools, header, n, text != nullptr ? *text : std::string(), deps});
    }
    return out;
}

// A function's C with its far pointers volatile, those of its locals and, copied into locals, those of its parameters (the compiler does not heed the
// word on a parameter declared the old way): each is then loaded where it is used. The registers' owner is free to load one early, `les bx, [bp+6]` at the
// top, and does; the original loads it past the test that it is one, and a selector that is none is then a fault only here (SETUPX's 3:5CC6, 3:74CE,
// 35:2246). A word that is a pointer's segment, `MK_FP(a4, ..)`, is one too. Nothing: the function has none.
std::optional<std::string> late_pointers(const std::string& text) {
    static const Regex far_pointer(R"(^( *)([\w ]+ __far \*)(\w+);$)"), word(R"(^( *)(\w+) (\w+)((?: = [^;]+)?);$)");
    const std::size_t open = text.starts_with("{\n") ? 0 : text.find("\n{\n");
    if (open == std::string::npos) return std::nullopt;
    const std::size_t body_at = text.find("{\n", open) + 2;
    std::string body = text.substr(body_at), copies;
    const auto segment = [&](const std::string& n) { return text.find("MK_FP(" + n + ",") != std::string::npos; };
    const auto pointed = [&](const std::string& n) { return Regex(R"(__far \*\)\s*)" + n + R"(\b)").search(text).has_value(); };
    // (its declaration, volatile; nullopt: not a far pointer's)
    const auto declared = [&](std::string_view line, const std::string& as) -> std::optional<std::pair<std::string, std::string>> {
        if (const auto m = far_pointer.match(line)) {
            const std::string n(m->group(3));
            return std::pair(n, std::string(m->group(1)) + std::string(m->group(2)) + " volatile " + n + as + ";");
        }
        if (const auto m = word.match(line); m && m->group(2) != "return" && m->group(2) != "goto") {
            const std::string n(m->group(3)), type(m->group(2));
            const bool four = type.ends_with('4');
            if (four ? pointed(n) : type.ends_with('2') && segment(n)) return std::pair(n, std::string(m->group(1)) + type + " volatile " + n + as + std::string(m->group(4)) + ";");
        }
        return std::nullopt;
    };
    bool changed = false;
    // the locals: the lines up to the first that is empty
    std::string decls, rest = body;
    if (const std::size_t end = body.find("\n  \n") != std::string::npos ? std::min(body.find("\n  \n"), body.find("\n\n")) : body.find("\n\n"); end != std::string::npos) {
        rest = body.substr(end);
        std::vector<std::string> lines;
        for (const std::string_view line : text::split(std::string_view(body).substr(0, end), '\n')) {
            const auto late = declared(line, "");
            changed = changed || late.has_value();
            lines.push_back(late ? late->second : std::string(line));
        }
        decls = text::join(lines, "\n");
    }
    body = decls + rest;
    // the parameters: a local of each (not one whose address finds another's place, `(char *)&a1 + 4`)
    for (const std::string_view line : text::split(std::string_view(text).substr(0, open + 1), '\n')) {
        const auto late = declared(line, "_late");
        if (!late) continue;
        const std::string& n = late->first;
        if (std::string others = Regex(R"(\(char \*\)&)" + n + R"( \+ [02]\))").replace_all(body, ""); Regex("&" + n + R"(\b)").search(others)) continue;
        body = Regex(R"(\b)" + n + R"(\b)").replace_all(body, n + "_late");
        copies += "  " + late->second.substr(0, late->second.size() - 1) + " = " + n + ";\n";
        changed = true;
    }
    if (!changed) return std::nullopt;
    return text.substr(0, body_at) + copies + body;
}

std::vector<Checked> least_run_first(const std::map<std::string, std::string>& checked) {
    static const Regex counted(R"(ran (\d+) of (\d+) instructions)");
    std::vector<Checked> out;
    for (const auto& [name, said] : checked) {
        Checked c{name, 0, 0, said.find("; arguments not known:") != std::string::npos};
        if (const auto m = counted.search(said)) {
            c.ran = text::parse_int<std::uint64_t>(m->group(1)).value_or(0);
            c.instructions = text::parse_int<std::uint64_t>(m->group(2)).value_or(0);
        }
        out.push_back(std::move(c));
    }
    std::stable_sort(out.begin(), out.end(), [](const Checked& a, const Checked& b) { return a.share() < b.share(); });
    return out;
}

static std::string late_key(const std::string& name, const std::string& text) { return base::cache::key({"far pointers late 1", name, text}); }

}  // namespace internal

std::vector<std::string> ModuleBuilder::load_late(decompile::c_text::Module16& m, OrderedMap<std::string, std::string>& differ, std::set<std::string>& marks) const {
    std::vector<std::string> out;
    const OrderedMap<std::string, std::string> texts = m.made.texts();
    OrderedMap<std::string, std::string> left, late;
    for (const auto& [name, why] : differ) {
        const std::string* text = texts.find(name);
        const bool faults = why.find("ours fault") != std::string::npos && why.find("original fault") == std::string::npos;
        const auto written = faults && text != nullptr && text->find(" volatile ") == std::string::npos ? internal::late_pointers(*text) : std::nullopt;
        if (!written) {
            left.insert_or_assign(name, why);
            continue;
        }
        const std::string mark = internal::late_key(name, *text);
        marks.insert(mark);
        if (services_.cache != nullptr) services_.cache->put("late16", mark, ByteView(reinterpret_cast<const std::uint8_t*>("1"), 1));
        late.insert_or_assign(name, *written);
        out.push_back(name);
    }
    m.made.update_texts(late);
    differ = std::move(left);
    return out;
}

void ModuleBuilder::written_late(decompile::c_text::Module16& m, const std::set<std::string>& marks) const {
    if (services_.cache == nullptr && marks.empty()) return;
    OrderedMap<std::string, std::string> late;
    for (const auto& [name, text] : m.made.texts()) {
        const std::string mark = internal::late_key(name, text);
        if (!marks.contains(mark) && !(services_.cache != nullptr && services_.cache->get("late16", mark))) continue;
        if (auto written = internal::late_pointers(text)) late.insert_or_assign(name, std::move(*written));
    }
    m.made.update_texts(late);
}

std::optional<OrderedMap<std::string, std::string>> ModuleBuilder::gate_known(const stdfs::path& module, const decompile::c_text::Module16& m) const {
    if (services_.cache == nullptr) return std::nullopt;
    const std::optional<Bytes> names = services_.cache->get("gate16_set", base::cache::key({fs::read_file(module), m.made.header()}));
    if (!names) return std::nullopt;
    std::vector<std::string> list;
    for (std::string_view n : text::split(as_text(*names), '\n')) {
        if (!n.empty()) list.emplace_back(n);
    }
    OrderedMap<std::string, std::string> differ;
    for (const auto& [name, key] : internal::gate_keys(services_, module, list, m)) {
        const std::optional<Bytes> had = services_.cache->get("gate16", key);
        if (!had) return std::nullopt;
        if (!had->empty() && (*had)[0] == 'D') differ.insert_or_assign(name, std::string(as_text(ByteView(*had).subspan(1))));
    }
    return differ;
}

OrderedMap<std::string, std::string> ModuleBuilder::gate(const stdfs::path& module, const stdfs::path& folder, const std::vector<std::string>& names,
                                                         const decompile::c_text::Module16& m,
                                                         std::vector<std::pair<std::string, std::string>>* not_run,
                                                         std::map<std::string, std::string>* told) const {
    if (not_run != nullptr) not_run->clear();
    const std::map<std::string, std::string> keys = internal::gate_keys(services_, module, names, m);
    OrderedMap<std::string, std::string> differ;
    std::vector<std::string> run;
    // What each function that passed was judged on (how much of the original ran), beside the build: checked.txt.
    std::map<std::string, std::string> passed;
    // (a function build --diverge names is run whatever is kept for it: what is asked for is how it differs, which a kept verdict does not say)
    std::set<std::string> diverge;
    if (const std::optional<std::string> asked = env::get("CB_DIVERGE"))
        for (std::string_view n : text::split(*asked, ',')) diverge.emplace(n);
    for (const std::string& n : names) {
        if (diverge.contains(n)) {
            run.push_back(n);
            continue;
        }
        const std::optional<Bytes> had = services_.cache != nullptr ? services_.cache->get("gate16", keys.at(n)) : std::nullopt;
        if (!had) {
            run.push_back(n);
        } else if (!had->empty() && (*had)[0] == 'D') {
            differ.insert_or_assign(n, std::string(as_text(ByteView(*had).subspan(1))));
        } else if (!had->empty()) {
            passed.insert_or_assign(n, std::string(as_text(ByteView(*had).subspan(1))));
        }
    }
    const auto write_passed = [&] {
        if (told != nullptr) *told = passed;
        if (passed.empty()) return;
        std::string text;
        for (const internal::Checked& c : internal::least_run_first(passed)) text += c.name + "\t" + passed.at(c.name) + "\n";
        fs::write_text(folder / "checked.txt", text);
    };
    if (run.empty() || !services_.gate_check) {
        write_passed();
        return differ;
    }
    const std::vector<GateResult> results = services_.gate_check(module, folder, run);
    // (what --diverge wrote is told with the C that ran: the build puts a stub in the place of a function that stays assembly)
    if (!diverge.empty()) {
        const OrderedMap<std::string, std::string> texts = m.made.texts();
        for (const std::string& n : diverge) {
            const stdfs::path report = folder / "diverge" / (n + ".txt");
            if (texts.contains(n) && stdfs::exists(report)) fs::write_text(report, fs::read_text(report) + "\n--- its C ---\n" + texts.at(n));
        }
    }
    for (const GateResult& r : results) {
        if (r.verdict == GateResult::Verdict::Inconclusive) {   // (no verdict: not kept, and said)
            if (not_run != nullptr) not_run->emplace_back(r.name, r.why);
            continue;
        }
        if (services_.cache != nullptr) {
            const std::string kept = r.verdict == GateResult::Verdict::Divergent ? "D" + r.why : "S" + r.why;
            services_.cache->put("gate16", keys.at(r.name), ByteView(reinterpret_cast<const std::uint8_t*>(kept.data()), kept.size()));
        }
        if (r.verdict == GateResult::Verdict::Divergent) differ.insert_or_assign(r.name, r.why);
        else passed.insert_or_assign(r.name, r.why);
    }
    write_passed();
    return differ;
}

}  // namespace cb::build::module
