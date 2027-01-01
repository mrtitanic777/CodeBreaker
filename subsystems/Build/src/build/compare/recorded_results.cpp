// recorded_results.cpp -- see recorded_results.hpp.
#include "build/compare/recorded_results.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

#include "core/bytes.hpp"
#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::build::compare {

namespace {

std::string key_of(std::string_view program) {
    const auto digest = crypto::sha256(as_bytes(program));
    return crypto::to_hex(ByteView(digest.data(), digest.size())).substr(0, 16);
}

// By RecordedResults::From.
constexpr std::array<std::string_view, 4> kFrom = {"both", "watcom", "microsoft", "own"};

// What the file says of itself: above all, where its numbers come from.
constexpr std::string_view kHead =
    "# What the programs of the tests give when they run (build/compare/recorded_results.hpp).\n"
    "# One program a line: 16 digits that stand for its text, where its numbers come from, and the numbers, all in base 16.\n"
    "#   both    Open Watcom's compiler and one of Microsoft's (1.52c for 16 bits, Visual C++ 2.0 for 32) made programs that gave these same numbers.\n"
    "#   watcom  Microsoft's compilers refuse this C or pass over its #pragma aux. The numbers are those of Open Watcom's program, and our own compiler's without\n"
    "#           optimization gave the same. No compiler of Microsoft's has confirmed them.\n"
    "#   microsoft  One of Microsoft's compilers and our own, both without optimization, made programs that gave these same numbers.\n"
    "#   own     Microsoft's compilers do not take this C. Our own compiler gave the numbers without optimization: no other one has confirmed them.\n";

}  // namespace

RecordedResults::RecordedResults(std::filesystem::path file) : file_(std::move(file)) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file_, ec)) return;
    const std::string all = fs::read_text(file_);
    for (const std::string_view line : text::lines(all)) {
        const auto words = text::split_ws(line);
        if (words.empty() || words[0].starts_with('#')) continue;
        const auto from = words.size() < 3 ? kFrom.end() : std::ranges::find(kFrom, words[1]);
        if (from == kFrom.end()) throw Error("not a line of recorded results: " + std::string(line));
        Entry entry{static_cast<From>(from - kFrom.begin()), {}};
        for (std::size_t i = 2; i < words.size(); ++i) {
            const auto number = text::parse_int<std::uint32_t>(words[i], 16);
            if (!number) throw Error("not a number in the recorded results: " + std::string(words[i]));
            entry.numbers.push_back(*number);
        }
        entries_.insert_or_assign(std::string(words[0]), std::move(entry));
    }
}

std::optional<std::vector<std::uint32_t>> RecordedResults::of(std::string_view program) const {
    const std::lock_guard lock(use_);
    const auto at = entries_.find(key_of(program));
    if (at == entries_.end()) return std::nullopt;
    return at->second.numbers;
}

void RecordedResults::add(std::string_view program, From from, std::span<const std::uint32_t> numbers) {
    const std::lock_guard lock(use_);
    const auto [at, is_new] = entries_.try_emplace(key_of(program), Entry{from, {numbers.begin(), numbers.end()}});
    if (!is_new) {
        if (at->second.numbers != std::vector<std::uint32_t>(numbers.begin(), numbers.end())) throw Error("a program gives other numbers than those recorded: " + at->first);
        return;
    }
    std::string out(kHead);
    for (const auto& [key, entry] : entries_) {
        out += std::format("{} {}", key, kFrom[static_cast<std::size_t>(entry.from)]);
        for (const std::uint32_t v : entry.numbers) out += std::format(" {:x}", v);
        out += "\n";
    }
    fs::write_text(file_, out);
}

}  // namespace cb::build::compare
