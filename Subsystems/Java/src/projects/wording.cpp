#include "java/projects/wording.hpp"

#include "core/text.hpp"
#include "translate/java/textutil.hpp"

namespace cb::java::projects {

Wording Wording::read(const std::filesystem::path& file) {
    Wording out;
    const std::optional<std::string> content = textutil::try_read_text(file);
    if (!content) return out;
    std::vector<std::string> lines;
    std::size_t at = 0;
    while (at <= content->size()) {
        const std::size_t end = content->find('\n', at);
        if (end == std::string::npos) {
            if (at < content->size()) lines.push_back(content->substr(at));
            break;
        }
        std::string line = content->substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
        at = end + 1;
    }
    for (std::size_t i = 0; i + 1 < lines.size(); i += 3) {
        if (lines[i].empty()) {   // (a stray empty line: skip it alone)
            i -= 2;
            continue;
        }
        out.add(lines[i], lines[i + 1]);
    }
    return out;
}

std::string Wording::apply(std::string text) const {
    for (const auto& [generic, specific] : pairs_) {
        if (text.find(generic) != std::string::npos) text = text::replace_all(text, generic, specific);
    }
    return text;
}

}  // namespace cb::java::projects
