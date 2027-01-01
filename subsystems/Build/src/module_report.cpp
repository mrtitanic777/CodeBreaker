// build/module_report.cpp -- what a build found out, as text.

#include <algorithm>
#include <format>
#include <iterator>

#include "build/module_internal.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::build::module {

Built::Built(std::filesystem::path original_, std::optional<std::string> kind_of)
    : original(std::move(original_)), name(text::lower(original.filename().string())), kind(std::move(kind_of)) {}

namespace {

std::string first_of(const std::vector<std::string>& names, std::size_t n) {
    std::vector<std::string> head(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(std::min(n, names.size())));
    return text::join(head, ", ") + (names.size() > n ? " ..." : "");
}

// Where the functions' code comes from: a compiler, or the original. A function has one reason to be the original's instructions, the first that was found;
// that its C was refused is told of the others too.
std::string origins_of_code(const Built& b) {
    std::size_t refused = 0, not_right = 0, refused_as_well = 0;
    for (const auto& [name, why] : b.assembled) {
        const bool is_refused = b.refused.contains(name), is_judged = why.starts_with(Services::kNotSeenRight) || why.starts_with(Services::kTooLittleRan);
        // (the judge says of C that is refused that it is not seen to be right)
        if (is_refused && (is_judged || why.ends_with(b.refused.at(name)))) ++refused;
        else if (is_judged || (b.gated.contains(name) && !internal::is_without_room(b.gated.at(name)))) ++not_right;
        else if (is_refused) ++refused_as_well;
    }
    const std::size_t kept = b.assembled.size() + b.rejected.size();
    std::string out = std::format("  from C      {} of {} functions; the original's instructions: {} because the compiler refused their C, {} because their C was not seen to be right, {} for other reasons",
                                  b.with_text - std::min(b.with_text, kept), b.with_text, refused, not_right, b.assembled.size() - refused - not_right);
    if (refused_as_well != 0) out += std::format(" (the compiler refused the C of {} of these as well)", refused_as_well);
    return out;
}

// What the compiler had against each function whose C it refused and that has the original's instructions, a line each.
std::vector<std::string> refusals_of(const Built& b) {
    constexpr std::size_t kNamed = 40, kLongest = 160;
    std::vector<std::string> out;
    std::size_t more = 0;
    for (const auto& [name, why] : b.refused) {
        if (!b.assembled.contains(name)) continue;
        if (out.size() == kNamed) ++more;
        else out.push_back(std::format("              the compiler refused {}: {}", name, why.substr(0, kLongest)));
    }
    if (more != 0) out.push_back(std::format("              and {} more", more));
    return out;
}

// What the image lacks although it was linked, or the check of it, a line for each: a build without its data is no success, whatever its size and exports are.
std::vector<std::string> lacks_of(const Built& b) {
    std::vector<std::string> out;
    if (!b.data_error.empty()) out.push_back(std::string(b.is_data_misplaced ? "  ITS DATA IS NOT IN ITS PLACE: " : "  WITHOUT ITS DATA: ") + b.data_error);
    if (b.resources && !b.resources->error.empty()) out.push_back("  WITHOUT ITS RESOURCES: " + b.resources->error);
    for (const std::string& piece : b.left_out) out.push_back("  WITHOUT " + piece);
    std::vector<std::string> functions(b.absent.begin(), b.absent.end());
    for (const auto& [name, why] : b.rejected) functions.push_back(name);
    if (!functions.empty()) out.push_back(std::format("  WITHOUT {} OF ITS FUNCTIONS (stand-ins do nothing in their place): {}", functions.size(), first_of(functions, 6)));
    if (!b.checked_without.empty()) out.push_back("  CHECKED WITHOUT " + b.checked_without + ": functions may be kept as C that the full check refuses");
    return out;
}

}  // namespace

