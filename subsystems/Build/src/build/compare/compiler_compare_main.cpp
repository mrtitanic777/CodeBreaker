// cb_compiler_compare <folder> [--list]                             our compiler's code beside the recorded code of Microsoft's (compiler_compare.hpp)
// cb_compiler_compare <folder> --agree                              agreed.txt there: the functions that are the same, which the tests hold it to
// cb_compiler_compare <folder> --record <Visual C++ 1.52c's folder> [--switches "/AM /G2s /Ox"]     that record made
// cb_compiler_compare --run <first seed> <how many> [--switches "/AM /G2s /Ox"] [--keep <folder>] [--judge <Visual C++ 1.52c's folder>]   random programs run (compiler_run.hpp): those our own code generator does another thing with
// ... --run <seed> 1 --judge <folder> --reduce [--keep <file>]      that program with the lines left out that its fault does not need (the file: what is left so far)
// cb_compiler_compare --programs <folder> [--judge <Visual C++ 1.52c's folder>]   the programs there run, and their results beside those of Microsoft's (recorded anew with --judge)
// ... --32 vc20                                                     32-bit code, beside the record NAME.vc20.expected of Visual C++ 2.0's (vc40: 4.0's)
// cb_compiler_compare --32 vc20 --run <first seed> <how many> [--level 0 to 9] [--switches "/O1"] [--keep <folder>] [--judge <Visual C++ 2.0's folder>]   the same for 32-bit code (compiler_run_32.hpp)
//
// ... --run <first seed> <how many> --kind inline|chains|huge|records|conventions|bitfields|wide|floats|switches|alloca|unreachable|all [--front] [--judge <folder>]
//     programs whose results are known without another compiler (random_kinds.hpp), 16 bits or 32; the judge's beside them
// ... --run <first seed> <how many> --alone [--pc <cl.exe>]          no other compiler: ours beside ours without optimization, and with --32 beside what this PC's own compiler for 32 bits makes
//
// --source <file> with --run: that C in place of the C of the first seed, whose functions and calls stay (to make a fault smaller by hand).
//
// --whole with --32 and --run: our code of every function by the generator that takes them all, in place of the optimizing one.
//
// --front: our compiler with its own front end (build/front) in place of Open Watcom's.
//
// --jobs <how many>: compiles or programs at once (4).
//
// --list prints every function: file, switches, name, "same" / "differs" / "refused", Microsoft's code, ours (or why there is none), tabs between.
#include <algorithm>
#include <array>
#include <optional>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <string_view>
#include <vector>

#include "build/compare/compiler_compare.hpp"
#include "build/compare/compiler_run.hpp"
#include "build/compare/compiler_run_32.hpp"
#include "build/compare/random_kinds.hpp"
#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/text.hpp"
#include "toolchain/microsoft_switches.hpp"

namespace {

namespace compare = cb::build::compare;

int run_random(std::uint32_t first, std::uint32_t count, const std::string& switches, const std::string& keep, const std::string& judge, const cb::build::compare::Level* level, const std::string& source, std::size_t jobs, bool whole, compare::MadeBy ours, bool alone, const std::string& pc) {
    std::vector<compare::Verdict> said(count);
    cb::parallel::ThreadPool pool(jobs);
    cb::parallel::parallel_for(pool, count, [&](std::size_t i) {
        const std::uint32_t seed = first + static_cast<std::uint32_t>(i);
        const std::filesystem::path kept = keep.empty() ? std::filesystem::path() : cb::fs::from_text(keep) / std::to_string(seed);
        const std::filesystem::path microsoft = judge.empty() ? std::filesystem::path() : cb::fs::from_text(judge);
        try {
            compare::RandomFunctions wide;
            if (level != nullptr) wide = compare::random_functions(seed, *level);
            wide.all_to_one_generator = whole;
            if (i == 0 && !source.empty()) wide.source = cb::fs::read_text(cb::fs::from_text(source));
            if (alone) {
                said[i] = level == nullptr ? compare::difference_alone(compare::random_program(seed, cb::toolchain::has_own_stack_segment(switches)), switches, kept, ours)
                                           : compare::difference_alone_32(wide, switches, pc.empty() ? std::filesystem::path() : cb::fs::from_text(pc), kept, ours);
                return;
            }
            said[i] = level == nullptr ? compare::difference(compare::random_program(seed, cb::toolchain::has_own_stack_segment(switches)), switches, kept, microsoft, ours)
                                       : compare::difference_32(wide, switches, judge.empty() ? compare::MadeBy::OpenWatcom : compare::MadeBy::Microsoft, kept, microsoft, ours);
        } catch (const std::exception& e) {
            said[i].differs = std::string(e.what()) + "\n";
        }
    });
    std::size_t wrong = 0, not_judged = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (said[i].differs.empty() && said[i].not_judged.empty()) continue;
        ++(said[i].differs.empty() ? not_judged : wrong);
        std::printf("== %u\n%s%s", first + i, said[i].differs.c_str(), said[i].not_judged.c_str());
    }
    std::printf("%zu of %u programs differ, %zu not judged\n", wrong, count, not_judged);
    return wrong == 0 ? 0 : 1;
}

