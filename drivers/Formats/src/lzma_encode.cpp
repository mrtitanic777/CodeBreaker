// formats/lzma_encode.cpp -- the encoder of lzma.hpp. Firmware is packed without room to spare, so what is packed again must come out as small
// as the LZMA SDK makes it: every choice (a literal, a repeated distance, a match of each length) has its price in bits by the probabilities
// of the moment, and the cheapest way through the next few thousand bytes is taken.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include "core/error.hpp"
#include "formats/lzma.hpp"

namespace cb::formats::lzma {

namespace {

constexpr std::uint32_t kLongest = 273;
constexpr std::uint32_t kGoodEnough = 128;   // a match this long is taken without looking further
constexpr unsigned kDepth = 96;              // steps down the tree for one position
constexpr std::uint32_t kAhead = 4096;       // bytes the cheapest way is looked for
constexpr std::uint32_t kNowhere = UINT32_MAX, kNoPrice = UINT32_MAX / 2;

// The price of a bit, in sixteenths of one.
std::uint32_t price(std::uint16_t prob, std::uint32_t b) {
    static const std::array<std::uint8_t, 128> kPrices = [] {
        std::array<std::uint8_t, 128> out{};
        for (std::size_t k = 0; k < out.size(); ++k) out[k] = static_cast<std::uint8_t>(std::lround(-16 * std::log2((static_cast<double>(k) + 0.5) / 128)));
        return out;
    }();
    return kPrices[(b == 0 ? prob : 2048u - prob) >> 4 & 127];
}
std::uint32_t tree_price(const std::uint16_t* probs, unsigned bits, std::uint32_t v) {
    std::uint32_t m = 1, sum = 0;
    for (unsigned k = bits; k-- > 0;) {
        const std::uint32_t b = v >> k & 1;
        sum += price(probs[m], b);
        m = m << 1 | b;
    }
    return sum;
}
std::uint32_t reverse_price(const std::uint16_t* probs, unsigned bits, std::uint32_t v) {
    std::uint32_t m = 1, sum = 0;
    for (unsigned k = 0; k < bits; ++k) {
        const std::uint32_t b = v >> k & 1;
        sum += price(probs[m], b);
        m = m << 1 | b;
    }
    return sum;
}

class RangeEncoder {
public:
    explicit RangeEncoder(Bytes& out) : out_(out) {}
    void bit(std::uint16_t& prob, std::uint32_t b) {
        const std::uint32_t bound = (range_ >> 11) * prob;
        if (b == 0) {
            range_ = bound;
            prob = static_cast<std::uint16_t>(prob + ((2048 - prob) >> 5));
        } else {
            low_ += bound;
            range_ -= bound;
            prob = static_cast<std::uint16_t>(prob - (prob >> 5));
        }
        normalize();
    }
    void direct(std::uint32_t v, unsigned n) {
        while (n-- > 0) {
            range_ >>= 1;
            if ((v >> n & 1) != 0) low_ += range_;
            normalize();
        }
    }
    void tree(std::uint16_t* probs, unsigned bits, std::uint32_t v) {
        std::uint32_t m = 1;
        for (unsigned k = bits; k-- > 0;) {
            const std::uint32_t b = v >> k & 1;
            bit(probs[m], b);
            m = m << 1 | b;
        }
    }
    void reverse(std::uint16_t* probs, unsigned bits, std::uint32_t v) {
        std::uint32_t m = 1;
        for (unsigned k = 0; k < bits; ++k) {
            const std::uint32_t b = v >> k & 1;
            bit(probs[m], b);
            m = m << 1 | b;
        }
    }
    void finish() {
        for (int k = 0; k < 5; ++k) shift();
    }

private:
    void normalize() {
        if (range_ < (1u << 24)) {
            range_ <<= 8;
            shift();
        }
    }
    // The top byte of `low_` goes out when no carry can reach it any more.
    void shift() {
        if (low_ < 0xFF000000u || low_ > 0xFFFFFFFFu) {
            const std::uint8_t carry = static_cast<std::uint8_t>(low_ >> 32);
            std::uint8_t byte = held_;
            for (; waiting_ > 0; --waiting_) {
                out_.push_back(static_cast<std::uint8_t>(byte + carry));
                byte = 0xFF;
            }
            held_ = static_cast<std::uint8_t>(low_ >> 24);
        }
        ++waiting_;
        low_ = (low_ & 0x00FFFFFF) << 8;
    }
    Bytes& out_;
    std::uint64_t low_ = 0, waiting_ = 1;
    std::uint32_t range_ = 0xFFFFFFFF;
    std::uint8_t held_ = 0;
};

struct LengthCoder {
    std::uint16_t choice = 1024, choice2 = 1024;
    std::array<std::array<std::uint16_t, 8>, 16> low{}, mid{};
    std::array<std::uint16_t, 256> high{};
    LengthCoder() {
        for (auto& a : low) a.fill(1024);
        for (auto& a : mid) a.fill(1024);
        high.fill(1024);
    }
    void encode(RangeEncoder& rc, std::uint32_t len, unsigned pos_state) {   // (the length less 2)
        rc.bit(choice, len >= 8);
        if (len < 8) return rc.tree(low[pos_state].data(), 3, len);
        rc.bit(choice2, len >= 16);
        if (len < 16) return rc.tree(mid[pos_state].data(), 3, len - 8);
        rc.tree(high.data(), 8, len - 16);
    }
    // The prices of all lengths, as they are now.
    void set_prices(unsigned states) {
        for (unsigned s = 0; s < states; ++s)
            for (std::uint32_t len = 0; len < 272; ++len)
                prices[s][len] = len < 8    ? price(choice, 0) + tree_price(low[s].data(), 3, len)
                                 : len < 16 ? price(choice, 1) + price(choice2, 0) + tree_price(mid[s].data(), 3, len - 8)
                                            : price(choice, 1) + price(choice2, 1) + tree_price(high.data(), 8, len - 16);
    }
    std::array<std::array<std::uint32_t, 272>, 16> prices{};
};

struct Match {
    std::uint32_t length = 0, distance = 0;
};

// The matches of each position in turn: the nearest of every length that is longer than the one before. The positions with the same four
// bytes are in a binary tree, sorted by what follows them.
class Finder {
public:
    Finder(ByteView data, std::uint32_t dictionary)
        : data_(data), window_(std::min<std::size_t>(std::size_t{dictionary}, data.size()) + 1), two_(1u << 16, kNowhere), three_(1u << 16, kNowhere) {
        bits_ = std::clamp<unsigned>(static_cast<unsigned>(std::bit_width(data.size())), 12, 22);
        four_.assign(std::size_t{1} << bits_, kNowhere);
        sons_.assign(window_ * 2, kNowhere);
    }
    std::uint32_t same(std::size_t a, std::size_t b, std::uint32_t most, std::uint32_t n = 0) const {   // (a < b; n bytes are known to be)
        while (n < most && data_[a + n] == data_[b + n]) ++n;
        return n;
    }
    // For the next position; the first call is for 0.
    void find(std::vector<Match>& found) {
        found.clear();
        const std::size_t at = at_;
        const auto most = static_cast<std::uint32_t>(std::min<std::size_t>(kGoodEnough, data_.size() - at));
        const auto here = static_cast<std::uint32_t>(at);
        std::uint32_t best = 1;
        if (most >= 2) {
            const std::uint32_t from = std::exchange(two_[hash2(at)], here);
            if (near(from)) note(from, same(from, at, most), best, found);
        }
        if (most >= 3) {
            const std::uint32_t from = std::exchange(three_[hash3(at)], here);
            if (near(from)) note(from, same(from, at, most), best, found);
        }
        if (most >= 4) tree(std::exchange(four_[hash4(at)], here), most, best, &found);
        next();
        if (!found.empty() && found.back().length == kGoodEnough)
            found.back().length = same(at - found.back().distance, at, static_cast<std::uint32_t>(std::min<std::size_t>(kLongest, data_.size() - at)), kGoodEnough);
    }
    void skip() {
        const auto most = static_cast<std::uint32_t>(std::min<std::size_t>(kGoodEnough, data_.size() - at_));
        const auto here = static_cast<std::uint32_t>(at_);
        std::uint32_t best = 1;
        if (most >= 2) two_[hash2(at_)] = here;
        if (most >= 3) three_[hash3(at_)] = here;
        if (most >= 4) tree(std::exchange(four_[hash4(at_)], here), most, best, nullptr);
        next();
    }

private:
    bool near(std::uint32_t from) const { return from != kNowhere && at_ - from < window_; }
    void next() {
        ++at_;
        if (++slot_ == window_) slot_ = 0;
    }
    void note(std::uint32_t from, std::uint32_t n, std::uint32_t& best, std::vector<Match>& found) const {
        if (n > best) found.push_back({best = n, static_cast<std::uint32_t>(at_ - from)});
    }
    // The position becomes the root; those on the way down go to its left (smaller) or its right.
    void tree(std::uint32_t from, std::uint32_t most, std::uint32_t& best, std::vector<Match>* found) {
        std::uint32_t *left = &sons_[slot_ * 2], *right = left + 1;
        std::uint32_t same_left = 0, same_right = 0;
        for (unsigned depth = kDepth; near(from) && depth > 0; --depth) {
            const std::size_t back = at_ - from;
            std::uint32_t* sons = &sons_[(slot_ >= back ? slot_ - back : slot_ + window_ - back) * 2];
            const std::uint32_t n = same(from, at_, most, std::min(same_left, same_right));
            if (found != nullptr) note(from, n, best, *found);
            if (n == most) {
                *left = sons[0];
                *right = sons[1];
                return;
            }
            if (data_[from + n] < data_[at_ + n]) {
                *left = from;
                left = sons + 1;
                from = *left;
                same_left = n;
            } else {
                *right = from;
                right = sons;
                from = *right;
                same_right = n;
            }
        }
        *left = *right = kNowhere;
    }
    std::size_t hash2(std::size_t at) const { return data_[at] | std::size_t{data_[at + 1]} << 8; }
    std::size_t hash3(std::size_t at) const { return (static_cast<std::uint32_t>(hash2(at)) | std::uint32_t{data_[at + 2]} << 16) * 2654435761u >> 16; }
    std::size_t hash4(std::size_t at) const {
        const std::uint32_t v = static_cast<std::uint32_t>(hash2(at)) | std::uint32_t{data_[at + 2]} << 16 | std::uint32_t{data_[at + 3]} << 24;
        return v * 2654435761u >> (32 - bits_);
    }
    ByteView data_;
    std::size_t window_, at_ = 0, slot_ = 0;   // (`slot_`: the position in a ring of `window_`)
    unsigned bits_ = 0;
    std::vector<std::uint32_t> two_, three_, four_, sons_;
};

unsigned after_literal(unsigned state) { return state < 4 ? 0 : state < 10 ? state - 3 : state - 6; }

// A distance's slot: itself below 4, else its two top bits and how far up they are.
std::uint32_t slot_of(std::uint32_t d) {
    if (d < 4) return d;
    const auto top = static_cast<unsigned>(std::bit_width(d));
    return (top - 1) * 2 + (d >> (top - 2) & 1);
}

class Encoder {
public:
    Encoder(ByteView data, std::uint32_t dictionary, const Properties& p, Bytes& out)
        : data_(data), finder_(data, dictionary), rc_(out), p_(p), literal_(std::size_t{0x300} << (p.lc + p.lp), 1024) {
        for (auto* table : {&is_match_, &is_rep0_long_}) table->fill(1024);
        for (auto* table : {&is_rep_, &is_rep_g0_, &is_rep_g1_, &is_rep_g2_}) table->fill(1024);
        pos_slot_.fill(1024);
        spec_.fill(1024);
        align_.fill(1024);
    }
    void run() {
        for (std::size_t at = 0; at < data_.size();) at += stretch(at);
        rc_.finish();
    }

private:
    // What was coded to come to a byte: a literal (`from` kLiteral), a repeated distance (0..3) or a new one (4 + distance). With `tail`,
    // a repeat of the last distance follows, behind one literal more when it was no literal itself.
    static constexpr std::uint32_t kLiteral = UINT32_MAX;
    struct Step {
        std::uint32_t price = kNoPrice, from = kLiteral, length = 1, tail = 0;
        std::uint32_t whole() const { return tail == 0 ? length : length + tail + (from == kLiteral ? 0 : 1); }
    };
    struct Point {
        Step step;                            // the cheapest one that ends here
        unsigned state = 0;
        std::array<std::uint32_t, 4> rep{};
    };