std::string Built::report() const {
    if (carried_report) return *carried_report;
    if (!linked()) return std::format("{}: NOT BUILT: {}", name, error);
    const std::uint64_t size = fs::file_size(*image), was = fs::file_size(original);
    std::vector<std::string> out;
    out.push_back(std::format("{}: linked, {} bytes (the original is {}: {:.0f}%)", name, size, was,
                              100.0 * static_cast<double>(size) / static_cast<double>(std::max<std::uint64_t>(1, was))));
    out.push_back(std::format("  functions   {} in the module, {} with reconstructed C, {} compiled, {} rejected by the compiler (stand-ins)", functions,
                              with_text, with_text - rejected.size(), rejected.size()));
    out.push_back(std::format("              {} called but not reconstructed (stand-ins), {} left unresolved", absent.size(), undefined.size()));
    if (!no_functions.empty())
        out.push_back(std::format("              {} left out, slots of the import address table and no functions: {}", no_functions.size(), first_of(no_functions, 6)));
    if (kind == "pe" && !assembled.empty())
        out.push_back(std::format("              {} linked as the module's own instructions{}", assembled.size(),
                                  assembled_cleanups == 0 ? std::string()
                                                          : std::format(", {} of them the compiler's own pieces that clean up after a C++ exception", assembled_cleanups)));
    out.push_back(origins_of_code(*this));
    std::ranges::move(refusals_of(*this), std::back_inserter(out));
    std::ranges::move(lacks_of(*this), std::back_inserter(out));
    if (!undefined.empty()) out.push_back("  undefined   " + text::join(undefined, ", ") + ": in none of the objects, and 0 in the image");
    if (!data_error.empty()) {
        out.push_back("  data        NOT CARRIED: " + data_error);
    } else if (data) {
        out.push_back(std::format("  data        {} bytes as C, {} pointers written as pointers, {} left as numbers, {} addresses used by the code not placed",
                                  data->size, data->pointers, data->unresolved.size(), lost_addresses));
    }
    if (!moved_numbers.empty())
        out.push_back(std::format("  WITHOUT THE NEW PLACE OF THE FUNCTION IN {} FAR ADDRESSES KEPT AS NUMBERS: {}", moved_numbers.size(), first_of(moved_numbers, 12)));
    if (!code_data.empty()) {
        std::vector<std::string> parts;
        for (const CodeDataSegment& s : code_data) parts.push_back(std::format("{} (for {})", s.segment, first_of(s.readers, 4)));
        out.push_back("  code data   the original's bytes the C reads through CS, in its segment: " + text::join(parts, ", "));
    }
    if (near_across != 0) {
        out.push_back(std::format("  near calls  {} reach what they name only across the end of their segment's 64K, {} of them from C or to it: right on a processor, wrong in QEMU without "
                                  "a hypervisor{}", near_across, near_across_with_c, near_across_with_c != 0 ? " (CB_NEAR_WRAPS=1 keeps such C out)" : ""));
    }
    if (!disputes.empty()) {
        std::vector<std::string> parts;
        for (std::size_t i = 0; i < std::min<std::size_t>(12, disputes.size()); ++i) parts.push_back(std::format("{} (callers: {})", disputes[i].function, disputes[i].who));
        out.push_back(std::format("  conventions {} functions whose callers contradict how they are described (who removes the arguments): {}", disputes.size(),
                                  text::join(parts, ", ")));
    }
    if (contract_error && !contract_error->empty()) out.push_back("  contracts   NOT CHECKED: " + *contract_error);
    if (gate_error && !gate_error->empty()) out.push_back("  gate        NOT CHECKED for " + *gate_error);
    if (!gated.empty()) {
        std::vector<std::pair<std::string, std::string>> items(gated.begin(), gated.end());
        std::sort(items.begin(), items.end());
        // (one whose C could not be judged is no C either, but nobody saw it differ)
        const auto roomless = std::stable_partition(items.begin(), items.end(), [](const auto& item) { return !internal::is_without_room(item.second); });
        const auto unjudged = std::stable_partition(items.begin(), roomless, [](const auto& item) { return !item.second.starts_with(internal::kNotJudged); });
        const auto told = [&](auto from, auto to, std::string_view what) {
            if (from == to) return;
            std::string lines;
            for (auto i = from; i != to; ++i) lines += std::format("\n              {}: {}", i->first, i->second.substr(0, 140));
            out.push_back(std::format("{} (rebuilt from their instructions){}", what, lines));
        };
        told(items.begin(), unjudged, std::format("  gated       {} functions' C differs from the original", unjudged - items.begin()));
        told(unjudged, roomless, std::format("  not judged  {} functions' C could not be judged", roomless - unjudged));
        told(roomless, items.end(), std::format("  no place    {} functions' C has no place in its segment", items.end() - roomless));
    }
    if (!checked.empty()) {
        // (a function that agrees on what was run may still be wrong in what was not: counted apart, the least run named first)
        std::vector<internal::Checked> part = internal::least_run_first(checked);
        std::erase_if(part, [](const internal::Checked& c) { return c.whole(); });
        const auto under_half = std::count_if(part.begin(), part.end(), [](const internal::Checked& c) { return c.share() < 0.5; });
        const auto unknown = std::count_if(part.begin(), part.end(), [](const internal::Checked& c) { return c.arguments_unknown; });
        out.push_back(std::format("  checked     {} functions' C did what the original does: {} with every instruction of the original run", checked.size(), checked.size() - part.size()));
        if (unknown != 0) out.push_back(std::format("              {} call through a pointer with arguments that could not be compared (\"arguments not known\" in checked.txt): not wholly checked either", unknown));
        if (!part.empty()) {
            constexpr std::size_t kNamed = 60, kOnLine = 6;
            std::string lines;
            for (std::size_t i = 0; i < std::min(kNamed, part.size()); ++i)
                lines += std::format("{}{} {}%", i % kOnLine == 0 ? "\n              " : ", ", part[i].name, static_cast<int>(100 * part[i].share()));
            if (part.size() > kNamed) lines += std::format("\n              and {} more: checked.txt in the build's folder", part.size() - kNamed);
            out.push_back(std::format("              {} NOT WHOLLY CHECKED: part of the original was never run or compared ({} of them less than half of it run){}", part.size(), under_half, lines));
        }
    }
    std::ranges::move(calls_compared::report_lines(calls), std::back_inserter(out));
    if (!assembly_refused.empty()) {
        // (a function asked to be its instructions that stays C: why, once per reason -- a frame refused takes its whole segment with it)
        std::vector<std::pair<std::string, std::vector<std::string>>> reasons;
        for (const auto& [fn, why] : assembly_refused) {
            auto r = std::find_if(reasons.begin(), reasons.end(), [&](const auto& p) { return p.first == why; });
            if (r == reasons.end()) {
                reasons.push_back({why, {}});
                r = std::prev(reasons.end());
            }
            r->second.push_back(fn);
        }
        std::string lines;
        for (std::size_t i = 0; i < std::min<std::size_t>(8, reasons.size()); ++i)
            lines += std::format("\n              {}: {}", first_of(reasons[i].second, 4), reasons[i].first.substr(0, 200));
        out.push_back(std::format("  assembly    {} functions could not be rebuilt from their instructions (kept as C that is NOT TRUSTED){}", assembly_refused.size(), lines));
    }
    if (!hidden.empty()) {
        std::vector<std::string> parts;
        for (std::size_t i = 0; i < std::min<std::size_t>(16, hidden.size()); ++i) parts.push_back(std::format("{}:{:04X}", hidden[i].seg, hidden[i].off));
        out.push_back(std::format("  HIDDEN      {} functions begin inside another (an entry sequence after its end) and are not described: {}", hidden.size(),
                                  text::join(parts, " ")));
    }
    out.push_back("  entry       " + entry);
    out.push_back(std::string("  format      ") + (format_same ? "same as the original" : "DIFFERENT from the original"));
    {
        std::string missing;
        for (std::size_t i = 0; i < std::min<std::size_t>(12, exports_missing.size()); ++i) {
            const definitions::MissingExport& m = exports_missing[i];
            missing += std::format("\n              missing: {} @{} -- {}", m.what.has_name() ? *m.what.name : std::string("(no name)"), m.what.ordinal, m.why);
        }
        out.push_back(std::format("  exports     {} of {} with the original's ordinal and name ({} of them point at stand-ins){}", exports_same, exports_total,
                                  exports_on_stand_ins, missing));
    }
    {
        std::string all = "all are the original's";
        if (!imports_extra.empty()) {
            std::vector<std::string> parts;
            for (std::size_t i = 0; i < std::min<std::size_t>(8, imports_extra.size()); ++i) parts.push_back(imports_extra[i].module + "." + imports_extra[i].text());
            all = "NOT in the original: " + text::join(parts, ", ");
        }
        out.push_back(std::format("  imports     {} (the original has {}); {}", imports_built, imports_original, all));
    }
    out.push_back("  resources   " + (!resources_line.empty() ? resources_line : std::string("the original has none")));
    if (!ran.empty()) {
        const auto returned = std::count_if(ran.begin(), ran.end(), [](const RanExport& r) { return r.rebuilt == "ret"; });
        const auto same_end = std::count_if(ran.begin(), ran.end(), [](const RanExport& r) { return r.same; });
        std::string lines;
        int named = 0;
        const auto result = [](const std::optional<std::int64_t>& v) { return v ? std::format("{:X}", *v) : std::string("none"); };
        for (const RanExport& r : ran)
            if (!r.same && named++ < 8)
                lines += r.rebuilt == r.original ? std::format("\n              {}: gives {}, the original {}", r.name, result(r.result), result(r.original_result))
                                                 : std::format("\n              {}: ends with {}, the original with {}", r.name, r.rebuilt, r.original);
        out.push_back(std::format("  runs        {} exported functions called with zero arguments: {} returned, {} did what the original does (same end, same result){}",
                                  ran.size(), returned, same_end, lines));
    }
    if (source_form) {
        std::string line = std::format("  source      {}: {} imports, {} functions, {} globals, {} parameters and {} locals named", fs::to_text(*source_form),
                                       source_renamed_imports, source_renamed_functions, source_renamed_globals, source_named_parameters, source_named_locals);
        if (source_typed_variables > 0) line += std::format("; {} variables typed by the SDK", source_typed_variables);
        if (source_structured_locals > 0) line += std::format("; {} locals declared as the SDK's structures", source_structured_locals);
        if (source_sdk_imports > 0) line += std::format("; {} imports declared by the SDK", source_sdk_imports);
        if (!source_missing.empty()) line += std::format("; {} objects NOT in it (their making was not noted: {})", source_missing.size(), first_of(source_missing, 4));
        if (source_check) line += source_check->empty() ? "; its source form makes the same image" : "; its source form: " + *source_check;
        out.push_back(line);
    }
    return text::join(out, "\n");
}

}  // namespace cb::build::module
