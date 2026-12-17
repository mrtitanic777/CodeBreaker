// IndexWriter: system/INDEX.md and system/index.json (rule 9), the generated map of every component.
#pragma once

#include "Report.hpp"
#include "SystemModel.hpp"

#include <string>

namespace RuleCheck {

std::string BuildIndexJson(const SystemModel& model);
std::string BuildIndexMarkdown(const SystemModel& model);

// Writes both files where their text changed; returns false when one cannot be written.
bool WriteIndex(const SystemModel& model);

// Adds a rule 9 violation for each index file whose text on disk differs from what the code produces.
void CheckIndex(const SystemModel& model, Report& report);

}  // namespace RuleCheck
