// conditional.cpp -- `#if`: what is not for the program that is built is left out of a file's tokens (lexer.hpp).
#include <algorithm>
#include <array>
#include <string_view>

#include "translate/frontends/swift/lexer.hpp"

namespace cb::translate::frontends::swift {

namespace {

// What the programs are built for: a 32-bit Windows program, not a debug one, by a compiler that takes Swift 5.
class BuildCondition {
public:
    BuildCondition(const std::vector<Token>& list, std::size_t at, std::string_view file) : list_(list), i_(at), file_(file) {}
    bool value() {
        const bool v = any();
        if (!list_[i_].on_new_line) fail("the end of the condition expected");
        return v;
    }
    std::size_t end() const { return i_; }

private:
    const std::vector<Token>& list_;
    std::size_t i_;
    std::string_view file_;

    [[noreturn]] void fail(const std::string& message) const { syntax_error(file_, list_[i_].at, message); }
    bool here(std::string_view text) const { return !list_[i_].on_new_line && list_[i_].text == text; }
    bool take(std::string_view text) {
        if (!here(text)) return false;
        ++i_;
        return true;
    }
    bool any() {
        bool v = all();
        while (take("||")) v = all() || v;
        return v;
    }
    bool all() {
        bool v = one();
        while (take("&&")) v = one() && v;
        return v;
    }
    bool one() {
        if (take("!")) return !one();
        if (take("(")) {
            const bool v = any();
            if (!take(")")) fail("')' expected");
            return v;
        }
        const Token& t = list_[i_];
        if (t.on_new_line || t.kind != TokenKind::Word) fail("a condition of #if expected");
        ++i_;
        if (t.text == "true") return true;
        if (!take("(")) return false;   // (a flag: `DEBUG`; none is given)
        std::string of;
        for (int depth = 1; depth > 0; ++i_) {
            if (list_[i_].on_new_line) fail("')' expected");
            if (here("(")) ++depth;
            if (here(")") && --depth == 0) continue;
            of += list_[i_].text;
        }
        if (t.text == "os") return of == "Windows";
        if (t.text == "arch") return of == "i386";
        if (t.text == "_endian") return of == "little";
        if (t.text == "canImport") return of == "Foundation" || of == "Swift";
        if (t.text == "swift" || t.text == "compiler") {   // (`>=5.9`, `<6`: this is 5)
            const std::size_t digit = of.find_first_of("0123456789");
            const bool newer = digit != std::string::npos && of[digit] > '5';
            return of.starts_with('<') == newer;
        }
        return false;
    }
};

}  // namespace

std::vector<Token> for_this_build(std::vector<Token> list, std::string_view file) {
    if (std::ranges::none_of(list, [](const Token& t) { return t.kind == TokenKind::Mark && t.text == "#"; })) return list;
    std::vector<Token> out;
    struct Level_ {
        bool outer, taken, here;   // whether the text around it is for this build; whether a branch was; whether this one is
        Position at;
    };
    std::vector<Level_> open;
    bool on = true, new_line = false;
    for (std::size_t i = 0; i < list.size();) {
        const Token& t = list[i];
        const auto word = [&](std::string_view w) { return t.kind == TokenKind::Mark && t.text == "#" && t.on_new_line && i + 1 < list.size() && list[i + 1].text == w; };
        if (word("if")) {
            BuildCondition c(list, i + 2, file);
            const bool v = c.value();
            open.push_back({on, v, v, t.at});
            on = on && v;
            i = c.end();
        } else if (!open.empty() && word("elseif")) {
            BuildCondition c(list, i + 2, file);
            const bool v = c.value() && !open.back().taken;
            open.back().taken |= v;
            on = open.back().outer && v;
            i = c.end();
        } else if (!open.empty() && word("else")) {
            on = open.back().outer && !open.back().taken;
            open.back().taken = true;
            i += 2;
        } else if (!open.empty() && word("endif")) {
            on = open.back().outer;
            open.pop_back();
            i += 2;
        } else {
            if (on || t.kind == TokenKind::End) {
                out.push_back(t);
                out.back().on_new_line |= new_line;
                new_line = false;
            } else new_line = true;
            ++i;
        }
    }
    if (!open.empty()) syntax_error(file, open.back().at, "#if without its #endif");
    return out;
}

}  // namespace cb::translate::frontends::swift
