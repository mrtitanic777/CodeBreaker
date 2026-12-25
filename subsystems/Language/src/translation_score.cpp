#include "translate/translation_score.hpp"

#include <format>

#include "core/text.hpp"

namespace cb::translate::translation_score {

namespace {

std::string clip(const std::string& s, std::size_t n) { return s.size() > n ? s.substr(0, n) : s; }

std::string one_line(const std::string& s, std::size_t n) { return text::replace_all(text::replace_all(clip(s, n), "|", "\\|"), "\n", " "); }

std::string yes_no(const std::optional<bool>& v) { return !v ? "-" : *v ? "yes" : "NO"; }

}  // namespace

std::string table(const std::vector<Score>& scores) {
    std::string out = "| program | lowers | writes | compiles | agrees | detail |\n|---|---|---|---|---|---|\n";
    for (const Score& s : scores) {
        out += std::format("| {} | {} | {} | {} | {} | {} |\n", s.program, yes_no(s.lowers), yes_no(s.writes), yes_no(s.compiles), yes_no(s.agrees), one_line(s.detail, 240));
    }
    return out;
}

}  // namespace cb::translate::translation_score
