// build/source_score.hpp -- how far a written source form is from hand-curated C of the same module, by kind of gap.
//
//     codebreaker source-score <curated folder> <source form folder>      a report in Markdown (tables per kind)
//
// Logan (2026-11-28): the hand-written files are the quality standard the decompiler's output is held to. The score pairs each
// curated function with the source form's function of the same place -- by name (an export's), by address (a curated function still
// named FUN_<seg base>_<offset> or sub_<seg>_<offset>), else in order within the segment the curated file's manifest
// (DECOMPILE_MANIFEST.json) gives it -- and counts, on both sides of every pair, the things that make the difference: placeholder names,
// the decompiler's own types, gotos, unnamed constants, casts and word-splitting, comments. A gap is the generated count against the
// curated count; the total of the gaps of a kind is that kind's score (0 = as the curated file).
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "core/cli.hpp"

namespace cb::build::source_score {

// One function of a C file: its name, its segment when the file says (s<NN>/ of a source form), its text (head and body) and the
// comments written for it (the block before it and those inside).
struct Function {
    std::string name;
    std::string file;
    int segment = 0;
    std::string text;
    int comments = 0;
};

// The functions defined in a C text, in order.
std::vector<Function> functions_of(std::string_view c_text, std::string_view file);

// The metrics, each of a kind; `id` is what Counts is keyed by.
struct Metric {
    std::string kind, id, what;
};
const std::vector<Metric>& metrics();
using Counts = std::map<std::string, long>;
// The metrics of one function's text.
Counts count(const Function& f);

struct Pair {
    Function curated, generated;
    std::string how;   // "name", "address", "order"
};
struct Score {
    std::vector<Pair> pairs;
    std::vector<std::string> unpaired_curated, unpaired_generated;
    Counts curated, generated;   // summed over the pairs
    int curated_files = 0, generated_files = 0;
    // {kind: sum over its metrics of max(0, generated - curated)}
    std::map<std::string, long> gap;
};
Score score(const std::filesystem::path& curated, const std::filesystem::path& form);
std::string report(const Score& s, std::string_view title);

cli::Command command();

}  // namespace cb::build::source_score
