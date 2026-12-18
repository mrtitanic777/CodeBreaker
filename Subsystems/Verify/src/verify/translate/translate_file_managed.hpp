// translate/translate_file_managed.hpp -- translate_file's paths whose source is a managed language other than Java and whose target is written from
// Java-shaped L2: C# to Java and C# to C (docs/design/languages.md, part 1). The C# program is lowered, restated as Java-shaped L2 by the rule set csharp
// (translate/rules/csharp_java), written by the Java back end (backends/java_l2) or the C back end (backends/c_java), and the original and the translation
// are both run and compared, as translate_file.hpp does for every path.
#pragma once

#include <filesystem>

#include "translate/capability.hpp"
#include "verify/translate/translate_file.hpp"

namespace cb::translate::translate_file {

// Whether this path is one of the managed ones.
bool can_run_managed(const capability::Path& path);

// Run it (see translate_file::run).
Result run_managed(const capability::Path& path, const std::filesystem::path& input, const std::filesystem::path& out, const std::filesystem::path& work,
                   const judge_cs_cpp::Environment& environment);

}  // namespace cb::translate::translate_file
