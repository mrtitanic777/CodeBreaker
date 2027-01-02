// Tests of formats/lzma.hpp and formats/tiano.hpp. The LZMA data was made with Python's lzma (the LZMA SDK's encoder and its x86 filter);
// the EFI stream is written out by hand from the specification.
#include <string>
#include <vector>

#include "core/error.hpp"
#include "core/testing.hpp"
#include "formats/lzma.hpp"
#include "formats/tiano.hpp"

namespace {

using namespace cb;
using namespace cb::formats;

Bytes from_hex(std::string_view s) {
    Bytes out;
    for (std::size_t k = 0; k + 1 < s.size(); k += 2) out.push_back(static_cast<std::uint8_t>(std::stoul(std::string(s.substr(k, 2)), nullptr, 16)));
    return out;
}

}  // namespace

CB_TEST("formats.lzma.a_stream_with_its_header", [] {
    const Bytes packed = from_hex("5d00100000a80000000000000000319849ee3781a7ce14038205030ae89ef0d4606ee50b9516c5a9e900a6bffff1b60c00");
    std::string text;
    for (int k = 0; k < 6; ++k) text += "call it, and call it again; ";
    CB_CHECK_EQ(std::string(as_text(lzma::decompress_with_header(packed))), text);
    Bytes more = packed;
    more.resize(more.size() + 5);   // (what lies behind it is not looked at)
    CB_CHECK_EQ(lzma::decompress_with_header(more).size(), text.size());
    CB_CHECK_THROWS_AS(FormatError, (void)lzma::decompress_with_header(ByteView(packed).first(20)));
    CB_CHECK_THROWS_AS(FormatError, (void)lzma::decompress_with_header(ByteView(packed).first(12)));
    more[0] = 225;
    CB_CHECK_THROWS_AS(FormatError, (void)lzma::decompress_with_header(more));
    more = packed;
    for (std::size_t k = 5; k < 13; ++k) more[k] = 0xFF;
    CB_CHECK_THROWS_AS(FormatError, (void)lzma::decompress_with_header(more));
});

CB_TEST("formats.lzma.packed_and_unpacked_again", [] {
    std::uint32_t seed = 12345;
    const auto random = [&seed] { return seed = seed * 1664525 + 1013904223, seed >> 16; };
    std::vector<Bytes> cases = {{}, {7}, {7, 7}, {1, 2, 3}, Bytes(70000, 0)};
    for (const std::uint32_t kinds : {2u, 5u, 256u}) {   // noise of few and of many values
        Bytes b;
        for (int k = 0; k < 40000; ++k) b.push_back(static_cast<std::uint8_t>(random() % kinds));
        cases.push_back(std::move(b));
    }
    Bytes mixed;   // pieces that come again, near and far, with a byte changed here and there
    while (mixed.size() < 400000) {
        const std::size_t length = 1 + random() % 600;
        if (mixed.size() < 1000 || random() % 4 == 0) {
            for (std::size_t k = 0; k < length; ++k) mixed.push_back(static_cast<std::uint8_t>(random() % 40));
        } else {
            const std::size_t from = (std::size_t{random()} << 16 | random()) % mixed.size();
            for (std::size_t k = 0; k < length; ++k) mixed.push_back(mixed[from + k]);
            mixed.back() = static_cast<std::uint8_t>(random());
        }
    }
    cases.push_back(mixed);
    for (const Bytes& data : cases)
        for (const lzma::Properties p : {lzma::Properties{}, lzma::Properties{0, 2, 4}, lzma::Properties{8, 0, 0}})
            for (const std::uint32_t dictionary : {1u << 12, 1u << 24}) CB_CHECK(lzma::decompress_with_header(lzma::compress_with_header(data, dictionary, p)) == data);
    CB_CHECK(lzma::compress_with_header(Bytes(70000, 0)).size() < 100);
    CB_CHECK(lzma::compress_with_header(mixed).size() < mixed.size() / 4);
    CB_CHECK_THROWS_AS(FormatError, (void)lzma::compress_with_header(mixed, 1u << 16, {9, 0, 0}));
});

CB_TEST("formats.lzma.the_x86_filter_undone", [] {
    Bytes code = from_hex("5589e5e818000000e9fdffffffe8fa0000ffe800e90000c3909090909090909090e8210000000f84e82de8ffffe9320000ffc39090");
    lzma::unfilter_x86(code);
    CB_CHECK(code == from_hex("5589e5e810000000e9f0ffffffe8e80000ffe8e9e80000c3909090909090909090e8fbffffff0f84e800e8ffffe9000000ffc39090"));
    Bytes noise = from_hex("9000010001010190e8ffe901e8fae800ffe9ff90e890e90302e9ff00e9ffe9e8e99090ffe9e9e8e8e9e9e9e90000e9900101e92002e9ff00e800ffe9"
    "2901e800009090e8d8010100e84d0000ff0100e9ffff01e9e859e80100ffe8efff00ff90e8ffe801e990e953eaff0090009000ffe805020000e879e9"
    "e900909000e900000190e887010000e9e801e9010100ffe901e87e9190ffe88402900000ff01ffe9");   // (nothing but the bytes the filter looks at)
    lzma::unfilter_x86(noise);
    CB_CHECK(noise == from_hex("9000010001010190e8ffe901e8e9e800ffe9ff90e890e9e801e9ff00e9ffe9e8e99090ffe9e9e8e8e9e9e9e90000e9900101e9e901e9ff00e800ffe9"
    "e900e800009090e890010100e8000000ff0100e9ffff01e9e800e80100ffe890ff00ff90e8ffe801e990e9e8e9ff0090009000ffe890010000e8ffe8"
    "e900909000e900000190e800010000e9e801e9010100ffe901e8e89090ffe8e901900000ff01ffe9"));
});

CB_TEST("formats.tiano.a_block_with_a_match", [] {
    // the block's 3 symbols: 'a', 'a', and 3 bytes from 1 back
    Bytes packed = {10, 0, 0, 0, 5, 0, 0, 0};
    append(packed, from_hex("00032048301c9ad14002"));
    CB_CHECK_EQ(std::string(as_text(tiano::decompress(packed))), std::string("aaaaa"));
    CB_CHECK_EQ(std::string(as_text(tiano::decompress(packed, tiano::Variant::Efi))), std::string("aaaaa"));
    CB_CHECK_THROWS_AS(FormatError, (void)tiano::decompress(ByteView(packed).first(packed.size() - 1)));
    packed[4] = 4;   // (the match is longer than the output)
    CB_CHECK_THROWS_AS(FormatError, (void)tiano::decompress(packed));
    packed[4] = 200;
    CB_CHECK_THROWS_AS(FormatError, (void)tiano::decompress(packed));
});