    static void turn(std::array<std::uint32_t, 4>& rep, std::uint32_t which) { std::rotate(rep.begin(), rep.begin() + which, rep.begin() + which + 1); }
    static void apply(const Step& s, unsigned& state, std::array<std::uint32_t, 4>& rep) {
        if (s.from == kLiteral) {
            state = after_literal(state);
        } else if (s.from < 4) {
            turn(rep, s.from);
            state = s.length == 1 ? (state < 7 ? 9 : 11) : (state < 7 ? 8 : 11);
        } else {
            rep = {s.from - 4, rep[0], rep[1], rep[2]};
            state = state < 7 ? 7 : 10;
        }
        if (s.tail == 0) return;
        if (s.from != kLiteral) state = after_literal(state);
        state = state < 7 ? 8 : 11;
    }

    std::uint32_t literal_price(std::size_t at, unsigned state, std::uint32_t distance) const {
        const std::uint16_t* probs = literal_probs(at);
        const std::uint32_t byte = data_[at];
        if (state < 7) return tree_price(probs, 8, byte);
        const std::uint32_t other = data_[at - distance];
        std::uint32_t symbol = 1, sum = 0;
        bool alike = true;
        for (unsigned k = 8; k-- > 0;) {
            const std::uint32_t b = byte >> k & 1, theirs = other >> k & 1;
            sum += price(probs[alike ? 0x100 + (theirs << 8) + symbol : symbol], b);
            alike = alike && theirs == b;
            symbol = symbol << 1 | b;
        }
        return sum;
    }
    // Which distance is repeated; the length's price is apart.
    std::uint32_t repeat_price(unsigned state, unsigned pos, std::uint32_t which) const {
        std::uint32_t sum = price(is_rep_[state], 1);
        if (which == 0) return sum + price(is_rep_g0_[state], 0) + price(is_rep0_long_[(state << 4) + pos], 1);
        sum += price(is_rep_g0_[state], 1) + price(is_rep_g1_[state], which > 1);
        return which > 1 ? sum + price(is_rep_g2_[state], which > 2) : sum;
    }
    std::uint32_t distance_price(std::uint32_t distance, std::uint32_t length) const {
        const std::uint32_t d = distance - 1, kind = std::min<std::uint32_t>(length - 2, 3);
        if (d < 128) return near_prices_[kind][d];
        return slot_prices_[kind][slot_of(d)] + align_prices_[d & 15];
    }
    void set_prices() {
        const unsigned states = 1u << p_.pb;
        length_.set_prices(states);
        rep_length_.set_prices(states);
        for (std::uint32_t kind = 0; kind < 4; ++kind) {
            for (std::uint32_t slot = 0; slot < 64; ++slot)
                slot_prices_[kind][slot] = tree_price(pos_slot_.data() + std::size_t{64} * kind, 6, slot) + (slot >= 14 ? ((slot >> 1) - 5) * 16 : 0);
            for (std::uint32_t d = 0; d < 128; ++d) {
                const std::uint32_t slot = slot_of(d);
                near_prices_[kind][d] = slot_prices_[kind][slot];
                if (slot < 4) continue;
                const unsigned bits = (slot >> 1) - 1;
                const std::uint32_t base = (2 | (slot & 1)) << bits;
                near_prices_[kind][d] += reverse_price(spec_.data() + base - slot - 1, bits, d - base);
            }
        }
        for (std::uint32_t k = 0; k < 16; ++k) align_prices_[k] = reverse_price(align_.data(), 4, k);
        until_prices_ = 128;
    }

