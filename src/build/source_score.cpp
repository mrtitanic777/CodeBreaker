// build/source_score.cpp -- a source form against hand-curated C (see source_score.hpp).

#include "build/source_score.hpp"

#include <algorithm>
#include <format>
#include <set>

#include <nlohmann/json.hpp>

#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"

namespace cb::build::source_score {

namespace stdfs = std::filesystem;

namespace {

enum class Better { Lower, Higher, Near };

struct Rule {
    Metric metric;
    Better better;
    Regex pattern;
};

const std::vector<Rule>& ss_rules() {
    static const std::vector<Rule> rules = [] {
        std::vector<Rule> r;
        const auto add = [&](std::string kind, std::string id, std::string what, Better b, std::string_view pattern) {
            r.push_back({{std::move(kind), std::move(id), std::move(what)}, b, Regex(pattern)});
        };
        add("names", "placeholder_functions", "uses of a function by its placeholder (sub_<seg>_<off>, FUN_...)", Better::Lower,
            R"(\b(sub_[0-9]+_[0-9A-Fa-f]{4}|FUN_[0-9a-f]{4}_[0-9a-f]{4})\b)");
        add("names", "placeholder_locals", "uses of a decompiler-named local (iVar1, axStack_1c, unaff_SS, local_8)", Better::Lower,
            R"(\b([a-z]{1,3}Var[0-9]+|[a-z]{0,3}Stack_[0-9a-f]+|local_[0-9a-f]+|unaff_[A-Za-z]+|in_[A-Z]{2,3}|extraout_[A-Za-z]+)\b)");
        add("names", "raw_globals", "globals read or written by address ((int2 *)0x30)", Better::Lower,
            R"(\(\s*[A-Za-z_][\w ]*\*\s*\)\s*(0x[0-9a-fA-F]+|\([^()]*\+\s*0x[0-9a-fA-F]+\))|\bDAT_[0-9a-f]+)");
        add("names", "placeholder_globals", "uses of a global named by its address (g_0030, iRam1050035f)", Better::Lower,
            R"(\b(g_[0-9a-f]{4}|[a-z]{1,2}Ram[0-9a-f]+)\b)");
        add("names", "placeholder_params", "uses of a parameter named a<N> / param_<N>", Better::Lower, R"(\b(a[0-9]+|param_[0-9]+)\b)");
        add("types", "decompiler_types", "the decompiler's own type names (int2, xunknown4, uint1, code)", Better::Lower,
            R"(\b(u?int[1248]|xunknown[1248]|undefined[1248]?|unkbyte[0-9]+|code|code4|code_callee_pops)\b)");
        add("types", "frame_structs", "locals packed in a codebreaker_frame", Better::Lower, R"(\bcodebreaker_frame\b)");
        add("types", "fields_by_offset", "a field read as a byte offset ((uint1 *)p + 0x16)", Better::Lower,
            R"(\(\s*(uint1|char|BYTE)\s*(__far\s*|FAR\s*)?\*\s*\)\s*[\w.]+(\[[0-9a-fx]+\])?\s*\+\s*0x[0-9a-fA-F]+)");
        add("types", "sdk_types", "the SDK's and C's own types (WORD, HFILE, LPSTR, struct, int)", Better::Higher,
            R"(\b(BYTE|WORD|DWORD|UINT|LONG|BOOL|HFILE|HGLOBAL|HANDLE|LPSTR|LPCSTR|LPVOID|OFSTRUCT|char|int|long|unsigned|struct)\b)");
        add("control", "gotos", "goto", Better::Lower, R"(\bgoto\b)");
        add("control", "loops", "while / for / do", Better::Higher, R"(\b(while|for|do)\b)");
        add("control", "returns", "return statements (early returns against the curated shape)", Better::Near, R"(\breturn\b)");
        add("constants", "hex_literals", "numbers written in hex (0x40, 0x18a5)", Better::Lower, R"(\b0x[0-9a-fA-F]{2,}\b)");
        add("constants", "named_constants", "named constants (LZERROR_GLOBALLOC, GMEM_MOVEABLE)", Better::Higher,
            R"(\b(?!MK_FP\b|FP_SEG\b|FP_OFF\b)[A-Z][A-Z0-9]*_[A-Z0-9_]+\b)");
        add("expressions", "casts", "casts", Better::Lower,
            R"(\(\s*(const\s+)?(unsigned\s+)?(u?int[1248]|xunknown[1248]|char|short|long|int|void|WORD|DWORD|BYTE|UINT|LONG|BOOL|HFILE|HGLOBAL|LPSTR|LPCSTR|LPVOID|code\w*|struct\s+\w+)\b[\w\s]*\**\s*\))");
        add("expressions", "word_splitting", "a value taken apart or put together by words (MK_FP, >> 0x10, CONCAT22, SUB42)", Better::Lower,
            R"(\bMK_FP\b|>>\s*0x10\b|<<\s*0x10\b|\bCONCAT[0-9]{2}\b|\bSUB[0-9]{2}\b|\bZEXT[0-9]{2}\b|\bSEXT[0-9]{2}\b)");
        add("expressions", "statements", "statements (;)", Better::Near, R"(;)");
        return r;
    }();
    return rules;
}

// The text without its comments and string literals (each a space), and the number of comments.
std::pair<std::string, int> ss_plain(std::string_view t) {
    std::string out;
    out.reserve(t.size());
    int comments = 0;
    for (std::size_t i = 0; i < t.size();) {
        if (t.compare(i, 2, "/*") == 0) {
            const std::size_t e = t.find("*/", i + 2);
            i = e == std::string_view::npos ? t.size() : e + 2;
            ++comments;
            out += ' ';
        } else if (t.compare(i, 2, "//") == 0) {
            const std::size_t e = t.find('\n', i);
            i = e == std::string_view::npos ? t.size() : e;
            ++comments;
        } else if (t[i] == '"' || t[i] == '\'') {
            const char q = t[i++];
            while (i < t.size() && t[i] != q) i += t[i] == '\\' ? 2 : 1;
            ++i;
            out += q;
            out += q;
        } else {
            out += t[i++];
        }
    }
    return {out, comments};
}

bool ss_ident(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

int ss_segment_of(std::string_view file) {   // s03/x.c -> 3
    if (file.size() > 3 && file[0] == 's' && std::isdigit(static_cast<unsigned char>(file[1])) != 0) {
        const auto n = text::parse_int<int>(file.substr(1, file.find('/') - 1), 10);
        return n.value_or(0);
    }
    return 0;
}

// FUN_1020_0000 -> sub_5_0000 (the segment's selector base 0x1000 + 8 per segment); sub_ names as they are.
std::string ss_address_key(std::string_view name) {
    if (name.starts_with("FUN_") && name.size() == 13) {
        const auto base = text::parse_int<int>(name.substr(4, 4), 16), off = text::parse_int<int>(name.substr(9, 4), 16);
        if (base && off && *base >= 0x1000) return std::format("{}:{:04x}", (*base - 0x1000) / 8 + 1, *off);
    }
    if (name.starts_with("sub_")) {
        const std::size_t u = name.find('_', 4);
        if (u != std::string_view::npos) {
            const auto seg = text::parse_int<int>(name.substr(4, u - 4), 10);
            const auto off = text::parse_int<int>(name.substr(u + 1), 16);
            if (seg && off) return std::format("{}:{:04x}", *seg, *off);
        }
    }
    return {};
}

std::vector<stdfs::path> ss_c_files(const stdfs::path& root) {
    std::vector<stdfs::path> out;
    std::error_code ec;
    for (const auto& e : stdfs::recursive_directory_iterator(root, ec)) {
        if (!e.is_regular_file() || e.path().extension() != ".c") continue;
        const std::string rel = fs::to_text(stdfs::relative(e.path(), root).generic_string());
        if (rel.find('/') != std::string::npos && ss_segment_of(rel) == 0) continue;   // (another module's folder)
        out.push_back(e.path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

const std::vector<Metric>& metrics() {
    static const std::vector<Metric> out = [] {
        std::vector<Metric> m;
        for (const Rule& r : ss_rules()) m.push_back(r.metric);
        return m;
    }();
    return out;
}

std::vector<Function> functions_of(std::string_view c_text, std::string_view file) {
    const auto [plain, ignored] = ss_plain(c_text);
    (void)ignored;
    std::vector<Function> out;
    int depth = 0;
    std::size_t last_end = 0;   // where the text after the previous top-level item starts
    for (std::size_t i = 0; i < plain.size(); ++i) {
        const char c = plain[i];
        if (c == '{') {
            if (depth == 0) {
                // a function's body: the head before it ends with `name(...)` (and old-style declarations)
                const std::string_view head = std::string_view(plain).substr(last_end, i - last_end);
                const std::size_t open = head.find('(');
                std::size_t close = 0;
                std::string name;
                if (open != std::string_view::npos && head.find('=') == std::string_view::npos) {
                    std::size_t e = open;
                    while (e > 0 && std::isspace(static_cast<unsigned char>(head[e - 1])) != 0) --e;
                    std::size_t s = e;
                    while (s > 0 && ss_ident(head[s - 1])) --s;
                    name = std::string(head.substr(s, e - s));
                    close = 1;
                }
                if (!name.empty() && close != 0 && name != "if" && name != "while" && name != "for" && name != "switch") {
                    int d = 0;
                    std::size_t j = i;
                    for (; j < plain.size(); ++j) {
                        if (plain[j] == '{') ++d;
                        if (plain[j] == '}' && --d == 0) break;
                    }
                    Function f;
                    f.name = name;
                    f.file = std::string(file);
                    f.segment = ss_segment_of(file);
                    f.text = plain.substr(last_end, j + 1 - last_end);
                    // the comments of the original text over the same stretch (the plain text keeps every offset but a comment's)
                    f.comments = 0;
                    out.push_back(std::move(f));
                    i = j;
                    last_end = j + 1;
                    continue;
                }
            }
            ++depth;
        } else if (c == '}') {
            if (--depth == 0) last_end = i + 1;
        } else if (c == ';' && depth == 0) {
            // (a declaration ends here -- unless it is an old-style parameter's, between a head `name(a1,a3)` and its body)
            const std::string_view since = std::string_view(plain).substr(last_end, i - last_end);
            const std::size_t close = since.rfind(')');
            const bool old_style = close != std::string_view::npos && since.find('=') == std::string_view::npos &&
                                   std::all_of(since.begin() + static_cast<std::ptrdiff_t>(close) + 1, since.end(), [](char ch) {
                                       return ss_ident(ch) || std::isspace(static_cast<unsigned char>(ch)) != 0 || ch == '*' || ch == ';';
                                   }) &&
                                   since.substr(close + 1).find_first_not_of(" \t\r\n") != std::string_view::npos;
            if (!old_style) last_end = i + 1;
        }
    }
    // comments: counted on the original text between one function's start and the next one's (the plain text and the original differ
    // in length, so the original is cut at each function's head by its name)
    std::size_t from = 0;
    for (std::size_t k = 0; k < out.size(); ++k) {
        const std::size_t head = c_text.find(out[k].name + "(", from);
        const std::size_t next = k + 1 < out.size() ? c_text.find(out[k + 1].name + "(", head == std::string_view::npos ? from : head + 1)
                                                    : c_text.size();
        if (head == std::string_view::npos) continue;
        const std::size_t begin = std::min(from, head);
        out[k].comments = ss_plain(c_text.substr(begin, (next == std::string_view::npos ? c_text.size() : next) - begin)).second;
        from = head + 1;
    }
    return out;
}

Counts count(const Function& f) {
    Counts c;
    for (const Rule& r : ss_rules()) c[r.metric.id] = static_cast<long>(r.pattern.find_all(f.text).size());
    c["comments"] = f.comments;
    return c;
}

Score score(const stdfs::path& curated, const stdfs::path& form) {
    Score s;
    std::vector<Function> cur, gen;
    for (const stdfs::path& p : ss_c_files(curated)) {
        const std::string rel = fs::to_text(stdfs::relative(p, curated).generic_string());
        for (Function& f : functions_of(fs::read_text(p), rel)) cur.push_back(std::move(f));
        ++s.curated_files;
    }
    for (const stdfs::path& p : ss_c_files(form)) {
        const std::string rel = fs::to_text(stdfs::relative(p, form).generic_string());
        if (rel == "data.c") continue;
        for (Function& f : functions_of(fs::read_text(p), rel)) gen.push_back(std::move(f));
        ++s.generated_files;
    }
    // the curated file of each segment, from the manifest: in-segment order pairs what names and addresses do not
    std::map<std::string, int> file_segment;
    if (const stdfs::path m = curated / "DECOMPILE_MANIFEST.json"; stdfs::is_regular_file(m)) {
        const nlohmann::json doc = nlohmann::json::parse(fs::read_text(m), nullptr, false);
        if (doc.is_object() && doc.contains("segments") && doc["segments"].is_object())
            for (const auto& [seg, v] : doc["segments"].items())
                if (v.is_object() && v.contains("file") && v["file"].is_string()) file_segment[v["file"].get<std::string>()] = text::parse_int<int>(seg, 10).value_or(0);
    }
    for (Function& f : cur)
        if (const auto it = file_segment.find(f.file); it != file_segment.end()) f.segment = it->second;
    std::vector<bool> used_c(cur.size()), used_g(gen.size());
    const auto pair_if = [&](auto&& same, const char* how) {
        for (std::size_t i = 0; i < cur.size(); ++i) {
            if (used_c[i]) continue;
            for (std::size_t j = 0; j < gen.size(); ++j) {
                if (used_g[j] || !same(cur[i], gen[j])) continue;
                s.pairs.push_back({cur[i], gen[j], how});
                used_c[i] = used_g[j] = true;
                break;
            }
        }
    };
    pair_if([](const Function& a, const Function& b) { return text::lower(a.name) == text::lower(b.name); }, "name");
    pair_if([](const Function& a, const Function& b) {
        const std::string k = ss_address_key(a.name);
        return !k.empty() && k == ss_address_key(b.name);
    }, "address");
    // in order within a segment: the curated file's functions in their order against the form's in address order
    {
        std::map<int, std::vector<std::size_t>> by_seg_c, by_seg_g;
        for (std::size_t i = 0; i < cur.size(); ++i)
            if (!used_c[i] && cur[i].segment != 0) by_seg_c[cur[i].segment].push_back(i);
        for (std::size_t j = 0; j < gen.size(); ++j)
            if (!used_g[j] && gen[j].segment != 0) by_seg_g[gen[j].segment].push_back(j);
        for (auto& [seg, cs] : by_seg_c) {
            auto& gs = by_seg_g[seg];
            if (cs.size() != gs.size()) continue;   // (counts that differ: no guess)
            std::sort(gs.begin(), gs.end(), [&](std::size_t a, std::size_t b) { return ss_address_key(gen[a].name) < ss_address_key(gen[b].name); });
            for (std::size_t k = 0; k < cs.size(); ++k) {
                s.pairs.push_back({cur[cs[k]], gen[gs[k]], "order"});
                used_c[cs[k]] = used_g[gs[k]] = true;
            }
        }
    }
    for (std::size_t i = 0; i < cur.size(); ++i)
        if (!used_c[i]) s.unpaired_curated.push_back(cur[i].name);
    for (std::size_t j = 0; j < gen.size(); ++j)
        if (!used_g[j]) s.unpaired_generated.push_back(gen[j].name);
    for (const Pair& p : s.pairs) {
        for (const auto& [k, v] : count(p.curated)) s.curated[k] += v;
        for (const auto& [k, v] : count(p.generated)) s.generated[k] += v;
    }
    for (const Rule& r : ss_rules()) {
        const long c = s.curated[r.metric.id], g = s.generated[r.metric.id];
        const long gap = r.better == Better::Lower ? std::max(0L, g - c) : r.better == Better::Higher ? std::max(0L, c - g) : std::labs(g - c);
        s.gap[r.metric.kind] += gap;
    }
    s.gap["comments"] = std::max(0L, s.curated["comments"] - s.generated["comments"]);
    s.gap["files"] = std::labs(static_cast<long>(s.generated_files) - s.curated_files);
    return s;
}

std::string report(const Score& s, std::string_view title) {
    std::string out = std::format("### {}\n\n{} functions paired ({} by name, {} by address, {} by order in their segment); curated not paired: {}; "
                                  "generated not paired: {}.\n\n",
                                  title, s.pairs.size(), std::count_if(s.pairs.begin(), s.pairs.end(), [](const Pair& p) { return p.how == "name"; }),
                                  std::count_if(s.pairs.begin(), s.pairs.end(), [](const Pair& p) { return p.how == "address"; }),
                                  std::count_if(s.pairs.begin(), s.pairs.end(), [](const Pair& p) { return p.how == "order"; }),
                                  s.unpaired_curated.empty() ? "none" : text::join(s.unpaired_curated, ", "),
                                  s.unpaired_generated.empty() ? "none" : text::join(s.unpaired_generated, ", "));
    out += "| kind | gap |\n|---|---:|\n";
    for (const char* k : {"names", "types", "control", "constants", "expressions", "comments", "files"})
        out += std::format("| {} | {} |\n", k, s.gap.contains(k) ? s.gap.at(k) : 0);
    std::string kind;
    for (const Rule& r : ss_rules()) {
        if (r.metric.kind != kind) {
            kind = r.metric.kind;
            out += std::format("\n**{}**\n\n| metric | curated | generated |\n|---|---:|---:|\n", kind);
        }
        out += std::format("| {} | {} | {} |\n", r.metric.what, s.curated.contains(r.metric.id) ? s.curated.at(r.metric.id) : 0,
                           s.generated.contains(r.metric.id) ? s.generated.at(r.metric.id) : 0);
    }
    out += std::format("\n**comments and files**\n\n| metric | curated | generated |\n|---|---:|---:|\n| comments | {} | {} |\n| C files | {} | {} |\n",
                       s.curated.contains("comments") ? s.curated.at("comments") : 0, s.generated.contains("comments") ? s.generated.at("comments") : 0,
                       s.curated_files, s.generated_files);
    return out;
}

cli::Command command() {
    return cli::Command{
        "source-score",
        "score a module's source form against hand-curated C of the same module, by kind of gap",
        {cli::Positional{"curated", "the folder of curated C (with its DECOMPILE_MANIFEST.json)", true, false},
         cli::Positional{"form", "the source form (`build <module>` writes <build folder>/source)", true, false},
         cli::Option{"--pairs", "", "also list every pair and its counts", cli::Arg::Flag}},
        [](const cli::Args& args) {
            const stdfs::path curated = fs::from_text(args.value("curated").value_or("")), form = fs::from_text(args.value("form").value_or(""));
            for (const stdfs::path& folder : {curated, form})
                if (std::error_code ec; !stdfs::is_directory(folder, ec)) throw UsageError(std::format("no folder '{}'", fs::to_text(folder)));
            const Score s = score(curated, form);
            cb::out("{}", report(s, fs::to_text(curated.filename())));
            if (args.flag("pairs")) {
                for (const Pair& p : s.pairs) {
                    const Counts c = count(p.curated), g = count(p.generated);
                    std::string line = std::format("{} ~ {} ({}):", p.curated.name, p.generated.name, p.how);
                    for (const Metric& m : metrics())
                        if (c.at(m.id) != g.at(m.id)) line += std::format(" {} {}/{}", m.id, c.at(m.id), g.at(m.id));
                    cb::out("{}\n", line);
                }
            }
            return s.pairs.empty() ? 1 : 0;
        },
        {},
        "Build",
        ""};
}

}  // namespace cb::build::source_score
