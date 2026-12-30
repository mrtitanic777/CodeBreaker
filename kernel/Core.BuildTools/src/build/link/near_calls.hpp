// Far calls and jumps to a place in the same segment, made near ones: they are faster, and the loader has nothing to do for them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

#include "core/bytes.hpp"

namespace cb::build::linking {

class NearCalls {
public:
    explicit NearCalls(bool is_like_link) : is_like_link_(is_like_link) {}

    // `at`: the far pointer of the instruction in `bytes`, that are those of segment number `segment`. `target`: a place in the same bytes, what stands at
    // the pointer added already. False: it is neither a call nor a jump, or it stays a far one; then nothing is changed.
    bool make_near(Bytes& bytes, std::size_t segment, std::uint32_t at, std::uint32_t target);

private:
    struct Nop {
        std::size_t segment = 0;
        std::uint32_t at = 0;
    };
    bool is_like_link_;
    std::optional<Nop> last_nop_;           // behind the last call that became a near one
};

}  // namespace cb::build::linking
