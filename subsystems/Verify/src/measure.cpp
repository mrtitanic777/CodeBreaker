// verify/measure.cpp -- see measure.hpp.

#include "verify/measure.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <regex>

#include "core/error.hpp"
#include "core/log.hpp"
#include "core/ordered_map.hpp"
#include "core/text.hpp"

namespace cb::verify::measure {

namespace {

// Counts by key, kept in the order first seen so that equal counts list the first seen first.
class Tally {
public:
    void add(const std::string& key) { ++counts_[key]; }
    std::vector<Cause> most_common(std::size_t limit = static_cast<std::size_t>(-1)) const {
        std::vector<Cause> out;
        for (const auto& [reason, count] : counts_)
            out.push_back({reason, count});
        std::stable_sort(out.begin(), out.end(), [](const Cause& a, const Cause& b) { return a.count > b.count; });
        if (out.size() > limit)
            out.resize(limit);
        return out;
    }

private:
    OrderedMap<std::string, std::size_t> counts_;
};

// The first `n` bytes of text, not ending inside a UTF-8 sequence.
std::string_view prefix_bytes(std::string_view s, std::size_t n) {
    if (s.size() <= n)
        return s;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80)
        --n;
    return s.substr(0, n);
}

} // namespace

Summary summarise(std::span<const Row> rows) {
    Tally why, bad;
    for (const Row& r : rows) {
        if (r.verdict == store::Verdict::Divergent)
            why.add(r.reason.empty() ? "(no reason given)" : r.reason);
        if (r.verdict == store::Verdict::NoCompile)
            bad.add(std::string(prefix_bytes(r.reason, kCauseKeyLength)));
    }
    return {why.most_common(), bad.most_common(kCompileCausesShown)};
}

std::string render(const Summary& summary) {
    std::string out;
    if (!summary.unverified.empty()) {
        std::vector<std::string> parts;
        for (const Cause& c : summary.unverified)
            parts.push_back(std::format("{} {}", c.reason, c.count));
        out += "unverified by cause: " + text::join(parts, ", ") + "\n";
    }
    if (!summary.no_compile.empty()) {
        std::vector<std::string> parts;
        for (const Cause& c : summary.no_compile)
            parts.push_back(std::format("{} ({})", c.reason, c.count));
        out += "does not compile: " + text::join(parts, "; ") + "\n";
    }
    return out;
}

std::string fold_detail(std::string_view detail) {
    static const std::regex names(R"(\b(sub|func|FUN|LAB|DAT)_(?:0x)?[0-9A-Fa-f]+\b)");
    static const std::regex numbers(R"(\b(?:0x[0-9A-Fa-f]+|[0-9A-Fa-f]*[0-9][0-9A-Fa-f]*)\b)");
    std::string out = std::regex_replace(std::string(detail), names, "$1_N");
    out = std::regex_replace(out, numbers, "N");
    return std::string(prefix_bytes(text::trim(out), 160));
}

std::string render_why(std::span<const Row> rows, std::size_t per_cause) {
    OrderedMap<std::string, Tally> by_cause;
    OrderedMap<std::string, std::size_t> totals;
    std::map<std::string, std::string> example;   // folded detail -> the first function met with it
    for (const Row& r : rows) {
        if (r.verdict != store::Verdict::Divergent) continue;
        const std::string cause = r.reason.empty() ? "(no reason given)" : r.reason;
        ++totals[cause];
        const std::string key = r.detail.empty() ? "(no detail recorded)" : fold_detail(r.detail);
        by_cause[cause].add(key);
        if (!r.name.empty()) example.try_emplace(cause + "\n" + key, r.name);
    }
    std::vector<std::pair<std::string, std::size_t>> order(totals.begin(), totals.end());
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::string out;
    for (const auto& [cause, count] : order) {
        out += std::format("{} {}:\n", cause, count);
        for (const Cause& c : by_cause.at(cause).most_common(per_cause)) {
            const auto e = example.find(cause + "\n" + c.reason);
            out += std::format("  {:>5}  {}{}\n", c.count, c.reason, e == example.end() ? "" : "  (e.g. " + e->second + ")");
        }
    }
    return out;
}

