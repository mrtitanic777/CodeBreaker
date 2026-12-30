// What ends a link.
#pragma once

#include <format>
#include <stdexcept>
#include <string>
#include <utility>

namespace cb::build::linking {

class Fault : public std::runtime_error {
public:
    Fault(int number, const std::string& text) : std::runtime_error(text), number_(number) {}
    int number() const { return number_; }

private:
    int number_;
};

// The numbers are those that CodeBreaker's callers know.
namespace fault {
inline constexpr int kNoLibrary = 1008, kOwnSymbolImported = 1171, kNotFound = 2008, kBadObject = 2010, kNoResource = 3008, kMixedSizes = 2064, kGroupTooLarge = 2020, kTooLarge = 2021, kRedefined = 2027, kUndefined = 2028, kNoExport = 2044, kNotNear = 2052, kTwoStarts = 2166, kTooFar = 2030, kNotFlat = 2063, kNotInFrame = 2083, kNoComStart = 2086, kComTooLarge = 2089, kUnknownDirective = 3033, kNotSupported = 3099, kTooMuchData = 3173;
}

}  // namespace cb::build::linking
