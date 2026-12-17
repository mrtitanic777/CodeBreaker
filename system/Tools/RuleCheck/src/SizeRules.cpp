// Rule 5: a source file is at most 1,000 lines, a public header at most 400, a function at most 80.
#include "Rules.hpp"

namespace RuleCheck {

namespace {
constexpr int MaximumFileLines = 1000;
constexpr int MaximumPublicHeaderLines = 400;
constexpr int MaximumFunctionLines = 80;
}  // namespace

void CheckSizes(const SystemModel& model, Report& report) {
    for (const ComponentModel& component : model.components) {
        for (const ScannedSource& source : component.sources) {
            const std::string path = component.manifest.folder + "/" + source.relativePath;
            int limit = source.IsPublicHeader() ? MaximumPublicHeaderLines : MaximumFileLines;
            if (source.LineCount() > limit) {
                report.Add(5, path, 0,
                           std::to_string(source.LineCount()) + " lines; the limit is " + std::to_string(limit) +
                               ": split it");
            }
            for (const FunctionSpan& function : source.functions) {
                if (function.LineCount() > MaximumFunctionLines) {
                    report.Add(5, path, function.firstLine,
                               "function " + function.name + " is " + std::to_string(function.LineCount()) +
                                   " lines; the limit is " + std::to_string(MaximumFunctionLines) + ": split it");
                }
            }
        }
    }
}

}  // namespace RuleCheck
