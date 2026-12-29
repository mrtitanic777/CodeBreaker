// A product with a number for speed: the steps of LEA, SHL, ADD and SUB it is made of.
#pragma once

#include <cstdint>
#include <vector>

namespace cb::build::codegen32 {

// What is done with the product so far; the first of them has the multiplied value itself.
struct ProductStep {
    enum class Kind : std::uint8_t {
        Shift,       // by `count`
        Times,       // `count` (3, 5 or 9) times itself
        Add,         // `count` (2, 4 or 8) times itself and the multiplied value
        PlusOne,     // and the multiplied value
        LessOne,     // less the multiplied value
    };
    Kind kind;
    int count = 0;
};

// The fewest steps, first to last. Empty: a multiplication is as good.
std::vector<ProductStep> steps_of_product(std::uint32_t times);

}  // namespace cb::build::codegen32
