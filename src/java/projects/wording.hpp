// java/projects/wording.hpp -- a project's own words in the platform text the generic layer writes.
//
// The platform layer (the references, the runtime headers, the reports) is written for any program, so its comments and notes name none. A
// project that wants its own program named there ("the game's main loop" -> its class and file) lists the pairs in `wording.txt` beside its
// platform folder; a conversion of that project writes the pairs' second text where the generic text has the first.
//
// wording.txt is groups of three lines: the generic text, the project's text, an empty line. A text is a part of a line or a whole one (its
// tabs and blanks included); nothing else is read from the file.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cb::java::projects {

class Wording {
public:
    Wording() = default;

    // The pairs of a wording.txt; none for a file that is missing.
    static Wording read(const std::filesystem::path& file);

    void add(std::string generic, std::string specific) { pairs_.emplace_back(std::move(generic), std::move(specific)); }
    void add(const Wording& other) { pairs_.insert(pairs_.end(), other.pairs_.begin(), other.pairs_.end()); }

    bool empty() const { return pairs_.empty(); }
    std::size_t size() const { return pairs_.size(); }

    // `text` with every pair's generic text replaced by the project's, in file order.
    std::string apply(std::string text) const;

private:
    std::vector<std::pair<std::string, std::string>> pairs_;
};

}  // namespace cb::java::projects
