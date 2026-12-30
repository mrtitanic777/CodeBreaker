#include "build/link/near_calls.hpp"

#include <array>
#include <cstdlib>

#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

constexpr std::uint8_t kCallFar = 0x9A, kJumpFar = 0xEA, kPushCs = 0x0E, kCallNear = 0xE8, kJumpNear = 0xE9, kNop = 0x90, kDs = 0x3E, kSs = 0x36;

}  // namespace

// `push cs / call near`, the place after it even.
bool NearCalls::make_near(Bytes& bytes, std::size_t segment, std::uint32_t at, std::uint32_t target) {
    const std::size_t begin = at - 1;
    const std::uint8_t what = bytes[begin];
    if (what != kCallFar && what != kJumpFar) return false;
    // (measured: x86link leaves the few last places as they are; LINK makes all near)
    constexpr std::int64_t kReach = 0x7FF0;
    if (!is_like_link_ && std::abs(static_cast<std::int64_t>(target) - at) > kReach) return false;

    // (opcode_at: of the near instruction in the five bytes, its number behind it)
    const auto write = [&](std::array<std::uint8_t, 3> code, std::size_t opcode_at) {
        for (std::size_t i = 0; i <= opcode_at; ++i) bytes[begin + i] = code[i];
        const std::size_t number = begin + opcode_at + 1;
        put_at(bytes, number, target - static_cast<std::uint32_t>(number) - 2, 2);
        return number + 2;
    };
    if (what == kJumpFar) {
        const std::size_t rest = write({kJumpNear, 0, 0}, 0);
        constexpr std::uint32_t kMoveAxToAx = 0xC089, kTwoNops = 0x9090;
        put_at(bytes, rest, is_like_link_ ? kTwoNops : kMoveAxToAx, 2);
        return true;
    }
    if (is_like_link_) {
        write({kNop, kPushCs, kCallNear}, 2);
        return true;
    }
    if ((at & 1) != 0) {
        const std::size_t rest = write({kPushCs, kCallNear, 0}, 1);
        bytes[rest] = kNop;
        last_nop_ = {segment, static_cast<std::uint32_t>(rest)};
        return true;
    }
    write({kPushCs, kDs, kCallNear}, 2);
    // (the nop behind the call before becomes part of this one, as x86link has it; another byte 90h may be the end of an instruction)
    if (last_nop_ && last_nop_->segment == segment && last_nop_->at + 2 == at) bytes[last_nop_->at] = kSs;
    return true;
}

}  // namespace cb::build::linking
