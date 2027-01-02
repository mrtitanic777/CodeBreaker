// What a 16-bit function hands a callee through a pointer, told from where its stack is at the call and what it takes off later (gate16/pointer_calls16).
#include "verify/gate16/pointer_calls16.hpp"

#include "core/testing.hpp"

using namespace cb;
using namespace cb::verify::gate16;
namespace w16 = cb::emulate::windows16;

namespace {

// The words the call at `at` hands its callee when `pushed` words lie between SP and BP (or the return address). A near call to 100h takes two words off.
std::optional<std::size_t> words_at(const Bytes& code, std::uint32_t at, std::uint16_t pushed, bool framed = true) {
    const PointerCalls sites(decompile::describe::function_code(ByteView(code), 0, static_cast<std::int64_t>(code.size()), true), [](const decompile::describe::Insn& i) {
        CalledAt out;
        if (i.imm_first() && (i.first_imm() & 0xFFFF) == 0x100) out.removes = 2;
        return out;
    });
    CB_CHECK(sites.places().contains(at));
    w16::PointerCall call;
    call.at = at;
    call.bp = 0xF000;
    call.sp = static_cast<std::uint16_t>(call.bp - 2 * pushed);
    call.below_entry = 2u * pushed;
    if (framed) call.below_entry += 2;
    call.words.assign(40, 0);
    return sites.words(call);
}
using Words = std::optional<std::size_t>;

}  // namespace

CB_TEST("verify.gate16.pointer_calls.the_registers_put_away_are_no_arguments", [] {
    // enter 4, 0 / push si / push di / push 1 / push 2 / call far [20h] / pop di / pop si / leave / ret
    const Bytes code{0xC8, 4, 0, 0, 0x56, 0x57, 0x6A, 1, 0x6A, 2, 0xFF, 0x1E, 0x20, 0, 0x5F, 0x5E, 0xC9, 0xC3};
    CB_CHECK(words_at(code, 10, 6) == Words(2));
    CB_CHECK(words_at(code, 10, 4) == Words(0));
    CB_CHECK(words_at(code, 10, 3) == Words());   // (the stack is not where it can be)
    // push bp / mov bp, sp / push si / push 1 / call far [20h] / pop si / pop bp / ret
    CB_CHECK(words_at({0x55, 0x8B, 0xEC, 0x56, 0x6A, 1, 0xFF, 0x1E, 0x20, 0, 0x5E, 0x5D, 0xC3}, 6, 2) == Words(1));
    // push bp / mov bp, sp / push ds / sub sp, 4 / push 1 / call far [20h] / lea sp, [bp-2] / pop ds / pop bp / ret
    CB_CHECK(words_at({0x55, 0x8B, 0xEC, 0x1E, 0x83, 0xEC, 4, 0x6A, 1, 0xFF, 0x1E, 0x20, 0, 0x8D, 0x66, 0xFE, 0x1F, 0x5D, 0xC3}, 9, 4) == Words(1));
    // (bytes behind the return that are another function's) enter 2, 0 / push 1 / call far [20h] / leave / ret / mov [bp-10h], ax
    CB_CHECK(words_at({0xC8, 2, 0, 0, 0x6A, 1, 0xFF, 0x1E, 0x20, 0, 0xC9, 0xC3, 0x89, 0x46, 0xF0}, 6, 2) == Words(1));
    // (the register under the locals) enter 2, 0 / push ds / push 1 / push 2 / call far [20h] / lea sp, [bp-4] / pop ds / leave / ret
    CB_CHECK(words_at({0xC8, 2, 0, 0, 0x1E, 0x6A, 1, 0x6A, 2, 0xFF, 0x1E, 0x20, 0, 0x8D, 0x66, 0xFC, 0x1F, 0xC9, 0xC3}, 9, 4) == Words(2));
});

