// /EXEPACK: a program is packed, and unpacked again here as the program that stands in it does it.
#include "build/front/exe_packing.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/testing.hpp"

namespace {

using Bytes = std::vector<std::uint8_t>;
using cb::build::front::pack_program;
using cb::build::front::Packing;

constexpr std::size_t kHeaderSize = 512;

std::size_t word(const Bytes& b, std::size_t at) { return b.at(at) | static_cast<std::size_t>(b.at(at + 1)) << 8; }

// The words of the header: the last sector's size, sectors, relocations, paragraphs of the header, least, most, SS, SP, 0, IP, CS, the table.
Bytes program(const Bytes& image, const std::vector<std::size_t>& relocated = {}) {
    Bytes out{'M', 'Z'};
    const auto put = [&](std::size_t v) {
        out.push_back(static_cast<std::uint8_t>(v));
        out.push_back(static_cast<std::uint8_t>(v >> 8));
    };
    const std::size_t size = kHeaderSize + image.size();
    for (const std::size_t v : {size % 512, (size + 511) / 512, relocated.size(), kHeaderSize / 16, std::size_t{16}, std::size_t{0xFFFF}, std::size_t{3}, std::size_t{0x200}, std::size_t{0}, std::size_t{5}, std::size_t{1}, std::size_t{0x1E}, std::size_t{0}, std::size_t{1}}) put(v);
    for (const std::size_t at : relocated) {
        const std::size_t segment = std::min<std::size_t>(at / 16, 0xFFFF);
        put(at - 16 * segment);
        put(segment);
    }
    out.resize(kHeaderSize);
    out.insert(out.end(), image.begin(), image.end());
    return out;
}

// What a packed program is in memory when it has unpacked itself; in place, so that a byte that is needed later may not be written over.
Bytes unpacked(const Bytes& file) {
    const std::size_t code = 16 * word(file, 22), dest = 16 * word(file, kHeaderSize + code + 12);
    Bytes memory(file.begin() + kHeaderSize, file.end());
    memory.resize(std::max(memory.size(), dest));
    std::size_t from = code, to = dest;
    while (memory.at(from - 1) == 0xFF) --from;
    for (bool is_last = false; !is_last;) {
        const std::uint8_t what = memory.at(--from);
        from -= 2;
        const std::size_t count = word(memory, from);
        is_last = (what & 1) != 0;
        CB_CHECK((what & 0xFE) == 0xB0 || (what & 0xFE) == 0xB2);
        CB_CHECK(count <= 0xFFE0);
        const std::uint8_t value = (what & 0xFE) == 0xB0 ? memory.at(--from) : std::uint8_t{0};
        for (std::size_t i = 0; i < count; ++i) memory.at(--to) = (what & 0xFE) == 0xB0 ? value : memory.at(--from);
        CB_CHECK(to >= from);
    }
    CB_CHECK_EQ(to, from);
    memory.resize(dest);
    return memory;
}

Bytes noise(std::size_t size) {
    Bytes out;
    for (std::uint32_t i = 0, v = 7; i < size; ++i) out.push_back(static_cast<std::uint8_t>((v = v * 1103515245u + 12345u) >> 16));
    return out;
}
Bytes joined(const std::vector<Bytes>& parts) {
    Bytes out;
    for (const Bytes& p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}

}  // namespace

CB_TEST("front_exe_packing.it_unpacks_to_what_it_was", [] {
    for (const Bytes& image : {joined({noise(20), Bytes(300)}), joined({Bytes(300, 0x90), noise(33)}), joined({noise(100), Bytes(70000), noise(70000), Bytes(9), noise(3), Bytes(140000, 0xFF)}), Bytes(200000),
                               joined({noise(9), Bytes(90), noise(65505), Bytes(8), noise(3), Bytes(8), noise(3)})}) {
        Bytes file = program(image);
        CB_CHECK(pack_program(file) == Packing::Done);
        const Bytes again = unpacked(file);
        CB_CHECK(again.size() >= image.size() && std::equal(image.begin(), image.end(), again.begin()));
    }
});

CB_TEST("front_exe_packing.what_the_program_needs_to_begin", [] {
    const Bytes image = joined({noise(20), Bytes(70000)});
    Bytes file = program(image, {2, 6, 0x10004});
    file.insert(file.end(), {'N', 'B'});                                    // (for debuggers: it stays behind the program)
    CB_CHECK(pack_program(file) == Packing::Done);
    CB_CHECK_EQ(word(file, 6), std::size_t{0});
    CB_CHECK_EQ(word(file, 20), std::size_t{16});
    const std::size_t head = kHeaderSize + 16 * word(file, 22), size = word(file, head + 6);
    CB_CHECK_EQ(word(file, head), std::size_t{5});
    CB_CHECK_EQ(word(file, head + 2), std::size_t{1});
    CB_CHECK_EQ(word(file, head + 8), std::size_t{0x200});
    CB_CHECK_EQ(word(file, head + 10), std::size_t{3});
    CB_CHECK_EQ(head + size + 2, file.size());
    CB_CHECK_EQ(file.back(), std::uint8_t{'B'});
    // The lists of places: two in the first 64 KB, one in the second.
    const Bytes lists{2, 0, 2, 0, 6, 0, 1, 0, 4, 0};
    const auto block = file.begin() + static_cast<std::ptrdiff_t>(head);
    CB_CHECK(std::search(block, file.end(), lists.begin(), lists.end()) != file.end());
    // Its stack is above everything, and there is memory for it.
    const std::size_t paragraphs = (file.size() - 2 - kHeaderSize) / 16;
    CB_CHECK(word(file, 14) >= word(file, head + 12) + size / 16);
    CB_CHECK(paragraphs + word(file, 10) >= word(file, 14) + word(file, 16) / 16);
});

// (LINK 5.60: 51 bytes less than the program, in whole paragraphs)
CB_TEST("front_exe_packing.what_is_left_as_it_is", [] {
    Bytes same = program(joined({Bytes{1, 2, 3, 4, 5, 6}, Bytes(60)}));
    const Bytes before = same;
    CB_CHECK(pack_program(same) == Packing::NothingWon);
    CB_CHECK(same == before);
    Bytes one_more = program(joined({Bytes{1, 2, 3, 4, 5, 6}, Bytes(61)}));
    CB_CHECK(pack_program(one_more) == Packing::Done);
    Bytes text{'t', 'e', 'x', 't'};
    CB_CHECK(pack_program(text) == Packing::NotForDos);
    // A place at 1 MB or above is none that DOS can reach, however large the file is.
    const Bytes large(0x100020);
    Bytes beyond = program(large, {0xFFFFE, 0x100000});
    CB_CHECK(pack_program(beyond) == Packing::NotForDos);
    Bytes across = program(large, {0xFFFFF});
    CB_CHECK(pack_program(across) == Packing::NotForDos);
    Bytes windows = program(joined({Bytes{1}, Bytes(500)}));
    windows[24] = 0x40;
    windows[0x3C] = 0x80;
    windows[0x80] = 'N';
    windows[0x81] = 'E';
    CB_CHECK(pack_program(windows) == Packing::NotForDos);
});
