// RuleCheck [--root <repository root>] [--write-index] [--check-index] [--remaining]
// Checks RULES.md over the tree; with --write-index rewrites INDEX.md and index.json, with --check-index fails
// when they differ from the code. --remaining holds the migrated components to the rules of linked ones: what each still
// has to do. Exit code 0: no violations; 1: violations; 2: bad arguments or unreadable tree.
#include "IndexWriter.hpp"
#include "Rules.hpp"

#include <filesystem>
#include <iostream>
#include <string>

int main(int argumentCount, char** arguments) {
    namespace fs = std::filesystem;
    fs::path root = fs::current_path();
    bool writeIndex = false;
    bool checkIndex = false;
    bool remaining = false;
    for (int i = 1; i < argumentCount; ++i) {
        std::string argument = arguments[i];
        if (argument == "--root" && i + 1 < argumentCount) {
            root = arguments[++i];
        } else if (argument == "--write-index") {
            writeIndex = true;
        } else if (argument == "--check-index") {
            checkIndex = true;
        } else if (argument == "--remaining") {
            remaining = true;
        } else {
            std::cerr << "usage: RuleCheck [--root <repository root>] [--write-index] [--check-index] [--remaining]\n";
            return 2;
        }
    }
    if (!fs::is_regular_file(root / "RULES.md")) {
        std::cerr << "RuleCheck: " << RuleCheck::PathText(root) << " is not CodeBreakerV2's root (no RULES.md)\n";
        return 2;
    }

    RuleCheck::Report report;
    RuleCheck::SystemModel model = RuleCheck::LoadSystem(root, report, remaining);
    RuleCheck::CheckAllRules(model, report);
    if (writeIndex && !RuleCheck::WriteIndex(model)) {
        std::cerr << "RuleCheck: cannot write INDEX.md or index.json\n";
        return 2;
    }
    if (checkIndex) {
        RuleCheck::CheckIndex(model, report);
    }

    report.Print(std::cerr);
    std::size_t files = 0;
    for (const RuleCheck::ComponentModel& component : model.components) {
        files += component.sources.size();
    }
    std::cout << "RuleCheck: " << model.components.size() << " components, " << files << " source files, "
              << report.Violations().size() << " violations\n";
    return report.Empty() ? 0 : 1;
}
