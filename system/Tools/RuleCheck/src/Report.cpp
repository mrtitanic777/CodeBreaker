// Report: collects violations and prints them sorted, so two runs print the same text.
#include "Report.hpp"

#include <algorithm>
#include <tuple>

namespace RuleCheck {

void Report::Add(int rule, std::string path, int line, std::string message) {
    violations_.push_back({rule, std::move(path), line, std::move(message)});
}

void Report::Print(std::ostream& out) const {
    std::vector<Violation> sorted = violations_;
    std::sort(sorted.begin(), sorted.end(), [](const Violation& a, const Violation& b) {
        return std::tie(a.path, a.line, a.rule, a.message) < std::tie(b.path, b.line, b.rule, b.message);
    });
    for (const Violation& violation : sorted) {
        out << "system/" << violation.path;
        if (violation.line > 0) {
            out << '(' << violation.line << ')';
        }
        out << ": error R" << violation.rule << ": " << violation.message << '\n';
    }
}

}  // namespace RuleCheck
