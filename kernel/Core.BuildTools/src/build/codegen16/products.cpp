#include "build/codegen16/products.hpp"

#include <bit>
#include <cstdint>

namespace cb::build::codegen16 {

std::vector<Doubling> doublings_for(int number) {
    if (number < 3 || number > 15 || std::has_single_bit(static_cast<std::uint32_t>(number))) return {};
    if (number == 15) return {{4, -1}};   // (16 times, less one)
    std::vector<Doubling> steps;
    int times = 0;
    for (int bit = std::bit_width(static_cast<std::uint32_t>(number)) - 2; bit >= 0; --bit) {
        ++times;
        if ((number >> bit & 1) == 0) continue;
        steps.push_back({times, 1});
        times = 0;
    }
    if (times != 0) steps.push_back({times, 0});
    return steps;
}

}  // namespace cb::build::codegen16
