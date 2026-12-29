// cb_compiler_compare <folder> [--list]                             our compiler's code beside the recorded code of Microsoft's (compiler_compare.hpp)
// cb_compiler_compare <folder> --agree                              agreed.txt there: the functions that are the same, which the tests hold it to
// cb_compiler_compare <folder> --record <Visual C++ 1.52c's folder> [--switches "/AM /G2s /Ox"]     that record made
// cb_compiler_compare --run <first seed> <how many> [--switches "/AM /G2s /Ox"] [--keep <folder>] [--judge <Visual C++ 1.52c's folder>]   random programs run (compiler_run.hpp): those our own code generator does another thing with
// ... --32 vc20                                                     32-bit code, beside the record NAME.vc20.expected of Visual C++ 2.0's (vc40: 4.0's)
//
// --list prints every function: file, switches, name, "same" / "differs" / "refused", Microsoft's code, ours (or why there is none), tabs between.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <vector>

#include "build/compare/compiler_compare.hpp"
#include "build/compare/compiler_run.hpp"
#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "toolchain/microsoft_switches.hpp"

namespace {

int run_random(std::uint32_t first, std::uint32_t count, const std::string& switches, const std::string& keep, const std::string& judge, std::size_t jobs) {
    namespace compare = cb::build::compare;
    std::vector<compare::Verdict> said(count);
    cb::parallel::ThreadPool pool(jobs);
    cb::parallel::parallel_for(pool, count, [&](std::size_t i) {
        const compare::RandomProgram program = compare::random_program(first + static_cast<std::uint32_t>(i), cb::toolchain::has_own_stack_segment(switches));
        try {
            said[i] = compare::difference(program, switches, keep.empty() ? std::filesystem::path() : cb::fs::from_text(keep) / std::to_string(first + i),
                                          judge.empty() ? std::filesystem::path() : cb::fs::from_text(judge));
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

}  // namespace

int main(int argc, char** argv) {
    namespace compare = cb::build::compare;
    std::string folder, microsoft, keep, judge, switches = "/AM /G2s /Ox";
    compare::Lane lane;
    bool list = false, agree = false, usage = argc < 2;
    std::uint32_t first = 0, count = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string word = argv[i];
        if (word == "--list") list = true;
        else if (word == "--agree") agree = true;
        else if (word == "--32" && i + 1 < argc) lane = {compare::Lane::Bits::ThirtyTwo, argv[++i]};
        else if (word == "--keep" && i + 1 < argc) keep = argv[++i];
        else if (word == "--judge" && i + 1 < argc) judge = argv[++i];
        else if (word == "--run" && i + 2 < argc) {
            first = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 10));
            count = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        }
        else if (word == "--record" && i + 1 < argc) microsoft = argv[++i];
        else if (word == "--switches" && i + 1 < argc) switches = argv[++i];
        else if (folder.empty() && !word.starts_with("--")) folder = word;
        else usage = true;
    }
    if (!usage && count != 0) return run_random(first, count, switches, keep, judge, 4);
    if (usage || folder.empty()) {
        std::fprintf(stderr, "usage: cb_compiler_compare <folder> [--32 vc20] [--list | --agree] [--record <Visual C++ 1.52c's folder> [--switches \"/AM /G2s /Ox\"]]\n");
        return 2;
    }
    constexpr std::size_t kJobs = 4;
    try {
        if (!microsoft.empty()) {
            const compare::Recorded made = compare::record_folder(cb::fs::from_text(microsoft), cb::fs::from_text(folder), switches, kJobs, lane);
            std::printf("%zu functions of %zu compiles recorded, %zu refused\n", made.functions, made.files, made.refused);
            return 0;
        }
        const std::vector<compare::Row> rows = compare::compare_folder(cb::fs::from_text(folder), kJobs, lane);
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
