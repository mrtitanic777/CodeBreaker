// emulate/run_end.hpp -- how a CPU's run ended, as every CPU of emulate/ says it: it returned, it stopped (a fault: an opcode
// with no meaning, a halt), or it reached the step limit; and the exit text the run record carries for it.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cb::emulate {

enum class End : std::uint8_t { Return, Stopped, Limit };

// "return" | "stopped: <why>" | "limit"
inline std::string exit_text(End end, std::string_view why) {
    switch (end) {
        case End::Return: return "return";
        case End::Stopped: return "stopped: " + std::string(why);
        case End::Limit: break;
    }
    return "limit";
}

// ... `why` being the fault's text(), or `none` when the run stopped without one
template <class F> std::string exit_text(End end, const std::optional<F>& fault, std::string_view none) {
    return exit_text(end, end == End::Stopped && fault ? fault->text() : std::string(none));
}

}  // namespace cb::emulate