// The switches with /Od for whatever they say of optimization.
std::string without_optimization(std::string_view switches) {
    std::string out;
    for (const std::string_view word : cb::text::split_ws(switches))
        if (!word.starts_with("/O")) out += std::string(word) + " ";
    return out + "/Od";
}

// The programs of a kind: ours beside what each is worked out to give, and with `judge` Microsoft's beside that too.
int run_kind(std::uint32_t first, std::uint32_t count, compare::Kind kind, const std::string& switches, const std::string& keep, const std::string& judge, const std::string& source, std::size_t jobs, int word, bool whole, compare::MadeBy ours) {
    struct Said {
        std::string ours, theirs, unoptimized;
    };
    std::vector<Said> said(count);
    cb::parallel::ThreadPool pool(jobs);
    cb::parallel::parallel_for(pool, count, [&](std::size_t i) {
        const std::uint32_t seed = first + static_cast<std::uint32_t>(i);
        const auto run = [&](compare::KindProgram& program, compare::MadeBy maker, const char* name, const std::string& with) -> std::string {
            const cb::fs::ScopedTempDir made("cbkind");
            const std::filesystem::path folder = keep.empty() ? made.path() : cb::fs::from_text(keep) / std::to_string(seed) / name;
            std::filesystem::create_directories(folder);
            try {
                return compare::wrong_in(program, word, with, maker, folder, judge.empty() ? std::filesystem::path() : cb::fs::from_text(judge), whole);
            } catch (const std::exception& e) {
                return std::string(e.what()) + "\n";
            }
        };
        compare::KindProgram program = compare::random_kind(seed, kind, word, word == 2 && cb::toolchain::has_own_stack_segment(switches),
                                                               word == 2 && ours == compare::MadeBy::OwnFront && judge.empty());
        if (i == 0 && !source.empty()) program.source = cb::fs::read_text(cb::fs::from_text(source));
        said[i].ours = run(program, ours, "own", switches);
        if (judge.empty()) return;
        said[i].theirs = run(program, compare::MadeBy::Microsoft, "microsoft", switches);
        // (is its optimizer wrong, or what the program is said to give?)
        if (!said[i].theirs.empty()) said[i].unoptimized = run(program, compare::MadeBy::Microsoft, "unoptimized", without_optimization(switches));
    });
    std::size_t wrong = 0, theirs = 0, unoptimized = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        wrong += said[i].ours.empty() ? 0 : 1;
        theirs += said[i].theirs.empty() ? 0 : 1;
        unoptimized += said[i].unoptimized.empty() ? 0 : 1;
        if (!said[i].ours.empty()) std::printf("== %u ours\n%s", first + i, said[i].ours.c_str());
        if (!said[i].theirs.empty()) std::printf("== %u Microsoft's\n%s", first + i, said[i].theirs.c_str());
        if (!said[i].unoptimized.empty()) std::printf("== %u Microsoft's without optimization\n%s", first + i, said[i].unoptimized.c_str());
    }
    std::printf("%zu of %u programs are wrong", wrong, count);
    if (!judge.empty()) std::printf(", %zu of Microsoft's (%zu without optimization, too)", theirs, unoptimized);
    std::printf("\n");
    return wrong == 0 ? 0 : 1;
}

