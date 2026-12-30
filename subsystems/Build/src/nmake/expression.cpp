#include "expression.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <optional>

#include "core/text.hpp"
#include "failure.hpp"

namespace cb::build::nmake {
namespace {

struct Value {
    std::int32_t number = 0;
    std::optional<std::string> text;
};

struct Operator {
    std::string_view sign;
    int level;          // the higher one binds more
};
// (the longer ones first: "<<" is not "<")
constexpr std::array kOperators{
    Operator{"||", 1}, Operator{"&&", 2}, Operator{"^^", 4}, Operator{"==", 6}, Operator{"!=", 6}, Operator{"<<", 8}, Operator{">>", 8}, Operator{"<=", 7}, Operator{">=", 7},
    Operator{"|", 3}, Operator{"&", 5}, Operator{"<", 7}, Operator{">", 7}, Operator{"+", 9}, Operator{"-", 9}, Operator{"*", 10}, Operator{"/", 10}, Operator{"%", 10},
};

class ConditionReader {
public:
    ConditionReader(std::string_view text, const Questions& questions) : text_(text), questions_(questions) {}

    bool whole() {
        const Value v = binary(1);
        skip();
        if (at_ != text_.size()) wrong();
        if (v.text) misused();
        return v.number != 0;
    }

private:
    [[noreturn]] static void wrong() { throw Failure(1023, "syntax error in expression"); }
    [[noreturn]] static void misused() { throw Failure(1080, "operator and/or operand usage illegal"); }

    void skip() {
        while (at_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[at_])) != 0) ++at_;
    }
    bool take(char c) {
        skip();
        return at_ < text_.size() && text_[at_] == c ? (++at_, true) : false;
    }

    Value binary(int level) {
        Value left = unary();
        for (;;) {
            skip();
            const auto op = std::ranges::find_if(kOperators, [&](const Operator& o) { return text_.substr(at_).starts_with(o.sign); });
            if (op == kOperators.end() || op->level < level) return left;
            at_ += op->sign.size();
            left = Value{combined(left, op->sign, binary(op->level + 1)), std::nullopt};
        }
    }

    static std::int32_t combined(const Value& a, std::string_view sign, const Value& b) {
        if (a.text || b.text) {
            if (!a.text || !b.text || (sign != "==" && sign != "!=")) misused();
            return (*a.text == *b.text) == (sign == "==") ? 1 : 0;
        }
        const std::int64_t x = a.number, y = b.number;
        if ((sign == "/" || sign == "%") && y == 0) throw Failure(1079, "illegal expression : divide by zero");
        if (sign == "||") return x != 0 || y != 0;
        if (sign == "&&") return x != 0 && y != 0;
        if (sign == "==") return x == y;
        if (sign == "!=") return x != y;
        if (sign == "<") return x < y;
        if (sign == ">") return x > y;
        if (sign == "<=") return x <= y;
        if (sign == ">=") return x >= y;
        const std::int64_t n = sign == "|" ? (x | y) : sign == "&" ? (x & y) : sign == "^^" ? (x ^ y) : sign == "<<" ? static_cast<std::int64_t>(static_cast<std::uint64_t>(x) << (y & 31))
                             : sign == ">>" ? x >> (y & 31) : sign == "+" ? x + y : sign == "-" ? x - y : sign == "*" ? x * y : sign == "/" ? x / y : x % y;
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(n)));
    }

    Value unary() {
        if (take('!')) return {number(unary()) == 0 ? 1 : 0, std::nullopt};
        if (take('~')) return {~number(unary()), std::nullopt};
        if (take('-')) return {static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(number(unary()))), std::nullopt};
        if (take('(')) {
            Value v = binary(1);
            if (!take(')')) wrong();
            return v;
        }
        if (take('"')) return {0, up_to('"')};
        if (take('[')) return {questions_.exit_code(up_to(']')), std::nullopt};
        skip();
        std::size_t end = at_;
        while (end < text_.size() && (std::isalnum(static_cast<unsigned char>(text_[end])) != 0 || text_[end] == '_')) ++end;
        const std::string word(text_.substr(at_, end - at_));
        if (word.empty()) wrong();
        at_ = end;
        if (std::isdigit(static_cast<unsigned char>(word[0])) != 0) return {number_of(word), std::nullopt};
        const std::string what = text::lower(word);
        if ((what != "defined" && what != "exist") || !take('(')) wrong();
        std::string name = up_to(')');
        const auto is_space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
        while (!name.empty() && is_space(name.back())) name.pop_back();
        while (!name.empty() && is_space(name.front())) name.erase(0, 1);
        if (name.size() > 1 && name.front() == '"' && name.back() == '"') name = name.substr(1, name.size() - 2);
        return {(what == "defined" ? questions_.is_defined(name) : questions_.exists(name)) ? 1 : 0, std::nullopt};
    }

    static std::int32_t number(const Value& v) {
        if (v.text) misused();
        return v.number;
    }

    static std::int32_t number_of(std::string_view word) {
        int base = 10;
        if (word.size() > 1 && word[0] == '0') {
            base = word[1] == 'x' || word[1] == 'X' ? 16 : 8;
            word.remove_prefix(base == 16 ? 2 : 1);
        }
        std::uint32_t n = 0;
        const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), n, base);
        if (error != std::errc() || end != word.data() + word.size()) wrong();
        return static_cast<std::int32_t>(n);
    }

    std::string up_to(char end) {
        const std::size_t from = at_, to = text_.find(end, at_);
        if (to == std::string_view::npos) throw Failure(1022, std::format("missing terminating character for string/program invocation : '{}'", end));
        at_ = to + 1;
        return std::string(text_.substr(from, to - from));
    }

    std::string_view text_;
    const Questions& questions_;
    std::size_t at_ = 0;
};

}  // namespace

bool is_true(std::string_view text, const Questions& questions) { return ConditionReader(text, questions).whole(); }

}  // namespace cb::build::nmake