std::string render_weak(std::span<const Row> rows) {
    std::map<store::WeakLimit, std::pair<std::size_t, std::size_t>> by_limit;   // (how many it limits, and how many nothing else does)
    std::map<store::WeakLimit, std::string> example;
    std::size_t weak = 0;
    for (const Row& r : rows) {
        if ((r.verdict != store::Verdict::Equivalent && r.verdict != store::Verdict::Consistent) || r.limits.empty()) continue;
        ++weak;
        for (const store::WeakLimit l : r.limits) {
            auto& [all, alone] = by_limit[l];
            ++all;
            if (r.limits.size() != 1) continue;
            ++alone;
            if (!r.name.empty()) example.try_emplace(l, r.name);
        }
    }
    if (weak == 0) return {};
    std::vector<std::pair<store::WeakLimit, std::pair<std::size_t, std::size_t>>> order(by_limit.begin(), by_limit.end());
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second.first > b.second.first; });
    std::string out = std::format("weak {}:\n", weak);
    for (const auto& [limit, n] : order) {
        const auto e = example.find(limit);
        out += std::format("  {:>5}  {}: {}; alone in {}{}\n", n.first, store::word(limit), store::explanation(limit), n.second, e == example.end() ? "" : "  (e.g. " + e->second + ")");
    }
    return out;
}

std::string render_each(std::span<const Row> rows) {
    std::string out;
    for (const Row& r : rows) {
        const bool passed = r.verdict == store::Verdict::Equivalent || r.verdict == store::Verdict::Consistent;
        std::vector<std::string> why;
        if (passed)
            for (const store::WeakLimit l : r.limits) why.emplace_back(store::word(l));
        else if (!r.reason.empty()) why.push_back(r.reason);
        if (!r.detail.empty()) why.push_back(r.detail);
        out += std::format("{}\t{}\t{}\n", r.name.empty() ? "-" : r.name, r.verdict ? store::word(*r.verdict) : std::string_view("not judged"), text::join(why, "\t"));
    }
    return out;
}

int run(const Services& services, std::string_view module, Engine engine, bool why, bool each) {
    std::optional<std::filesystem::path> path = services.find_module(module);
    if (!path)
        throw NotFoundError(std::filesystem::path(module), 2, "no such module in the corpus");
    const std::vector<Row> rows = services.judge(*path, engine);
    out_text(render(summarise(rows)));
    if (why) out_text(render_why(rows) + render_weak(rows));
    if (each) out_text(render_each(rows));
    return kExitOk;
}

cli::Command command(Services services) {
    return cli::Command{
        "measure",
        "reconstruct and judge one module; writes nothing to the tree",
        {cli::Positional{"module", "a corpus name, or a folder (a Java program)"},
         cli::Option{"--no-engine", "", "run the old direct path instead of the engine", cli::Arg::Flag},
         cli::Option{"--engine", "", "run the engine (the default; kept for scripts)", cli::Arg::Flag},
         cli::Option{"--why", "", "also list, under each cause, the commonest first differences, and what kept the others from being proven", cli::Arg::Flag},
         cli::Option{"--each", "", "also list every function: its verdict, why, and what differed first", cli::Arg::Flag}},
        [services = std::move(services)](const cli::Args& args) {
            Engine engine = Engine::Default;
            if (args.flag("engine"))
                engine = Engine::On;
            if (args.flag("no-engine"))
                engine = Engine::Off; // (given with --engine, the old path wins)
            return run(services, args.required("module"), engine, args.flag("why"), args.flag("each"));
        },
        {},
        "",
        "Reconstructs and judges the module, then prints why functions are unverified and what did not compile. Only "
        "what changed since the last measure is made again. This is the number to watch while changing the decompiler "
        "or the verifier."};
}

} // namespace cb::verify::measure
