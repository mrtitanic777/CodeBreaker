// The cache inside the kernel: what its callers cannot see. Its behaviour is tested through them (Core.Base's cache_test.cpp).
#include "cache/result_cache.hpp"

#include "core/testing.hpp"

namespace {

namespace cache = cb::cache;
using cb::Bytes;

Bytes pattern(std::size_t n, std::uint32_t seed) {
    Bytes out(n);
    std::uint32_t x = seed * 2654435761u + 1;
    for (auto& b : out) {
        x = x * 1664525u + 1013904223u;
        b = static_cast<std::uint8_t>(x >> 24);
    }
    return out;
}

// ---- the envelope's checksum ---------------------------------------------------------------------------------

CB_TEST("cache.result_cache.checksum_is_crc32c_in_hardware_and_in_tables", [] {
    const std::string check = "123456789";
    CB_CHECK_EQ(cache::entry_checksum(cb::as_bytes(check)), std::uint32_t{0xE3069283});
    CB_CHECK_EQ(cache::entry_checksum_portable(cb::as_bytes(check)), std::uint32_t{0xE3069283});
    CB_CHECK_EQ(cache::entry_checksum({}), std::uint32_t{0});
    for (std::size_t n : {1u, 7u, 8u, 9u, 15u, 16u, 17u, 100u, 4097u}) {
        const Bytes data = pattern(n, static_cast<std::uint32_t>(n));
        CB_CHECK_EQ(cache::entry_checksum(data), cache::entry_checksum_portable(data));
    }
});

}  // namespace
