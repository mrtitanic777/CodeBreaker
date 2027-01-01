#include "build/front/pragma_form.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <string_view>

#include "build/front/literals.hpp"

namespace cb::build::front {
namespace {

class Form {
public:
    Form(Unit& unit, const Pragma& pragma) : unit_(unit), p_(pragma), is_16_(unit.target.is_16()) {}

    bool is_right() {
        const std::string_view name = *p_.tokens[0].text;
        if (name == "pack") return pack();
        if (name == "check_stack") return check_stack();
        if (name == "function" || name == "intrinsic") return functions();
        if (name == "alloc_text") return alloc_text();
        if (name == "code_seg" || name == "data_seg" || name == "const_seg" || name == "bss_seg") return segment();
        if (name == "optimize") return optimize();
        if (name == "comment") return comment();
        if (name == "linesize" && is_16_) return line_size();
        if (name == "auto_inline" || name == "inline_recursion" || (name == "loop_opt" && is_16_)) return !take(Mark::LeftParenthesis) || at(Mark::RightParenthesis) || on_or_off();
        return true;
    }

private:
    const Token* here() const { return i_ < p_.tokens.size() ? &p_.tokens[i_] : nullptr; }
    bool at(Mark m) const { return here() != nullptr && here()->is(m); }
    bool at(TokenKind k) const { return here() != nullptr && here()->kind == k; }
    bool at_name(std::string_view s) const { return at(TokenKind::Name) && *here()->text == s; }
    bool take(Mark m) { return at(m) ? (++i_, true) : false; }

    // What stands here, as the messages call it.
    std::string found() const {
        const Token* const t = here();
        if (t == nullptr) return "newline";
        if (t->kind == TokenKind::Number) return "int constant";
        if (t->kind == TokenKind::Text) return "string";
        if (t->kind == TokenKind::Name) return "identifier";
        return t->text != nullptr ? *t->text : std::string(t->is(Mark::RightParenthesis) ? ")" : t->is(Mark::Comma) ? "," : t->is(Mark::LeftParenthesis) ? "(" : "token");
    }
    bool say(int number, std::string text) const {
        unit_.diagnostics.warning(p_.at, number, 1, std::move(text));
        return false;
    }
    bool unexpected() const { return say(4079, "unexpected token '" + found() + "'"); }
    bool opens() { return take(Mark::LeftParenthesis) || say(4083, "expected '('; found '" + found() + "'"); }
    // (said, and what was read before it holds)
    void closes() {
        if (!take(Mark::RightParenthesis)) say(4095, "expected ')'; found '" + found() + "'");
    }
    bool on_or_off() const { return at_name("on") || at_name("off") || at(Mark::Plus) || at(Mark::Minus) || say(4085, "expected pragma parameter to be 'on' or 'off'"); }

    bool pack() {
        if (!opens()) return false;
        const bool is_older = is_16_ && !unit_.target.is_rebuild;       // (1.52c knows neither push nor pop; what we write for a rebuild may have them)
        if (at(TokenKind::Name) && (is_older || (!at_name("push") && !at_name("pop")))) {
            if (!is_16_) return unexpected();
            say(4109, "unexpected identifier '" + *here()->text + "'");
            ++i_;
            closes();
            return false;
        }
        if (at(TokenKind::Text)) return is_16_ ? say(4111, "unexpected token 'string'") : unexpected();
        if (at(TokenKind::Number)) {
            ++i_;
            closes();
        }
        return true;
    }

    bool check_stack() {
        if (here() == nullptr || at(Mark::Plus) || at(Mark::Minus)) return true;
        if (!take(Mark::LeftParenthesis)) return say(4077, "unknown check_stack option");
        if (at(Mark::RightParenthesis)) return true;
        if (here() == nullptr) unexpected();
        else if (!on_or_off()) return false;
        else ++i_;
        closes();
        return true;
    }

    bool functions() {
        if (!opens()) return false;
        if (!at(TokenKind::Name)) return say(4082, "expected an identifier; found '" + found() + "'");
        for (; at(TokenKind::Name); ++i_) {
            ++i_;
            if (!at(Mark::Comma)) break;
        }
        if (!at(Mark::RightParenthesis)) unexpected();
        return true;
    }

    bool alloc_text() {
        if (!take(Mark::LeftParenthesis) || !(at(TokenKind::Name) || at(TokenKind::Text))) return say(4080, "expected identifier for segment name; found '" + found() + "'");
        while (at(TokenKind::Text) && i_ + 1 < p_.tokens.size() && p_.tokens[i_ + 1].kind == TokenKind::Text) ++i_;
        ++i_;
        if (!at(Mark::Comma)) return say(4081, "expected a comma; found '" + found() + "'");
        return true;
    }

    bool segment() {
        const auto bad = [&] { return say(4612, "bad #pragma syntax, pragma ignored"); };
        if (!take(Mark::LeftParenthesis) || !(at(Mark::RightParenthesis) || at(TokenKind::Text))) return bad();
        if (!is_16_) return true;
        // ("NAME", or "NAME", "CLASS")
        while (at(TokenKind::Text)) ++i_;
        if (take(Mark::Comma)) {
            if (!at(TokenKind::Text)) return bad();
            while (at(TokenKind::Text)) ++i_;
        }
        closes();
        return true;
    }

    bool optimize() {
        if (!take(Mark::LeftParenthesis)) return true;
        while (at(TokenKind::Text)) ++i_;
        if (!take(Mark::Comma)) return say(4081, "expected a comma; found '" + found() + "'");
        if (!on_or_off()) return false;
        ++i_;
        closes();
        return true;
    }

    bool comment() {
        if (!opens()) return false;
        static constexpr std::array<std::string_view, 5> kKinds{"compiler", "exestr", "lib", "linker", "user"};
        if (at(TokenKind::Name) && std::ranges::find(kKinds, *here()->text) == kKinds.end()) return say(4109, "unexpected identifier '" + *here()->text + "'");
        if (here() != nullptr) ++i_;
        if (take(Mark::Comma)) {
            if (!at(TokenKind::Text)) return unexpected();
            while (at(TokenKind::Text)) ++i_;
        }
        if (!at(Mark::RightParenthesis)) unexpected();
        return true;
    }

    bool line_size() {
        if (!take(Mark::LeftParenthesis) || !at(TokenKind::Number)) return true;
        const std::uint64_t n = read_number(unit_, *here()->text, p_.at).integer;
        return (n >= 79 && n <= 132) || say(4108, "pragma requires an integer between 79 and 132");
    }

    Unit& unit_;
    const Pragma& p_;
    std::size_t i_ = 1;
    bool is_16_;
};

}  // namespace

bool is_well_written(Unit& unit, const Pragma& pragma) { return Form(unit, pragma).is_right(); }

}  // namespace cb::build::front