// The program without the lines its fault does not need. A shorter one is taken only while Microsoft's compiler and Open Watcom's agree on what it does
// and ours does not: what C leaves open would set those two apart as well. Where they do not agree from the start, Microsoft's alone says what is right.
int reduce(std::uint32_t seed, const std::string& switches, const std::string& keep, const std::string& judge) {
    namespace compare = cb::build::compare;
    constexpr std::size_t kMost = compare::kMostInstructions / 2;
    compare::RandomProgram program = compare::random_program(seed, cb::toolchain::has_own_stack_segment(switches));
    bool both = true;
    const auto is_wrong = [&](const std::vector<std::string>& lines) {
        compare::RandomProgram shorter = program;
        shorter.source.clear();
        for (const std::string& line : lines) shorter.source += line + "\n";
        const auto run = [&](compare::MadeBy maker) {
            return compare::run_program(shorter, switches, maker, cb::fs::ScopedTempDir("cbreduce").path(), cb::fs::from_text(judge), kMost);
        };
        const compare::RunResult own = run(compare::MadeBy::Own);
        if (!own.failed.empty()) return false;
        const compare::RunResult watcom = both ? run(compare::MadeBy::OpenWatcom) : compare::RunResult{};
        if (both && (!watcom.failed.empty() || watcom.results == own.results)) return false;
        const compare::RunResult microsoft = run(compare::MadeBy::Microsoft);
        return microsoft.failed.empty() && microsoft.results != own.results && (!both || microsoft.results == watcom.results);
    };
    std::vector<std::string> lines;
    for (std::size_t at = 0; at < program.source.size();) {
        const std::size_t end = std::min(program.source.find('\n', at), program.source.size());
        lines.push_back(program.source.substr(at, end - at));
        at = end + 1;
    }
    if (!is_wrong(lines)) {
        both = false;
        if (!is_wrong(lines)) {
            std::printf("nothing to reduce: ours is right, or one of them does not end\n");
            return 1;
        }
        std::printf("/* Open Watcom's compiler does not agree with Microsoft's */\n");
    }
    const auto depth = [](std::string_view line) { return std::ranges::count(line, '{') - std::ranges::count(line, '}'); };
    // [from, to) left out, or only the two lines at its ends
    struct Cut {
        std::size_t from, to;
        bool ends;
    };
    const auto without = [&](const Cut& c) {
        std::vector<std::string> left;
        for (std::size_t i = 0; i < lines.size(); ++i)
            if (c.ends ? i != c.from && i + 1 != c.to : i < c.from || i >= c.to) left.push_back(lines[i]);
        return left;
    };
    // A function keeps its last `return`, and what gives an array or a record in the frame its first value, as long as the function is there.
    const auto needed = [&](std::size_t i) {
        const std::string& line = lines[i];
        if (!line.starts_with("    ") || line.size() < 8 || line[4] == ' ') return false;
        if (line.starts_with("    return")) return i + 1 < lines.size() && lines[i + 1] == "}";
        return line.find(" = ") != std::string::npos && (line[6] == '.' || (line[6] == '[' && line[7] >= '0' && line[7] <= '9'));
    };
    const auto allowed = [&](const Cut& c) {
        if (c.ends) return true;
        bool whole = false;   // (a function's first line is among them)
        for (std::size_t i = c.from; i < c.to; ++i) {
            if (!lines[i].empty() && lines[i].front() != ' ' && lines[i].ends_with("{")) whole = true;
            if (!whole && needed(i)) return false;
        }
        return true;
    };
    // The first of the cuts, from one of them on, that leaves the fault; several are tried at once.
    constexpr std::size_t kAtOnce = 4;
    cb::parallel::ThreadPool pool(kAtOnce);
    const auto first_good = [&](const std::vector<Cut>& cuts, std::size_t at) {
        for (; at < cuts.size(); at += kAtOnce) {
            const std::size_t n = std::min(kAtOnce, cuts.size() - at);
            std::array<bool, kAtOnce> good = {};
            cb::parallel::parallel_for(pool, n, [&](std::size_t i) { good[i] = is_wrong(without(cuts[at + i])); });
            if (const auto it = std::ranges::find(good, true); it != good.end()) return at + static_cast<std::size_t>(it - good.begin());
        }
        return cuts.size();
    };
    // Up to where as many braces are closed as opened, `size` lines or more on, but not over `most`; 0: nowhere.
    const auto balanced = [&](std::size_t from, std::size_t size, std::size_t most) {
        std::ptrdiff_t open = 0;
        for (std::size_t to = from; to < lines.size() && to < from + most;) {
            open += depth(lines[to++]);
            if (to >= from + size && open == 0) return to;
        }
        return std::size_t{0};
    };
    for (bool shorter = true; shorter;) {
        shorter = false;
        for (std::size_t size = std::max<std::size_t>(lines.size() / 2, 1);; size /= 2) {
            const bool ends = size == 0;   // (last of all)
            for (std::size_t start = 0;;) {
                std::vector<Cut> cuts;
                for (std::size_t from = start; from < lines.size(); from += std::max<std::size_t>(size / 2, 1)) {
                    const std::size_t to = !ends ? balanced(from, size, 2 * size) : depth(lines[from]) > 0 ? balanced(from, 1, lines.size()) : 0;
                    if (const Cut c = {from, to, ends}; to != 0 && allowed(c)) cuts.push_back(c);
                }
                const std::size_t good = first_good(cuts, 0);
                if (good == cuts.size()) break;
                start = cuts[good].from;
                lines = without(cuts[good]);
                shorter = true;
                if (!keep.empty()) {
                    std::string text;
                    for (const std::string& line : lines) text += line + "\n";
                    cb::fs::write_text(cb::fs::from_text(keep), text);
                }
            }
            if (ends) break;
        }
    }
    for (const std::string& line : lines) std::printf("%s\n", line.c_str());
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    namespace compare = cb::build::compare;
    std::string folder, microsoft, keep, judge, programs, source, switches, pc;
    bool whole = false, alone = false;
    std::optional<compare::Kind> kind;
    compare::Level level = compare::kLastLevel;
    compare::Lane lane;
    bool list = false, agree = false, shorten = false, usage = argc < 2;
    std::uint32_t first = 0, count = 0;
    std::size_t jobs = 4;
    for (int i = 1; i < argc; ++i) {
        const std::string word = argv[i];
        if (word == "--list") list = true;
        else if (word == "--agree") agree = true;
        else if (word == "--reduce") shorten = true;
        else if (word == "--front") lane.own_front = true;
        else if (word == "--32" && i + 1 < argc) lane = {compare::Lane::Bits::ThirtyTwo, argv[++i], lane.own_front};
        else if (word == "--keep" && i + 1 < argc) keep = argv[++i];
        else if (word == "--judge" && i + 1 < argc) judge = argv[++i];
        else if (word == "--source" && i + 1 < argc) source = argv[++i];
        else if (word == "--whole") whole = true;
        else if (word == "--alone") alone = true;
        else if (word == "--pc" && i + 1 < argc) pc = argv[++i];
        else if (word == "--kind" && i + 1 < argc && compare::kind_named(argv[i + 1])) kind = compare::kind_named(argv[++i]);
        else if (word == "--level" && i + 1 < argc) level = static_cast<compare::Level>(std::min(std::strtoul(argv[++i], nullptr, 10), static_cast<unsigned long>(compare::kLastLevel)));
        else if (word == "--jobs" && i + 1 < argc) jobs = std::max<std::size_t>(std::strtoul(argv[++i], nullptr, 10), 1);
        else if (word == "--programs" && i + 1 < argc) programs = argv[++i];
        else if (word == "--run" && i + 2 < argc) {
            first = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 10));
            count = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        }
        else if (word == "--record" && i + 1 < argc) microsoft = argv[++i];
        else if (word == "--switches" && i + 1 < argc) switches = argv[++i];
        else if (folder.empty() && !word.starts_with("--")) folder = word;
        else usage = true;
    }
    if (switches.empty()) switches = lane.is_32() ? "/O1" : "/AM /G2s /Ox";
    if (!usage && shorten && count == 1 && !judge.empty() && !lane.is_32()) return reduce(first, switches, keep, judge);
    if (!usage && count != 0 && kind) return run_kind(first, count, *kind, switches, keep, judge, source, jobs, lane.is_32() ? 4 : 2, whole, lane.own_front ? compare::MadeBy::OwnFront : compare::MadeBy::Own);
    if (!usage && count != 0) return run_random(first, count, switches, keep, judge, lane.is_32() ? &level : nullptr, source, jobs, whole, lane.own_front ? compare::MadeBy::OwnFront : compare::MadeBy::Own, alone, pc);
    if (!usage && !programs.empty()) {
        const compare::ProgramsRun ran = compare::run_folder(cb::fs::from_text(programs), judge.empty() ? std::filesystem::path() : cb::fs::from_text(judge), jobs, lane.own_front ? compare::MadeBy::OwnFront : compare::MadeBy::Own);
        for (const std::string& line : ran.wrong) std::printf("%s\n", line.c_str());
        std::printf("%zu programs run, %zu lines of what is wrong\n", ran.programs, ran.wrong.size());
        return ran.wrong.empty() ? 0 : 1;
    }
    if (usage || folder.empty()) {
        std::fprintf(stderr, "usage: cb_compiler_compare <folder> [--32 vc20] [--list | --agree] [--record <Visual C++ 1.52c's folder> [--switches \"/AM /G2s /Ox\"]]\n");
        return 2;
    }
    try {
        if (!microsoft.empty()) {
            const compare::Recorded made = compare::record_folder(cb::fs::from_text(microsoft), cb::fs::from_text(folder), switches, jobs, lane);
            std::printf("%zu functions of %zu compiles recorded, %zu refused\n", made.functions, made.files, made.refused);
            return 0;
        }
        const std::vector<compare::Row> rows = compare::compare_folder(cb::fs::from_text(folder), jobs, lane);
        if (list)
            for (const compare::Row& r : rows)
                std::printf("%s\t%s\t%s\t%s\t%s\t%s\n", r.file.c_str(), r.switches.c_str(), r.function.c_str(),
                            r.same ? "same" : r.ours ? "differs" : "refused", compare::code_text(r.expected).c_str(),
                            r.ours ? compare::code_text(*r.ours).c_str() : r.refused.c_str());
        else
            for (const std::string& line : compare::report_lines(rows, lane)) std::printf("%s\n", line.c_str());
        if (agree) {
            std::string same;
            for (const compare::Row& r : rows)
                if (r.same) same += compare::agreement_line(r) + "\n";
            cb::fs::write_text(cb::fs::from_text(folder) / lane.agreed_file(), same);
        }
        return rows.empty() ? 1 : 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
