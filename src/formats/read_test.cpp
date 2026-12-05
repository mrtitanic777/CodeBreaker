// Tests of formats/read.hpp's limits on the sizes a file claims.
#include "formats/read.hpp"

#include "core/error.hpp"
#include "core/testing.hpp"

namespace formats = cb::formats;

CB_TEST("formats.read.a_claimed_size_is_held_to_the_ceiling_and_to_what_the_input_can_expand_to", [] {
    CB_CHECK_EQ(formats::claimed_size(1000, 10, 0, "t"), std::uint64_t{1000});                 // no ratio: only the ceiling
    CB_CHECK_EQ(formats::claimed_size(1000, 10, 100, "t"), std::uint64_t{1000});               // within 10 x 100 bytes
    CB_CHECK_THROWS_AS(cb::FormatError, (void)formats::claimed_size(formats::kMaxClaimedBytes + 1, 1 << 20, 0, "t"));
    CB_CHECK_THROWS_AS(cb::FormatError, (void)formats::claimed_size(std::uint64_t{1} << 30, 8, 1000, "t"));   // 8 bytes cannot make a gigabyte
    CB_CHECK_EQ(formats::claimed_size(formats::kMaxClaimedBytes, std::uint64_t{1} << 30, 1000, "t"), formats::kMaxClaimedBytes);
});

CB_TEST("formats.read.a_reservation_follows_the_input_not_the_claim", [] {
    CB_CHECK(formats::reserve_hint(std::uint64_t{1} << 30, 8, 64) < (1u << 20));
    CB_CHECK_EQ(formats::reserve_hint(100, 8, 64), std::size_t{100});
    CB_CHECK(formats::reserve_hint(std::uint64_t{1} << 40, std::uint64_t{1} << 40, 64) <= formats::kMaxClaimedBytes);
});

CB_TEST("formats.read.a_section_is_never_given_more_than_the_section_ceiling", [] {
    CB_CHECK_EQ(formats::section_bytes(4096), std::uint64_t{4096});
    CB_CHECK_EQ(formats::section_bytes(0xFFFFFFFFull), formats::kMaxSectionBytes);
});

CB_TEST("formats.read.the_unchecked_readers_give_each_width_in_each_byte_order", [] {
    const std::uint8_t raw[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0xff};
    const cb::ByteView d(raw, sizeof raw);
    CB_CHECK_EQ(formats::le16(d, 1), std::uint16_t{0x0201});
    CB_CHECK_EQ(formats::be16(d, 1), std::uint16_t{0x0102});
    CB_CHECK_EQ(formats::le32(d, 1), std::uint32_t{0x04030201});
    CB_CHECK_EQ(formats::be32(d, 1), std::uint32_t{0x01020304});
    CB_CHECK_EQ(formats::le64(d, 1), std::uint64_t{0x0807060504030201});
    CB_CHECK_EQ(formats::be64(d, 1), std::uint64_t{0x0102030405060708});
    CB_CHECK_EQ(formats::be32(d, 6), std::uint32_t{0x060708ff});   // (a high top byte stays unsigned)
    CB_CHECK_EQ(formats::le32(d, 6), std::uint32_t{0xff080706});
});