    void code(std::size_t at, std::uint32_t from, std::uint32_t length) {
        if (from == kLiteral) return literal(at);
        if (from < 4) repeat(at, length, static_cast<int>(from));
        else match(at, length, from - 4);
        if (until_prices_ > 0) --until_prices_;
    }

    // The steps from `k` on, each to where it ends, when it is the cheapest to come there.
    void extend(std::size_t start, std::uint32_t k, std::uint32_t& end, std::uint32_t most) {
        const std::size_t at = start + k;
        const Point here = way_[k];
        const unsigned pos = pos_state(at), state = here.state;
        const std::size_t sp = (state << 4) + pos;
        const auto offer = [&](std::uint32_t cost, std::uint32_t from, std::uint32_t length, std::uint32_t tail = 0) {
            Step s{cost, from, length, tail};
            const std::uint32_t to = k + s.whole();
            while (end < to) way_[++end].step.price = kNoPrice;
            if (cost < way_[to].step.price) way_[to].step = s;
        };
        const std::uint32_t base = here.step.price, is_literal = price(is_match_[sp], 0), is_match = base + price(is_match_[sp], 1);
        // a literal behind a step of `length`, and the last distance again
        const auto with_tail = [&](std::uint32_t cost, std::uint32_t from, std::uint32_t length, unsigned then, std::uint32_t distance) {
            if (length + 3 > most) return;
            const std::uint32_t again = finder_.same(at + length + 1 - distance, at + length + 1, std::min(most - length - 1, kGoodEnough));
            if (again < 2) return;
            const unsigned p1 = pos_state(at + length), p2 = pos_state(at + length + 1), last = after_literal(then);
            cost += price(is_match_[(then << 4) + p1], 0) + literal_price(at + length, then, distance) + price(is_match_[(last << 4) + p2], 1) + repeat_price(last, p2, 0) +
                    rep_length_.prices[p2][again - 2];
            offer(cost, from, length, again);
        };
        const std::uint32_t literal_cost = base + is_literal + literal_price(at, state, here.rep[0]);
        offer(literal_cost, kLiteral, 1);
        if (here.rep[0] <= at && data_[at] == data_[at - here.rep[0]]) {
            offer(is_match + price(is_rep_[state], 1) + price(is_rep_g0_[state], 0) + price(is_rep0_long_[sp], 0), 0, 1);
        } else if (most >= 3 && here.rep[0] <= at) {   // the literal, and the last distance again
            const std::uint32_t again = finder_.same(at + 1 - here.rep[0], at + 1, std::min(most - 1, kGoodEnough));
            if (again >= 2) {
                const unsigned then = after_literal(state), p1 = pos_state(at + 1);
                offer(literal_cost + price(is_match_[(then << 4) + p1], 1) + repeat_price(then, p1, 0) + rep_length_.prices[p1][again - 2], kLiteral, 1, again);
            }
        }
        if (most < 2) return;
        std::uint32_t covered = 1;   // lengths a repeated distance has are no better as a match
        for (std::uint32_t which = 0; which < 4; ++which) {
            if (here.rep[which] > at) continue;
            const std::uint32_t n = finder_.same(at - here.rep[which], at, std::min(most, kLongest));
            if (n < 2) continue;
            const std::uint32_t cost = is_match + repeat_price(state, pos, which);
            for (std::uint32_t len = 2; len <= n; ++len) offer(cost + rep_length_.prices[pos][len - 2], which, len);
            with_tail(cost + rep_length_.prices[pos][n - 2], which, n, state < 7 ? 8 : 11, here.rep[which]);
            if (which == 0) covered = n;
        }
        const std::uint32_t cost = is_match + price(is_rep_[state], 0);
        std::uint32_t len = covered + 1;
        for (const Match& m : found_) {
            const std::uint32_t top = std::min(m.length, most);
            for (; len <= top; ++len) offer(cost + length_.prices[pos][len - 2] + distance_price(m.distance, len), 4 + m.distance, len);
            if (top >= 2 && top == m.length) with_tail(cost + length_.prices[pos][top - 2] + distance_price(m.distance, top), 4 + m.distance, top, state < 7 ? 7 : 10, m.distance);
        }
    }

