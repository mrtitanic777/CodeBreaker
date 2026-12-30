// What stops NMAKE, with its number.
#pragma once

#include <format>
#include <stdexcept>
#include <string>

namespace cb::build::nmake {

struct Failure : std::runtime_error {
    Failure(int number, const std::string& text, std::string place = {}) : std::runtime_error(text), number(number), place(std::move(place)) {}
    int number;
    std::string place;      // "a.mak(3)"; empty: the program itself

    std::string line() const { return std::format("{} : fatal error U{}: {}\nStop.\n", place.empty() ? "NMAKE" : place, number, what()); }
};

}  // namespace cb::build::nmake
