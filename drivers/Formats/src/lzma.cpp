// formats/lzma.cpp -- see lzma.hpp.
#include "formats/lzma.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "formats/read.hpp"

namespace cb::formats::lzma {

namespace {

constexpr std::string_view kReader = "lzma";
constexpr std::uint64_t kReserveRatio = 64;   // (how much of the claimed output is reserved up front, times the input)

// LZMA's range decoder, reading its input only as each bit needs it (the classic decoder's order: normalize, then decode).
class RangeDecoder {
public:
    explicit RangeDecoder(ByteView src) : src_(src) {
        for (int k = 0; k < 5; ++k) code_ = code_ << 8 | next();
    }
    std::uint32_t bit(std::uint16_t& prob) {
        normalize();
        const std::uint32_t bound = (range_ >> 11) * prob;
        if (code_ < bound) {
            range_ = bound;
            prob = static_cast<std::uint16_t>(prob + ((2048 - prob) >> 5));
            return 0;
        }
        range_ -= bound;
        code_ -= bound;
        prob = static_cast<std::uint16_t>(prob - (prob >> 5));
        return 1;
    }
    std::uint32_t direct(unsigned n) {
        std::uint32_t v = 0;
        for (; n > 0; --n) {
            normalize();
            range_ >>= 1;
            v <<= 1;
            if (code_ >= range_) {
                code_ -= range_;
                v |= 1;
            }
        }
        return v;
    }
    std::uint32_t tree(std::uint16_t* probs, unsigned bits) {
        std::uint32_t m = 1;
        for (unsigned k = 0; k < bits; ++k) m = (m << 1) + bit(probs[m]);
        return m - (1u << bits);
    }
    std::uint32_t reverse(std::uint16_t* probs, unsigned bits) {
        std::uint32_t m = 1, v = 0;
        for (unsigned k = 0; k < bits; ++k) {
            const std::uint32_t b = bit(probs[m]);
            m = (m << 1) + b;
            v |= b << k;
        }
        return v;
    }
    std::size_t used() const { return at_; }

private:
    std::uint8_t next() {
        if (at_ >= src_.size()) throw TruncatedError(kReader, at_, 1, 0);
        return src_[at_++];
    }
    void normalize() {
        if (range_ < (1u << 24)) {
            range_ <<= 8;
            code_ = code_ << 8 | next();
        }
    }
    ByteView src_;
    std::size_t at_ = 0;
    std::uint32_t range_ = 0xFFFFFFFF, code_ = 0;
};

struct LzmaLength {
    std::uint16_t choice = 1024, choice2 = 1024;
    std::array<std::array<std::uint16_t, 8>, 16> low{}, mid{};
    std::array<std::uint16_t, 256> high{};
    LzmaLength() {
        for (auto& a : low) a.fill(1024);
        for (auto& a : mid) a.fill(1024);
        high.fill(1024);
    }
    std::uint32_t decode(RangeDecoder& rc, unsigned pos_state) {
        if (rc.bit(choice) == 0) return rc.tree(low[pos_state].data(), 3);
        if (rc.bit(choice2) == 0) return 8 + rc.tree(mid[pos_state].data(), 3);
        return 16 + rc.tree(high.data(), 8);
    }
};

}  // namespace

Bytes decompress(ByteView src, const Properties& properties, std::size_t out_len, std::size_t* used) {
    const auto [lc, lp, pb] = properties;
    if (pb >= 5 || lp >= 5 || lc >= 9) throw FormatError(kReader, 0, "bad properties");
    RangeDecoder rc(src);
    std::vector<std::uint16_t> is_match(12 << 4, 1024), is_rep(12, 1024), is_rep_g0(12, 1024), is_rep_g1(12, 1024), is_rep_g2(12, 1024),
        is_rep0_long(12 << 4, 1024), pos_slot(4 * 64, 1024), spec(114, 1024), align(16, 1024), literal(0x300u << (lc + lp), 1024);
    LzmaLength len_coder, rep_len_coder;
    Bytes out;
    formats::claimed_size(out_len, src.size(), 0, kReader);
    out.reserve(formats::reserve_hint(out_len, src.size(), kReserveRatio));
    unsigned state = 0;
    std::uint32_t rep0 = 1, rep1 = 1, rep2 = 1, rep3 = 1;
    std::uint8_t previous = 0;
    const std::uint32_t pos_mask = (1u << pb) - 1, lit_mask = (1u << lp) - 1;
    while (out.size() < out_len) {
        const std::size_t now = out.size();
        const unsigned pos_state = static_cast<unsigned>(now & pos_mask);
        if (rc.bit(is_match[(state << 4) + pos_state]) == 0) {
            std::uint16_t* probs = literal.data() + 0x300 * ((static_cast<std::uint32_t>(now & lit_mask) << lc) + (previous >> (8 - lc)));
            std::uint32_t symbol = 1;
            if (state >= 7) {
                if (rep0 > now) throw FormatError(kReader, rc.used(), "a match before the output's start");
                std::uint32_t match = out[now - rep0];
                do {
                    const std::uint32_t match_bit = (match >> 7) & 1;
                    match <<= 1;
                    const std::uint32_t b = rc.bit(probs[0x100 + (match_bit << 8) + symbol]);
                    symbol = symbol << 1 | b;
                    if (match_bit != b) break;
                } while (symbol < 0x100);
            }
            while (symbol < 0x100) symbol = symbol << 1 | rc.bit(probs[symbol]);
            previous = static_cast<std::uint8_t>(symbol);
            out.push_back(previous);
            state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
            continue;
        }
        std::uint32_t len = 0;
        if (rc.bit(is_rep[state]) != 0) {
            if (now == 0) throw FormatError(kReader, rc.used(), "a repeat before any output");
            if (rc.bit(is_rep_g0[state]) == 0) {
                if (rc.bit(is_rep0_long[(state << 4) + pos_state]) == 0) {   // one byte at the last distance
                    state = state < 7 ? 9 : 11;
                    previous = out[now - rep0];
                    out.push_back(previous);
                    continue;
                }
            } else {
                std::uint32_t distance = 0;
                if (rc.bit(is_rep_g1[state]) == 0) {
                    distance = rep1;
                } else {
                    if (rc.bit(is_rep_g2[state]) == 0) {
                        distance = rep2;
                    } else {
                        distance = rep3;
                        rep3 = rep2;
                    }
                    rep2 = rep1;
                }
                rep1 = rep0;
                rep0 = distance;
            }
            len = rep_len_coder.decode(rc, pos_state);
            state = state < 7 ? 8 : 11;
        } else {
            rep3 = rep2;
            rep2 = rep1;
            rep1 = rep0;
            len = len_coder.decode(rc, pos_state);
            state = state < 7 ? 7 : 10;
            const std::uint32_t slot = rc.tree(pos_slot.data() + 64 * std::min<std::uint32_t>(len, 3), 6);
            std::uint32_t distance = slot;
            if (slot >= 4) {
                const unsigned direct = (slot >> 1) - 1;
                distance = (2 | (slot & 1)) << direct;
                if (slot < 14) {
                    distance += rc.reverse(spec.data() + distance - slot - 1, direct);
                } else {
                    distance += rc.direct(direct - 4) << 4;
                    distance += rc.reverse(align.data(), 4);
                }
            }
            rep0 = distance + 1;
            if (rep0 == 0) break;   // (the end marker)
        }
        len += 2;
        if (rep0 > now) throw FormatError(kReader, rc.used(), "a match before the output's start");
        if (now + len > out_len) throw FormatError(kReader, rc.used(), "more output than the header says");
        for (std::uint32_t k = 0; k < len; ++k) out.push_back(out[out.size() - rep0]);
        previous = out.back();
    }
    if (out.size() != out_len) throw FormatError(kReader, rc.used(), std::format("{} bytes out, the header says {}", out.size(), out_len));
    if (used != nullptr) *used = rc.used();
    return out;
}

Bytes decompress_with_header(ByteView src) {
    constexpr std::size_t kHeader = 13;
    if (src.size() < kHeader) throw TruncatedError(kReader, 0, kHeader, src.size());
    const unsigned packed = src[0];
    if (packed >= 9 * 5 * 5) throw FormatError(kReader, 0, "bad properties");
    const std::uint64_t size = get<std::uint64_t>(src, 5, kReader);
    if (size == UINT64_MAX) throw FormatError(kReader, 5, "the header does not say how large the output is");
    claimed_size(size, src.size(), 0, kReader, 5);
    return decompress(src.subspan(kHeader), {packed % 9, packed / 9 % 5, packed / 45}, static_cast<std::size_t>(size));
}

void unfilter_x86(ByteSpan code) {
    // (the SDK's x86_Convert: `mask` remembers which of the last three bytes were an E8 or E9, because a displacement that holds one is
    // ambiguous and was left as it is, or changed again, by the same rule)
    constexpr bool kAllowed[8] = {true, true, true, false, true, false, false, false};
    constexpr std::uint8_t kBitOfMask[8] = {0, 1, 2, 2, 3, 3, 3, 3};
    const auto top = [](std::uint8_t b) { return b == 0 || b == 0xFF; };
    if (code.size() < 5) return;
    const std::size_t limit = code.size() - 4;
    std::size_t at = 0, before = static_cast<std::size_t>(-1);
    std::uint32_t mask = 0;
    while (true) {
        while (at < limit && (code[at] & 0xFE) != 0xE8) ++at;
        if (at >= limit) return;
        const std::size_t gap = at - before;
        if (gap > 3) {
            mask = 0;
        } else {
            mask = (mask << (gap - 1)) & 7;
            if (mask != 0 && (!kAllowed[mask] || top(code[at + 4 - kBitOfMask[mask]]))) {
                before = at++;
                mask = ((mask << 1) & 7) | 1;
                continue;
            }
        }
        before = at;
        if (!top(code[at + 4])) {
            mask = ((mask << 1) & 7) | 1;
            ++at;
            continue;
        }
        std::uint32_t value = le32(code, at + 1), plain = 0;
        while (true) {
            plain = value - static_cast<std::uint32_t>(at + 5);
            if (mask == 0) break;
            const unsigned shift = kBitOfMask[mask] * 8u;
            if (!top(static_cast<std::uint8_t>(plain >> (24 - shift)))) break;
            value = plain ^ ((1u << (32 - shift)) - 1);
        }
        code[at + 4] = (plain >> 24 & 1) != 0 ? 0xFF : 0;
        for (unsigned k = 0; k < 3; ++k) code[at + 1 + k] = static_cast<std::uint8_t>(plain >> (8 * k));
        at += 5;
        mask = 0;
    }
}

}  // namespace cb::formats::lzma
