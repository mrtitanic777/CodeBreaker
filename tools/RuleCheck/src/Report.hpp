// Report: the violations RuleCheck found, printed in the compiler's error format so editors jump to them.
#pragma once

#include <ostream>
#include <string>
#include <vector>

namespace RuleCheck {

struct Violation {
    int rule = 0;
    std::string path;  // from the repository root, with forward slashes
    int line = 0;      // 0 when the violation is about a whole file or folder
    std::string message;
};

class Report {
public:
    void Add(int rule, std::string path, int line, std::string message);
    const std::vector<Violation>& Violations() const { return violations_; }
    bool Empty() const { return violations_.empty(); }
    // One line each, sorted by path and line: kernel/Core/src/Object.cpp(12): error R1: ...
    void Print(std::ostream& out) const;

private:
    std::vector<Violation> violations_;
};

}  // namespace RuleCheck
