// base/tree_config.hpp -- the configuration a test works with: that of the tree the test belongs to.
//
// A git worktree has no settings.json and no toolchains folder: this computer's settings and tools are in the main checkout. Everything else in
// config/ (the lists of Windows' declarations, the knowledge, the tools' descriptions) belongs to the code that is tested, so it is the
// worktree's own. A test therefore never loads the main checkout's configuration (RuleCheck, rule 10).
#pragma once

#include <filesystem>

#include "base/config.hpp"

namespace cb::testing {

// The folder this computer's settings are in: the tree's own when it has a settings.json, else the main checkout.
inline std::filesystem::path settings_folder(const std::filesystem::path& tree) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(tree / "settings.json", ec)) return tree;
    return config::Config::load(tree).main_checkout();
}

// The folder the toolchains are in, by the same rule.
inline std::filesystem::path tools_folder(const std::filesystem::path& tree) {
    std::error_code ec;
    if (std::filesystem::is_directory(tree / "toolchains", ec)) return tree;
    return config::Config::load(tree).main_checkout();
}

// The configuration of `tree` with this computer's settings.
inline config::Config config_of_tree(const std::filesystem::path& tree) { return config::Config::load(tree, settings_folder(tree)); }

// That of the tree the tests were built from, or that CB_CHECKOUT_ROOT names.
inline config::Config config_of_this_tree() { return config_of_tree(config::current().checkout_root()); }

}  // namespace cb::testing
