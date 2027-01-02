// formats/tiano.cpp -- see tiano.hpp.
#include "formats/tiano.hpp"

#include <array>
#include <cstdint>
#include <format>
#include <span>
#include <string_view>

#include "core/error.hpp"
#include "formats/read.hpp"

namespace cb::formats::tiano {

namespace {

constexpr std::string_view kReader = "tiano";
constexpr std::size_t kHeader = 8;
constexpr unsigned kLongest = 16;            // bits of a code
constexpr unsigned kCharCodes = 510;         // 256 bytes, and the lengths 3 to 256
constexpr unsigned kLengthCodes = 19;        // the code lengths of the character codes, themselves coded
constexpr unsigned kPositionCodes = 31;

class BitReader {
public:
    explicit BitReader(ByteView src) : src_(src) {}
    std::uint32_t bits(unsigned n) {
        std::uint32_t v = 0;
        for (; n > 0; --n) v = v << 1 | bit();
        return v;
    }
    std::uint32_t bit() {
        const std::size_t byte = at_ >> 3;
        if (byte >= src_.size()) throw TruncatedError(kReader, kHeader + byte, 1, 0);
        const std::uint32_t v = src_[byte] >> (7 - (at_ & 7)) & 1;
        ++at_;
        return v;
    }
    std::size_t bytes_read() const { return (at_ + 7) >> 3; }

private:
    ByteView src_;
    std::size_t at_ = 0;
};

// A canonical Huffman code: shorter codes first, equal lengths in the symbols' order.
class Code {
public:
    void only(std::uint32_t symbol) {   // (a code of one symbol takes no bits)
        single_ = true;
        symbols_[0] = static_cast<std::uint16_t>(symbol);
    }
    void build(std::span<const std::uint8_t> lengths, std::size_t where) {
        single_ = false;
        count_.fill(0);
        for (const std::uint8_t n : lengths) ++count_[n];
        count_[0] = 0;
        std::uint32_t room = 1;
        std::array<std::uint32_t, kLongest + 2> start{};
        for (unsigned n = 1; n <= kLongest; ++n) {
            room <<= 1;
            if (count_[n] > room) throw FormatError(kReader, where, "more codes than their lengths allow");
            room -= count_[n];
            start[n + 1] = start[n] + count_[n];
        }
        if (room != 0) throw FormatError(kReader, where, "code lengths that leave codes without a symbol");
        for (std::size_t s = 0; s < lengths.size(); ++s)
            if (lengths[s] != 0) symbols_[start[lengths[s]]++] = static_cast<std::uint16_t>(s);
    }
    std::uint32_t read(BitReader& in) const {
        if (single_) return symbols_[0];
        std::uint32_t code = 0, first = 0, index = 0;
        for (unsigned n = 1; n <= kLongest; ++n) {
            code |= in.bit();
            if (code - first < count_[n]) return symbols_[index + (code - first)];
            index += count_[n];
            first = (first + count_[n]) << 1;
            code <<= 1;
        }
        throw FormatError(kReader, kHeader + in.bytes_read(), "no such code");
    }

private:
    bool single_ = true;
    std::array<std::uint32_t, kLongest + 1> count_{};
    std::array<std::uint16_t, kCharCodes> symbols_{};
};

// The lengths of a small code: 3 bits each, 7 and more in unary behind them. After the third length of the length code (`gap`) two bits
// say how many zeros follow.
void read_small_code(BitReader& in, Code& code, unsigned symbols, unsigned count_bits, bool gap) {
    const std::uint32_t n = in.bits(count_bits);
    if (n == 0) {
        const std::uint32_t symbol = in.bits(count_bits);
        if (symbol >= symbols) throw FormatError(kReader, kHeader + in.bytes_read(), "a symbol outside its code");
        code.only(symbol);
        return;
    }
    if (n > symbols) throw FormatError(kReader, kHeader + in.bytes_read(), "more symbols than the code has");
    std::array<std::uint8_t, kPositionCodes> lengths{};
    for (std::uint32_t k = 0; k < n;) {
        std::uint32_t length = in.bits(3);
        if (length == 7)
            while (in.bit() != 0)
                if (++length > kLongest) throw FormatError(kReader, kHeader + in.bytes_read(), "a code longer than 16 bits");
        lengths[k++] = static_cast<std::uint8_t>(length);
        if (gap && k == 3) k += in.bits(2);
    }
    code.build(std::span(lengths).first(symbols), kHeader + in.bytes_read());
}

void read_character_code(BitReader& in, Code& code, const Code& lengths_code) {
    const std::uint32_t n = in.bits(9);
    if (n == 0) {
        const std::uint32_t symbol = in.bits(9);
        if (symbol >= kCharCodes) throw FormatError(kReader, kHeader + in.bytes_read(), "a symbol outside its code");
        code.only(symbol);
        return;
    }
    if (n > kCharCodes) throw FormatError(kReader, kHeader + in.bytes_read(), "more symbols than the code has");
    std::array<std::uint8_t, kCharCodes> lengths{};
    for (std::uint32_t k = 0; k < n;) {
        const std::uint32_t c = lengths_code.read(in);
        if (c > 2) {
            lengths[k++] = static_cast<std::uint8_t>(c - 2);
            continue;
        }
        k += c == 0 ? 1 : c == 1 ? in.bits(4) + 3 : in.bits(9) + 20;   // (a run of zeros)
        if (k > n) throw FormatError(kReader, kHeader + in.bytes_read(), "a run of code lengths past their end");
    }
    code.build(lengths, kHeader + in.bytes_read());
}

Bytes decode(ByteView src, Variant variant, std::size_t& left_over) {
    const std::uint32_t packed = get<std::uint32_t>(src, 0, kReader), size = get<std::uint32_t>(src, 4, kReader);
    const ByteView data = slice(src, kHeader, packed, kReader);
    claimed_size(size, packed, 0, kReader, 4);
    BitReader in(data);
    Code characters, positions, lengths;
    Bytes out;
    out.reserve(reserve_hint(size, packed, 64));
    std::uint32_t left = 0;   // symbols of this block
    while (out.size() < size) {
        if (left == 0) {
            left = in.bits(16);
            if (left == 0) throw FormatError(kReader, kHeader + in.bytes_read(), "an empty block");
            read_small_code(in, lengths, kLengthCodes, 5, true);
            read_character_code(in, characters, lengths);
            read_small_code(in, positions, variant == Variant::Tiano ? kPositionCodes : 14, variant == Variant::Tiano ? 5 : 4, false);
        }
        --left;
        const std::uint32_t symbol = characters.read(in);
        if (symbol < 256) {
            out.push_back(static_cast<std::uint8_t>(symbol));
            continue;
        }
        const std::size_t length = symbol - 256 + 3;
        std::uint32_t distance = positions.read(in);
        if (distance > 1) distance = (1u << (distance - 1)) + in.bits(distance - 1);
        if (distance >= out.size()) throw FormatError(kReader, kHeader + in.bytes_read(), "a match before the output's start");
        if (out.size() + length > size) throw FormatError(kReader, kHeader + in.bytes_read(), "more output than the header says");
        for (std::size_t k = 0; k < length; ++k) out.push_back(out[out.size() - distance - 1]);
    }
    left_over = data.size() - in.bytes_read();
    return out;
}

}  // namespace

Bytes decompress(ByteView src, Variant variant) {
    std::size_t left_over = 0;
    return decode(src, variant, left_over);
}

Bytes decompress(ByteView src) {
    constexpr std::size_t kPadding = 4;   // (the compressor ends its stream with some zero bits)
    std::size_t left_over = 0;
    try {
        Bytes out = decode(src, Variant::Efi, left_over);
        if (left_over <= kPadding) return out;
    } catch (const FormatError&) {
    }
    return decode(src, Variant::Tiano, left_over);
}

}  // namespace cb::formats::tiano