    // Codes the cheapest way through the bytes from `start`; how many they were.
    std::size_t stretch(std::size_t start) {
        if (until_prices_ == 0) set_prices();
        const auto room = static_cast<std::uint32_t>(std::min<std::size_t>(kAhead, data_.size() - start));
        way_[0] = {Step{0, kLiteral, 0, 0}, state_, rep_};
        std::uint32_t k = 0, end = 0;
        Step last{0, kLiteral, 0, 0};   // a long match where the search ended
        for (;; ++k) {
            if (k > 0) {
                Point& here = way_[k];
                const Point& before = way_[k - here.step.whole()];
                here.state = before.state;
                here.rep = before.rep;
                apply(here.step, here.state, here.rep);
                if (k == end) break;
            }
            finder_.find(found_);
            const std::size_t at = start + k;
            const auto most = static_cast<std::uint32_t>(std::min<std::size_t>(kLongest, data_.size() - at));
            for (std::uint32_t which = 0; which < 4; ++which)
                if (const std::uint32_t r = way_[k].rep[which]; r <= at)
                    if (const std::uint32_t n = finder_.same(at - r, at, most); n >= kGoodEnough && n > last.length) last = {0, which, n, 0};
            if (last.length == 0 && !found_.empty() && found_.back().length >= kGoodEnough) last = {0, 4 + found_.back().distance, found_.back().length, 0};
            if (last.length != 0) break;
            extend(start, k, end, room - k);
        }
        steps_.clear();
        for (std::uint32_t at = k; at > 0; at -= way_[at].step.whole()) steps_.push_back(way_[at].step);
        std::size_t at = start;
        for (auto s = steps_.rbegin(); s != steps_.rend(); ++s) {
            code(at, s->from, s->length);
            at += s->length;
            if (s->tail == 0) continue;
            if (s->from != kLiteral) code(at++, kLiteral, 1);
            code(at, 0, s->tail);
            at += s->tail;
        }
        if (last.length != 0) {
            code(at, last.from, last.length);
            for (std::uint32_t n = 1; n < last.length; ++n) finder_.skip();
            at += last.length;
        }
        return at - start;
    }
    unsigned pos_state(std::size_t at) const { return static_cast<unsigned>(at & ((1u << p_.pb) - 1)); }
    std::size_t literal_at(std::size_t at) const {
        const std::uint32_t previous = at > 0 ? data_[at - 1] : 0;
        return std::size_t{0x300} * (((at & ((1u << p_.lp) - 1)) << p_.lc) + (previous >> (8 - p_.lc)));
    }
    const std::uint16_t* literal_probs(std::size_t at) const { return literal_.data() + literal_at(at); }
    void literal(std::size_t at) {
        rc_.bit(is_match_[(state_ << 4) + pos_state(at)], 0);
        std::uint16_t* probs = literal_.data() + literal_at(at);
        const std::uint32_t byte = data_[at];
        std::uint32_t symbol = 1, other = state_ >= 7 ? data_[at - rep_[0]] : 0;
        bool alike = state_ >= 7;
        for (unsigned k = 8; k-- > 0;) {
            const std::uint32_t b = byte >> k & 1;
            if (alike) {
                const std::uint32_t theirs = other >> k & 1;
                rc_.bit(probs[0x100 + (theirs << 8) + symbol], b);
                alike = theirs == b;
            } else {
                rc_.bit(probs[symbol], b);
            }
            symbol = symbol << 1 | b;
        }
        state_ = after_literal(state_);
    }
    void repeat(std::size_t at, std::uint32_t length, int which) {
        rc_.bit(is_match_[(state_ << 4) + pos_state(at)], 1);
        rc_.bit(is_rep_[state_], 1);
        rc_.bit(is_rep_g0_[state_], which > 0);
        if (which == 0) {
            rc_.bit(is_rep0_long_[(state_ << 4) + pos_state(at)], length > 1);
            if (length == 1) {   // (one byte)
                state_ = state_ < 7 ? 9 : 11;
                return;
            }
        } else {
            rc_.bit(is_rep_g1_[state_], which > 1);
            if (which > 1) rc_.bit(is_rep_g2_[state_], which > 2);
            turn(rep_, static_cast<std::uint32_t>(which));
        }
        rep_length_.encode(rc_, length - 2, pos_state(at));
        state_ = state_ < 7 ? 8 : 11;
    }
    void match(std::size_t at, std::uint32_t length, std::uint32_t distance) {
        rc_.bit(is_match_[(state_ << 4) + pos_state(at)], 1);
        rc_.bit(is_rep_[state_], 0);
        length_.encode(rc_, length - 2, pos_state(at));
        const std::uint32_t d = distance - 1;
        const std::uint32_t slot = slot_of(d);
        rc_.tree(pos_slot_.data() + std::size_t{64} * std::min<std::uint32_t>(length - 2, 3), 6, slot);
        if (slot >= 4) {
            const unsigned bits = (slot >> 1) - 1;
            const std::uint32_t base = (2 | (slot & 1)) << bits, rest = d - base;
            if (slot < 14) {
                rc_.reverse(spec_.data() + base - slot - 1, bits, rest);
            } else {
                rc_.direct(rest >> 4, bits - 4);
                rc_.reverse(align_.data(), 4, rest & 15);
            }
        }
        rep_ = {distance, rep_[0], rep_[1], rep_[2]};
        state_ = state_ < 7 ? 7 : 10;
    }

