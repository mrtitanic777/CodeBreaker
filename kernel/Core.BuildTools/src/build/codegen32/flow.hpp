// The blocks of a function's instructions and the registers wanted after each.
#pragma once

#include <cstdint>
#include <vector>

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

class RegisterSet {
public:
    explicit RegisterSet(std::size_t size = 0) : words_((size + 63) / 64, 0) {}
    bool has(Reg r) const { return (words_[r / 64] >> (r % 64) & 1) != 0; }
    void add(Reg r) { words_[r / 64] |= std::uint64_t{1} << (r % 64); }
    void remove(Reg r) { words_[r / 64] &= ~(std::uint64_t{1} << (r % 64)); }
    bool add_all(const RegisterSet& other);      // whether there was a new one
    template <class F>
    void each(F&& f) const {
        for (std::size_t w = 0; w < words_.size(); ++w)
            for (std::uint64_t left = words_[w]; left != 0; left &= left - 1) {
                Reg bit_at = 0;
                while ((left >> bit_at & 1) == 0) ++bit_at;
                f(static_cast<Reg>(w * 64) + bit_at);
            }
    }

private:
    std::vector<std::uint64_t> words_;
};

struct Block {
    std::size_t begin = 0, end = 0;     // its instructions
    std::vector<int> after, before;     // the blocks it leads to and comes from
    RegisterSet live_in, live_out;
};

// The blocks in the order of the code, with what is wanted at their ends.
std::vector<Block> blocks_of(const std::vector<Ins>& code, std::size_t registers, int labels);
// Whether something looks at the flags as they are after instruction `at`, past labels and on both ways of a jump.
bool flags_wanted_after(const std::vector<Ins>& code, std::size_t at);
// Takes one instruction back: what is wanted before it, given what is after.
void step_back(const Ins& i, RegisterSet& live);

}  // namespace cb::build::codegen32
