// translate/translation_score.hpp -- how far a translated program came (lowered, written, compiled, agrees), whom to tell while it is judged, and the
// table of many of them. The judging commands of every language use it (judge-cs-cpp, judge-py-cpp) and so does the window's translation.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/config.hpp"

namespace cb::translate::translation_score {

// What a judged run tells whoever watches it (the window's progress, translate/translate_file.hpp). Every member may be empty. A member may throw to
// stop the run (a cancelled conversion): nothing in the judges catches what is not an Error.
struct Observer {
    // Translating: `done` of `total` functions written; total 0 while the front end has not yet said how many there are.
    std::function<void(std::uint64_t done, std::uint64_t total, std::string_view what)> translating;
    // Checking: step `done` of `total` ("Building the C++", "Running the original" ...); `what` names the step that begins.
    std::function<void(std::uint64_t done, std::uint64_t total, std::string_view what)> checking;
};

struct Environment {
    cb::config::Config config;
    Observer observer;
};

// One program's scores. A step that was not reached is nullopt.
struct Score {
    std::string program;
    std::optional<bool> lowers, writes, compiles, agrees;
    std::string detail;   // what stopped it, or the first difference
};

// The score table: a markdown table, one row per program.
std::string table(const std::vector<Score>& scores);

}  // namespace cb::translate::translation_score
