// StripCode: blanks comments, literal contents and preprocessor lines, keeping newlines so lines still line up.
#include "SourceScan.hpp"

#include <cctype>

namespace RuleCheck {
namespace {

bool IsIdentifierCharacter(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

class CodeStripper {
public:
    explicit CodeStripper(std::string_view text) : text_(text), out_(text) {}

    std::string Run() {
        bool atLineStart = true;
        while (position_ < text_.size()) {
            char c = text_[position_];
            if (c == '\n') {
                atLineStart = true;
                ++position_;
                continue;
            }
            if (atLineStart && c == '#') {
                BlankPreprocessorLine();
                continue;
            }
            if (!std::isspace(static_cast<unsigned char>(c))) {
                atLineStart = false;
            }
            Step();
        }
        return out_;
    }

private:
    void Step() {
        char c = text_[position_];
        char next = position_ + 1 < text_.size() ? text_[position_ + 1] : '\0';
        if (c == '/' && next == '/') {
            BlankUntilLineEnd(false);
        } else if (c == '/' && next == '*') {
            BlankBlockComment();
        } else if (c == '"' && IsRawStringStart()) {
            BlankRawString();
        } else if (c == '"') {
            BlankQuoted('"');
        } else if (c == '\'' && !IsDigitSeparator()) {
            BlankQuoted('\'');
        } else {
            ++position_;
        }
    }

    void Blank(std::size_t index) {
        if (out_[index] != '\n') {
            out_[index] = ' ';
        }
    }

    // Blanks to the end of the line; a preprocessor line continues past a backslash before the newline.
    void BlankUntilLineEnd(bool followContinuations) {
        while (position_ < text_.size() && text_[position_] != '\n') {
            if (followContinuations && text_[position_] == '\\' && position_ + 1 < text_.size() &&
                text_[position_ + 1] == '\n') {
                Blank(position_);
                position_ += 2;
                continue;
            }
            Blank(position_++);
        }
    }

    void BlankPreprocessorLine() {
        BlankUntilLineEnd(true);
    }

    void BlankBlockComment() {
        Blank(position_++);
        Blank(position_++);
        while (position_ < text_.size()) {
            if (text_[position_] == '*' && position_ + 1 < text_.size() && text_[position_ + 1] == '/') {
                Blank(position_++);
                Blank(position_++);
                return;
            }
            Blank(position_++);
        }
    }

    // Keeps the quotes, blanks what is between them.
    void BlankQuoted(char quote) {
        ++position_;
        while (position_ < text_.size() && text_[position_] != quote && text_[position_] != '\n') {
            if (text_[position_] == '\\' && position_ + 1 < text_.size()) {
                Blank(position_++);
            }
            Blank(position_++);
        }
        if (position_ < text_.size() && text_[position_] == quote) {
            ++position_;
        }
    }

    // R"delimiter( ... )delimiter", with an optional u8, u, U or L before the R.
    bool IsRawStringStart() const {
        if (position_ == 0 || text_[position_ - 1] != 'R') {
            return false;
        }
        std::size_t start = position_ - 1;
        while (start > 0 && IsIdentifierCharacter(text_[start - 1])) {
            --start;
        }
        std::string_view prefix = text_.substr(start, position_ - start);
        return prefix == "R" || prefix == "u8R" || prefix == "uR" || prefix == "UR" || prefix == "LR";
    }

    void BlankRawString() {
        std::size_t open = text_.find('(', position_);
        if (open == std::string_view::npos) {
            ++position_;
            return;
        }
        std::string terminator = ")" + std::string(text_.substr(position_ + 1, open - position_ - 1)) + "\"";
        std::size_t close = text_.find(terminator, open);
        std::size_t end = close == std::string_view::npos ? text_.size() : close + terminator.size();
        for (std::size_t i = position_ + 1; i + 1 < end; ++i) {
            Blank(i);
        }
        position_ = end;
    }

    // A quote inside a number is a digit separator (1'000'000), not a character literal.
    bool IsDigitSeparator() const {
        std::size_t start = position_;
        while (start > 0 && (IsIdentifierCharacter(text_[start - 1]) || text_[start - 1] == '\'')) {
            --start;
        }
        return start < position_ && std::isdigit(static_cast<unsigned char>(text_[start]));
    }

    std::string_view text_;
    std::string out_;
    std::size_t position_ = 0;
};

}  // namespace

std::string StripCode(std::string_view text) {
    return CodeStripper(text).Run();
}

}  // namespace RuleCheck
