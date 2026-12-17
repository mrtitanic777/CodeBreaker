// The rule checks of system/RULES.md, one function per group of rules; each adds what it finds to the report.
#pragma once

#include "Report.hpp"
#include "SystemModel.hpp"

namespace RuleCheck {

// Rules 1, 2, 6 and 12: folders, the component shape, file names and third-party folders (ShapeRules.cpp).
void CheckShape(const SystemModel& model, Report& report);

// Rules 3, 10 and 13: declared downward dependencies, includes, tests, platform code (DependencyRules.cpp).
void CheckDependencies(const SystemModel& model, Report& report);

// Rule 5: file, function and public header sizes (SizeRules.cpp).
void CheckSizes(const SystemModel& model, Report& report);

// Rules 4, 7, 8 and 11: the C ABI, searchable names, the registries and tested exports (AbiRules.cpp).
void CheckInterfaces(const SystemModel& model, Report& report);

inline void CheckAllRules(const SystemModel& model, Report& report) {
    CheckShape(model, report);
    CheckDependencies(model, report);
    CheckSizes(model, report);
    CheckInterfaces(model, report);
}

}  // namespace RuleCheck
