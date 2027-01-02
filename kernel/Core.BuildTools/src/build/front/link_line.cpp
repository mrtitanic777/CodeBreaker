#include "build/front/link_line.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <utility>

#include "build/switch_word.hpp"

namespace cb::build::front {
namespace {

bool is_space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

// The five fields of the 16-bit LINK, read letter by letter.
class Fields {
public:
    explicit Fields(const ReadFile& read) : read_(read) {}

    void text(std::string_view all) {
        for (std::size_t i = 0; i < all.size() && !is_ended_; ++i) {
            const char c = all[i];
            if (c == '@' && word_.empty()) {
                std::size_t end = i + 1;
                while (end < all.size() && !is_space(all[end]) && all[end] != ',' && all[end] != ';') ++end;
                response(std::string(all.substr(i + 1, end - i - 1)));
                i = end - 1;
            } else if (c == ',') {
                next();
            } else if (c == ';') {
                is_ended_ = true;
            } else if (c == '+' || is_space(c)) {
                end_word();
            } else {
                if (c == '/' && !is_slash_of_name(all, i, word_)) end_word();
                word_ += c;
            }
        }
        end_word();
    }

    std::array<std::vector<std::string>, 5> names;
    std::vector<std::string> options;
    std::optional<std::string> missing;         // a response file that is not there

private:
    void end_word() {
        if (word_.empty()) return;
        if (word_[0] == '/' && is_switch_word(word_)) options.push_back(word_);
        else names[std::min<std::size_t>(field_, names.size() - 1)].push_back(word_);
        word_.clear();
    }
    void next() {
        end_word();
        ++field_;
    }
    // Its lines are what somebody would answer to LINK's questions.
    void response(const std::string& name) {
        const auto all = read_(name);
        if (!all) {
            missing = name;
            is_ended_ = true;
            return;
        }
        std::string_view rest = *all;
        while (!rest.empty() && !is_ended_) {
            const std::size_t end = std::min(rest.find('\n'), rest.size());
            std::string_view line = rest.substr(0, end);
            rest.remove_prefix(std::min(end + 1, rest.size()));
            while (!line.empty() && is_space(line.back())) line.remove_suffix(1);
            text(line);
            if (!line.ends_with('+') && !line.ends_with(',')) next();
        }
    }

    const ReadFile& read_;
    std::string word_;
    std::size_t field_ = 0;
    bool is_ended_ = false;
};

bool is_nothing(std::string_view file) { return lower_case(base_name(file)) == "nul"; }

void read_fields(CommandLine& out, const std::vector<std::string>& arguments, const ReadFile& read, std::string_view before) {
    Fields fields(read);
    for (const std::string& o : words_of(before)) fields.options.push_back(o);
    std::string all;
    for (const std::string& a : arguments) all += (all.empty() ? "" : " ") + a;
    fields.text(all);
    if (fields.missing) out.said.push_back("LINK : fatal error L1089: " + *fields.missing + " : cannot open response file");
    CommandLine::Link& link = out.link;
    for (const std::string& o : fields.names[0]) link.pieces.push_back({o, std::nullopt});
    if (!fields.names[1].empty() && !is_nothing(fields.names[1][0])) link.program = fields.names[1][0];
    if (!fields.names[2].empty() && !is_nothing(fields.names[2][0])) link.map = fields.names[2][0];
    link.libraries = fields.names[3];
    if (!fields.names[4].empty() && !is_nothing(fields.names[4][0])) link.definitions = fields.names[4][0] + (extension(fields.names[4][0]).empty() ? ".def" : "");
    link.arguments = fields.options;
}

}  // namespace

std::vector<std::string> words_of(std::string_view text) {
    std::vector<std::string> out;
    std::string word;
    bool has_word = false, is_quoted = false;
    for (const char c : text) {
        if (c == '"') {
            is_quoted = !is_quoted;
            has_word = true;
        } else if (!is_quoted && is_space(c)) {
            if (has_word) out.push_back(std::exchange(word, {}));
            has_word = false;
        } else {
            word += c;
            has_word = true;
        }
    }
    if (has_word) out.push_back(word);
    return out;
}

CommandLine parse_link_line(const std::vector<std::string>& arguments, Machine machine, const ReadFile& read, std::string_view before) {
    CommandLine out;
    out.target.machine = machine;
    if (machine == Machine::Bits32) out.target.version = 900;
    out.link.is_called_itself = true;
    if (machine == Machine::Bits16) {
        read_fields(out, arguments, read, before);
        return out;
    }
    std::vector<std::string> given = words_of(before);
    given.insert(given.end(), arguments.begin(), arguments.end());
    for (const std::string& a : given) {
        if (!a.starts_with('@')) {
            out.link.arguments.push_back(a);
        } else if (const auto text = read(a.substr(1))) {
            for (std::string& w : words_of(*text)) out.link.arguments.push_back(std::move(w));
        } else {
            out.said.push_back("LINK : fatal error LNK1104: cannot open file \"" + a.substr(1) + "\"");
        }
    }
    return out;
}

}  // namespace cb::build::front
