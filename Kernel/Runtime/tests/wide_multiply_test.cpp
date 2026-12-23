#include "core/wide_multiply.hpp"

#include "core/testing.hpp"

namespace {

struct Product {
    std::uint64_t a, b, high, low;
};

}  // namespace

CB_TEST("core.wide_multiply.the_full_product", [] {
    const Product products[] = {
        {0, 5, 0, 0},
        {3, 7, 0, 21},
        {0xFFFFFFFFull, 0xFFFFFFFFull, 0, 0xFFFFFFFE00000001ull},
        {0x100000000ull, 0x100000000ull, 1, 0},
        {0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFEull, 1},
        {0x123456789ABCDEF0ull, 0x0FEDCBA987654321ull, 0x0121FA00AD77D742ull, 0x2236D88FE5618CF0ull},
    };
    for (const Product& p : products) {
        std::uint64_t high = 0;
        CB_CHECK_EQ(cb::multiply_64x64(p.a, p.b, &high), p.low);
        CB_CHECK_EQ(high, p.high);
    }
});
