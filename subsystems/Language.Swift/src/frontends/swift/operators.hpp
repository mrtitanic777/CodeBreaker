// translate/frontends/swift/operators.hpp -- how the operators of a file group: Swift's own and those the file declares.
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "translate/frontends/swift/lexer.hpp"

namespace cb::translate::frontends::swift {

// How Swift groups its binary operators: a higher level holds tighter. A precedence a program declares lies between two of these.
enum Level : int {
    kNoLevel = 0,
    kAssign = 64,
    kTernary = 128,
    kDefaultLevel = 192,
    kOr = 256,
    kAnd = 320,
    kCompare = 384,
    kCoalesce = 448,
    kCastLevel = 512,
    kRange = 576,
    kAdd = 640,
    kMultiply = 704,
    kShift = 768
};
enum class Side : std::uint8_t { Left, Right, Neither };

class Operators {
public:
    struct Binary {
        int level = kDefaultLevel;
        Side side = Side::Neither;
    };
    // `list`: a file's tokens. Its `infix operator`, `prefix operator` and `precedencegroup` hold for all of it, wherever they stand.
    explicit Operators(const std::vector<Token>& list);

    const Binary* binary(std::string_view text) const;   // null: there is none
    bool assigns(std::string_view text) const;           // `+=` and its like
    bool prefix(std::string_view text) const { return prefix_.contains(text); }
    bool postfix(std::string_view text) const { return postfix_.contains(text); }

private:
    std::map<std::string, Binary, std::less<>> binary_;
    std::map<std::string, Binary, std::less<>> groups_;
    std::set<std::string, std::less<>> prefix_, postfix_;
};

}  // namespace cb::translate::frontends::swift