CB_TEST("verify.gate16.pointer_calls.who_cleans_up_makes_no_difference", [] {
    // enter 0, 0 / push 1 / push 2 / call far [20h] / add sp, 4 / leave / ret
    CB_CHECK(words_at({0xC8, 0, 0, 0, 0x6A, 1, 0x6A, 2, 0xFF, 0x1E, 0x20, 0, 0x83, 0xC4, 4, 0xC9, 0xC3}, 8, 2) == Words(2));
    // ... / push 1 / call far [20h] / pop bx / leave / ret
    CB_CHECK(words_at({0xC8, 0, 0, 0, 0x6A, 1, 0xFF, 0x1E, 0x20, 0, 0x5B, 0xC9, 0xC3}, 6, 1) == Words(1));
    // (without a frame: push 1 / call [20h] / ret)
    CB_CHECK(words_at({0x6A, 1, 0xFF, 0x16, 0x20, 0, 0xC3}, 2, 1, false) == Words(1));
});

CB_TEST("verify.gate16.pointer_calls.a_word_for_another_call_is_that_calls", [] {
    // enter 0, 0 / push 7 / push 1 / call far [20h] / push ax / call 100h / leave / ret
    CB_CHECK(words_at({0xC8, 0, 0, 0, 0x6A, 7, 0x6A, 1, 0xFF, 0x1E, 0x20, 0, 0x50, 0xE8, 0xF0, 0, 0xC9, 0xC3}, 8, 2) == Words(1));
    // (that other callee not known: nothing is said) ... / push ax / call far [24h] / leave / ret
    CB_CHECK(words_at({0xC8, 0, 0, 0, 0x6A, 7, 0x6A, 1, 0xFF, 0x1E, 0x20, 0, 0x50, 0xFF, 0x1E, 0x24, 0, 0xC9, 0xC3}, 8, 2) == Words());
    // (but of a second call with arguments of its own) ... / push 3 / call far [24h] / leave / ret
    CB_CHECK(words_at({0xC8, 0, 0, 0, 0x6A, 7, 0x6A, 1, 0xFF, 0x1E, 0x20, 0, 0x6A, 3, 0xFF, 0x1E, 0x24, 0, 0xC9, 0xC3}, 8, 2) == Words(2));
});

CB_TEST("verify.gate16.pointer_calls.what_differs_and_what_says_nothing", [] {
    const std::vector<PointedCall> original{{0, {{"1", "2"}}}, {1, std::nullopt}, {2, {{"3"}}}};
    CB_CHECK(!pointed_difference(original, original, {}));
    CB_CHECK(pointed_difference(original, {{0, {{"1"}}}}, {}).value_or("") == "calls through a pointer: number 1 is handed 2 words by the original, 1 by ours");
    CB_CHECK(pointed_difference(original, {{0, {{"1", "4"}}}}, {}).value_or("") == "calls through a pointer: number 1 is handed 4 as argument 2 from the last, the original 2");
    CB_CHECK(!pointed_difference(original, {{0, {{"1", "4"}}}}, {{0, 1}}));
    CB_CHECK(!pointed_difference(original, {{0, std::nullopt}, {1, {{"9"}}}}, {}));          // (how many is not known on one side)
    CB_CHECK(!pointed_difference(original, {{0, {{"1"}}}, {0, {{"1", "2"}}}}, {}));          // (two for one: which is which is not known)
    CB_CHECK(pointed_compared({{0, {{"1"}}, 0x10}, {1, std::nullopt, 0x20}, {2, {{"1"}}, 0x30}}, {{0, {{"1"}}, 0x12}, {1, {{"1"}}, 0x24}, {3, {{"1"}}, 0x36}}) == (std::set<std::uint32_t>{0x10}));
    std::set<PointedWord> unsaid;
    add_unsaid(unsaid, original, {{0, {{"1", "7"}}}, {1, {{"1"}}}, {2, {{"3"}}}});
    CB_CHECK(unsaid == (std::set<PointedWord>{{0, 1}}));
});
