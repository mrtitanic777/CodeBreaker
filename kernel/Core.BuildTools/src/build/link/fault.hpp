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

// Warnings have the numbers that the directive `disable` takes: files of directives name them. The numbers of errors are never shown.
namespace fault {
inline constexpr int kNoLibrary = 1008, kOwnSymbolImported = 1171;
inline constexpr int kFirstError = 5001;
enum Error : int {
    kNotFound = kFirstError, kBadObject, kNoResource, kMixedSizes, kGroupTooLarge, kTooLarge, kRedefined, kUndefined, kNoExport, kNotNear, kTwoStarts, kTooFar, kNotFlat,
    kNotInFrame, kNoComStart, kComTooLarge, kUnknownDirective, kNotSupported, kTooMuchData, kNotOneExport,
};
}

}  // namespace cb::build::linking
