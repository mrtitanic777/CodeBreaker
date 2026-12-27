// operators.cpp -- see operators.hpp.
#include "operators.hpp"

#include <algorithm>

namespace cb::translate::frontends::swift {

Operators::Operators(const std::vector<Token>& list) {
    const auto add = [&](std::string_view names, int level, Side side) {
        while (!names.empty()) {
            const std::size_t end = std::min(names.find(' '), names.size());
            binary_[std::string(names.substr(0, end))] = {level, side};
            names.remove_prefix(std::min(end + 1, names.size()));
        }
    };
    add("||", kOr, Side::Left);
    add("&&", kAnd, Side::Left);
    add("== != === !== < <= > >= ~=", kCompare, Side::Neither);
    add("??", kCoalesce, Side::Right);
    add("... ..<", kRange, Side::Neither);
    add("+ - &+ &- | ^", kAdd, Side::Left);
    add("* / % &* &", kMultiply, Side::Left);
    add("<< >> &<< &>>", kShift, Side::Neither);
    add("+= -= *= /= %= &+= &-= &*= &= |= ^= <<= >>= &<<= &>>=", kAssign, Side::Right);
    groups_ = {{"AssignmentPrecedence", {kAssign, Side::Right}},         {"TernaryPrecedence", {kTernary, Side::Right}},       {"DefaultPrecedence", {kDefaultLevel, Side::Neither}},
               {"LogicalDisjunctionPrecedence", {kOr, Side::Left}},      {"LogicalConjunctionPrecedence", {kAnd, Side::Left}}, {"ComparisonPrecedence", {kCompare, Side::Neither}},
               {"NilCoalescingPrecedence", {kCoalesce, Side::Right}},    {"CastingPrecedence", {kCastLevel, Side::Neither}},   {"RangeFormationPrecedence", {kRange, Side::Neither}},
               {"AdditionPrecedence", {kAdd, Side::Left}},               {"MultiplicationPrecedence", {kMultiply, Side::Left}}, {"BitwiseShiftPrecedence", {kShift, Side::Neither}}};

    const auto is = [&](std::size_t i, std::string_view text) { return i < list.size() && list[i].kind != TokenKind::String && !list[i].quoted && list[i].text == text; };
    // the precedences first: an operator may stand before its own
    int declared = 0;
    for (std::size_t i = 0; i + 1 < list.size(); ++i) {
        if (!is(i, "precedencegroup")) continue;
        Binary b;
        const std::string name = list[i + 1].text;
        for (std::size_t k = i + 2; k < list.size() && !is(k, "}"); ++k) {
            if (!is(k + 1, ":")) continue;
            const std::string& value = list[k + 2 < list.size() ? k + 2 : k].text;
            const auto other = groups_.find(value);
            ++declared;   // (two that name the same neighbour still differ)
            if (is(k, "higherThan") && other != groups_.end()) b.level = other->second.level + 1 + declared % 30;
            else if (is(k, "lowerThan") && other != groups_.end() && b.level == kDefaultLevel) b.level = other->second.level - 1 - declared % 30;
            else if (is(k, "associativity")) b.side = value == "left" ? Side::Left : value == "right" ? Side::Right : Side::Neither;
        }
        groups_[name] = b;
    }
    for (std::size_t i = 1; i + 1 < list.size(); ++i) {
        if (!is(i, "operator") || list[i + 1].kind != TokenKind::Operator) continue;
        const std::string& name = list[i + 1].text;
        if (is(i - 1, "prefix")) prefix_.insert(name);
        else if (is(i - 1, "postfix")) postfix_.insert(name);
        else if (is(i - 1, "infix")) {
            const auto group = is(i + 2, ":") && i + 3 < list.size() ? groups_.find(list[i + 3].text) : groups_.end();
            binary_[name] = group != groups_.end() ? group->second : Binary{};
        }
    }
}

const Operators::Binary* Operators::binary(std::string_view text) const {
    const auto at = binary_.find(text);
    return at == binary_.end() || at->second.level == kAssign ? nullptr : &at->second;
}
bool Operators::assigns(std::string_view text) const {
    const auto at = binary_.find(text);
    return at != binary_.end() && at->second.level == kAssign;
}

}  // namespace cb::translate::frontends::swift
