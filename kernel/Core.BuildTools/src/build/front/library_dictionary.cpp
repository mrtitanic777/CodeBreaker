#include "build/front/library_dictionary.hpp"

#include <algorithm>
#include <bit>

namespace cb::build::front {
namespace {

using Bytes = std::vector<std::uint8_t>;

// Blocks of 512 bytes, each with 37 places that lead to names in the rest of it. A name's letters say where to look first and
// how far to step when that place is taken.
class Dictionary {
public:
    static constexpr std::size_t kBlock = kDictionaryBlock, kPlaces = 37;

    static Bytes of(const std::vector<std::pair<std::string, std::uint32_t>>& names, std::size_t least) {
        for (std::size_t blocks = least;; ++blocks) {
            if (!is_prime(blocks)) continue;
            Dictionary d(blocks);
            if (std::ranges::all_of(names, [&](const auto& n) { return d.add(n.first, n.second); })) return std::move(d.bytes_);
        }
    }

private:
    explicit Dictionary(std::size_t blocks) : blocks_(blocks), bytes_(blocks * kBlock) {
        for (std::size_t b = 0; b < blocks; ++b) bytes_[b * kBlock + kPlaces] = kFirst;
    }

    static constexpr std::uint8_t kFirst = (kPlaces + 1) / 2, kFull = 0xFF;     // where the next name goes, in words

    static bool is_prime(std::size_t n) {
        for (std::size_t d = 2; d * d <= n; ++d)
            if (n % d == 0) return false;
        return true;
    }

    bool add(const std::string& name, std::uint32_t page) {
        const auto length = static_cast<std::uint8_t>(name.size());
        std::uint16_t block = length | 0x20, place_step = block, block_step = 0, place = 0;
        for (std::size_t i = 0; i < name.size(); ++i) {
            const auto front = static_cast<std::uint16_t>(static_cast<unsigned char>(name[i]) | 0x20), back = static_cast<std::uint16_t>(static_cast<unsigned char>(name[name.size() - 1 - i]) | 0x20);
            place = static_cast<std::uint16_t>(std::rotr(place, 2) ^ back);
            block_step = static_cast<std::uint16_t>(std::rotl(block_step, 2) ^ back);
            if (i + 1 == name.size()) break;
            block = static_cast<std::uint16_t>(std::rotl(block, 2) ^ front);
            place_step = static_cast<std::uint16_t>(std::rotr(place_step, 2) ^ front);
        }
        const std::size_t size = (name.size() + 4) / 2 * 2, step = std::max<std::size_t>(place_step % kPlaces, 1);
        std::size_t b = block % blocks_, p = place % kPlaces;
        for (std::size_t i = 0; i < blocks_; ++i, b = (b + std::max<std::size_t>(block_step % blocks_, 1)) % blocks_) {
            std::uint8_t* const at = &bytes_[b * kBlock];
            for (std::size_t k = 0; k < kPlaces; ++k, p = (p + step) % kPlaces) {
                if (at[p] != 0) continue;
                const std::size_t free = at[kPlaces] == kFull ? kBlock : at[kPlaces] * std::size_t{2};
                if (free + size >= kBlock) {        // (LIB never fills one to its end)
                    at[kPlaces] = kFull;        // (who looks for a name goes on in the next block)
                    break;
                }
                at[p] = static_cast<std::uint8_t>(free / 2);
                at[free] = length;
                std::ranges::copy(name, at + free + 1);
                at[free + 1 + name.size()] = static_cast<std::uint8_t>(page);
                at[free + 2 + name.size()] = static_cast<std::uint8_t>(page >> 8);
                at[kPlaces] = static_cast<std::uint8_t>((free + size) / 2);
                return true;
            }
        }
        return false;
    }

    std::size_t blocks_;
    Bytes bytes_;
};

}  // namespace

std::vector<std::uint8_t> library_dictionary(const std::vector<std::pair<std::string, std::uint32_t>>& names, std::size_t least) { return Dictionary::of(names, least); }

}  // namespace cb::build::front
