#include "toolchain/microsoft_switches.hpp"

#include <algorithm>

#include "core/text.hpp"

namespace cb::toolchain {

namespace {
// Whether a memory model (/AMw, /Alfu) ends in one of these letters.
bool model_ends_in(std::string_view microsoft_switches, std::string_view letters) {
    return std::ranges::any_of(text::split_ws(microsoft_switches), [&](std::string_view word) {
        return word.size() >= 3 && word.size() <= 5 && (word[0] == '/' || word[0] == '-') && word[1] == 'A' && letters.find(word.back()) != std::string_view::npos;
    });
}
}  // namespace

bool has_own_stack_segment(std::string_view microsoft_switches) { return model_ends_in(microsoft_switches, "wu"); }
bool loads_data_segment(std::string_view microsoft_switches) { return model_ends_in(microsoft_switches, "u"); }

}  // namespace cb::toolchain