    ByteView data_;
    Finder finder_;
    RangeEncoder rc_;
    Properties p_;
    std::array<std::uint16_t, 12 << 4> is_match_{}, is_rep0_long_{};
    std::array<std::uint16_t, 12> is_rep_{}, is_rep_g0_{}, is_rep_g1_{}, is_rep_g2_{};
    std::array<std::uint16_t, 4 * 64> pos_slot_{};
    std::array<std::uint16_t, 115> spec_{};
    std::array<std::uint16_t, 16> align_{};
    std::vector<std::uint16_t> literal_;
    LengthCoder length_, rep_length_;
    std::array<std::uint32_t, 4> rep_{1, 1, 1, 1};
    unsigned state_ = 0;
    std::array<std::array<std::uint32_t, 64>, 4> slot_prices_{};
    std::array<std::array<std::uint32_t, 128>, 4> near_prices_{};
    std::array<std::uint32_t, 16> align_prices_{};
    unsigned until_prices_ = 0;
    std::vector<Match> found_;
    std::vector<Point> way_ = std::vector<Point>(kAhead + 1);
    std::vector<Step> steps_;
};

}  // namespace

Bytes compress_with_header(ByteView data, std::uint32_t dictionary, const Properties& properties) {
    const auto [lc, lp, pb] = properties;
    if (pb >= 5 || lp >= 5 || lc >= 9) throw FormatError("lzma", 0, "bad properties");
    if (data.size() >= kNowhere) throw FormatError("lzma", 0, "too much data for one stream");
    dictionary = std::max<std::uint32_t>(dictionary, 1u << 12);
    Bytes out;
    out.reserve(data.size() / 3 + 32);
    out.push_back(static_cast<std::uint8_t>((pb * 5 + lp) * 9 + lc));
    for (unsigned k = 0; k < 4; ++k) out.push_back(static_cast<std::uint8_t>(dictionary >> (8 * k)));
    for (unsigned k = 0; k < 8; ++k) out.push_back(static_cast<std::uint8_t>(std::uint64_t{data.size()} >> (8 * k)));
    Encoder(data, dictionary, properties, out).run();
    return out;
}

}  // namespace cb::formats::lzma
