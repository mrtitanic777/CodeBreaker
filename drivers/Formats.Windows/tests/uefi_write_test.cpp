// Tests of formats/uefi_write.hpp on firmware made for them (uefi_test_image.hpp).
#include "formats/uefi_write.hpp"

#include <algorithm>
#include <string>

#include "core/error.hpp"
#include "core/testing.hpp"
#include "formats/lzma.hpp"
#include "formats/uefi_test_image.hpp"

namespace {

using namespace cb;
using namespace cb::formats;
using namespace cb::formats::uefi_test;

constexpr std::string_view kLzma = "ee4e5898-3914-4259-9d6e-dc7bd79403cf";
constexpr std::string_view kOther = "66666666-2222-3333-4444-555555555555", kThird = "77777777-2222-3333-4444-555555555555";

Bytes noise(std::size_t size, std::uint32_t seed = 1) {
    Bytes b;
    for (std::size_t k = 0; k < size; ++k) b.push_back(static_cast<std::uint8_t>((seed = seed * 1664525 + 1013904223) >> 24));
    return b;
}

const uefi::Node* leaf(const std::vector<uefi::Node>& nodes, const Bytes& data) {
    for (const uefi::Node& n : nodes) {
        if (n.place && n.data == data) return &n;
        if (const uefi::Node* found = leaf(n.children, data)) return found;
    }
    return nullptr;
}
uefi::Place place_of(const Bytes& chip, const Bytes& data) {
    const uefi::Image image = uefi::read(chip);
    const uefi::Node* n = leaf(image.nodes, data);
    CB_CHECK(n != nullptr);
    return n->place.value();
}
bool holds(const Bytes& chip, const Bytes& data) {
    const uefi::Image image = uefi::read(chip);
    return leaf(image.nodes, data) != nullptr;
}

// Two files of data in a volume, packed with LZMA in a volume of 8000h, with a third file behind it when `behind`.
Bytes packed_chip(const Bytes& first, const Bytes& second, bool behind = false) {
    Bytes aligned = file(kOther, 0x02, section(0x19, second), true);
    aligned[19] |= 2 << 3;   // (its data at a multiple of 128)
    aligned[16] = static_cast<std::uint8_t>(aligned[16] - (2 << 3));
    const std::size_t at = (72 + 24 + 4 + first.size() + 7) / 8 * 8, want = (at + 24 + 127) / 128 * 128 - 24;
    const Bytes gap((want >= at + 24 ? want : want + 128) - at - 24, 0xFF);
    const Bytes inner = volume({file(kDriver, 0x02, section(0x19, first)), file("ffffffff-ffff-ffff-ffff-ffffffffffff", 0xF0, gap), aligned}, 0x1000);
    const Bytes outer = file(kThird, 0x0B, guided(kLzma, lzma::compress_with_header(sections({section(0x19, Bytes(8, 0)), section(0x17, inner)}))));
    return behind ? volume({outer, file(kPicture, 0x02, section(0x19, noise(64, 9)))}, 0x8000) : volume({outer}, 0x8000);
}

}  // namespace

CB_TEST("formats.uefi_write.nothing_changed_is_the_same_image", [] {
    const Bytes chip = image();
    CB_CHECK(uefi::rewrite(chip, {}).image == chip);
    // each part put back as it is: everything is packed and checked again, and only packed data may come out with other bytes
    const uefi::Image read = uefi::read(chip);
    for (const uefi::Program& p : read.programs) CB_CHECK_EQ(uefi::read(uefi::rewrite(chip, {{p.place.value(), p.data}}).image).problems, read.problems);
});

CB_TEST("formats.uefi_write.a_program_in_a_packed_volume", [] {
    const Bytes chip = image();
    const uefi::Image before = uefi::read(chip);
    for (std::size_t k = 0; k < before.programs.size(); ++k) {   // (one PE, one TE)
        Bytes changed = before.programs[k].data;
        changed[0x200] ^= 0x55;   // (its code)
        const uefi::Rewritten made = uefi::rewrite(chip, {{before.programs[k].place.value(), changed}});
        CB_CHECK_EQ(made.image.size(), chip.size());
        const uefi::Image after = uefi::read(made.image);
        CB_CHECK_EQ(after.problems, before.problems);
        for (std::size_t j = 0; j < before.programs.size(); ++j) CB_CHECK(after.programs[j].data == (j == k ? changed : before.programs[j].data));
    }
    // a TE program has no room for other PE headers, or another size
    const auto te = std::ranges::find_if(before.programs, &uefi::Program::from_te);
    CB_CHECK(te != before.programs.end());
    Bytes longer = te->data;
    longer.resize(longer.size() + 16);
    CB_CHECK_THROWS_AS(UnsupportedError, (void)uefi::rewrite(chip, {{te->place.value(), longer}}));
});

CB_TEST("formats.uefi_write.a_part_grows_and_shrinks", [] {
    const Bytes first = noise(300), second = noise(500, 2);
    for (const bool behind : {false, true}) {
        const Bytes chip = packed_chip(first, second, behind);
        CB_CHECK_EQ(uefi::read(chip).problems, 0u);
        for (const std::size_t size : {10u, 299u, 301u, 1000u, 6000u}) {   // (6000: the volume inside must grow as well)
            const Bytes changed = noise(size, 3);
            if (behind && size == 301) continue;   // (one byte more may find room before the next multiple of 8)
            if (behind && size >= 300) {   // the file behind it keeps its address, so there is no room
                CB_CHECK_THROWS_AS(FormatError, (void)uefi::rewrite(chip, {{place_of(chip, first), changed}}));
                continue;
            }
            const Bytes made = uefi::rewrite(chip, {{place_of(chip, first), changed}}).image;
            CB_CHECK_EQ(made.size(), chip.size());
            CB_CHECK_EQ(uefi::read(made).problems, 0u);
            CB_CHECK(holds(made, changed) && holds(made, second) && !holds(made, first));
            CB_CHECK_EQ((place_of(made, second).from - 4 - 16) % 128, 0u);   // (the volume begins 16 bytes in, a section's head is before the data)
            if (behind) CB_CHECK_EQ(place_of(made, noise(64, 9)).from, place_of(chip, noise(64, 9)).from);
        }
        // two at once, one longer and one shorter
        if (!behind) {
            const Bytes a = noise(700, 4), b = noise(20, 5);
            const Bytes made = uefi::rewrite(chip, {{place_of(chip, second), b}, {place_of(chip, first), a}}).image;
            CB_CHECK(holds(made, a) && holds(made, b));
        }
    }
});

CB_TEST("formats.uefi_write.what_cannot_be_done_is_refused", [] {
    const Bytes first = noise(300);
    const Bytes chip = packed_chip(first, noise(500, 2));
    CB_CHECK_THROWS_AS(FormatError, (void)uefi::rewrite(chip, {{place_of(chip, first), noise(40000, 7)}}));   // more than the chip has
    uefi::Place wrong = place_of(chip, first);
    ++wrong.from;
    CB_CHECK_THROWS_AS(FormatError, (void)uefi::rewrite(chip, {{wrong, first}}));
    CB_CHECK_THROWS_AS(UnsupportedError, (void)uefi::rewrite(chip, {{place_of(chip, first), {}}}));
    // a store of variables keeps its size
    const Bytes whole = image();
    Bytes store = variables();
    const uefi::Place at = place_of(whole, store);
    store.push_back(0);
    CB_CHECK_THROWS_AS(UnsupportedError, (void)uefi::rewrite(whole, {{at, store}}));
});
