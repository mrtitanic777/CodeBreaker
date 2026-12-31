// build/compare/recorded_results.hpp -- what the programs of the tests give, as numbers in a file: where Open Watcom's compiler and one of Microsoft's agreed
// on it, neither has to be there to judge ours. A program is found by its text, so one that has changed has no record until it is made anew.
//
//     const RecordedResults right(testing::data_path("build/testdata/compiler_results.txt"));
//     if (const auto numbers = right.of(text)) ...
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cb::build::compare {

class RecordedResults {
public:
    // Who gave these numbers: both, or Open Watcom's with ours beside it, for C that Microsoft's compilers do not take.
    enum class From : std::uint8_t { Both, OpenWatcom };

    // One program a line: 16 digits that stand for its text, who gave the numbers (`both` or `watcom`), and the numbers, all in base 16.
    explicit RecordedResults(std::filesystem::path file);

    std::optional<std::vector<std::uint32_t>> of(std::string_view program) const;
    // Adds a program, or leaves the file as it is when the same is there. Throws Error at other numbers for the same program.
    void add(std::string_view program, From from, std::span<const std::uint32_t> numbers);

private:
    struct Entry {
        From from = From::Both;
        std::vector<std::uint32_t> numbers;
    };
    std::filesystem::path file_;
    mutable std::mutex use_;
    std::map<std::string, Entry, std::less<>> entries_;
};

}  // namespace cb::build::compare
