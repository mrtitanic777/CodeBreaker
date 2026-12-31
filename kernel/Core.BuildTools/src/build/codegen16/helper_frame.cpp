// helper_frame.cpp -- see helper_frame.hpp.
#include "build/codegen16/helper_frame.hpp"

#include <algorithm>
#include <memory>
#include <utility>

#include "build/codegen16/lower.hpp"

namespace cb::build::codegen16 {

namespace {

constexpr std::int32_t kWord = 2, kMostWords = 0xFF;

std::uint8_t words(std::int32_t bytes, const char* of_what) {
    if (bytes < 0 || bytes % kWord != 0 || bytes / kWord > kMostWords) throw NotYet(of_what);
    return static_cast<std::uint8_t>(bytes / kWord);
}

}  // namespace

HelperFrame::HelperFrame(const Function& f) : function_(f) {
    if (f.entry != Entry::Usual) throw NotYet("a frame helper for a function of its own kind");
    if (f.load_ds || f.ds_from != Function::DsFrom::Nothing) throw NotYet("a frame helper for a function that sets DS");
    if (f.moves_stack) throw NotYet("a frame helper for a function that calls _alloca");
    if (f.keeps != 0 || f.gives_low >= 0 || std::ranges::any_of(f.locals, [](const Local& l) { return l.passed >= 0; })) throw NotYet("a frame helper for a function with registers of its own");
}

Ins HelperFrame::way_in(std::int32_t room) const {
    InlineCode code;
    code.bytes = {0xE8, 0, 0, words(room, "more than 255 words of variables for the frame helper"), words(function_.pops, "more than 255 words of arguments for the frame helper")};
    Fixup& call = code.fixups.emplace_back();
    call.at = 1;
    call.kind = Fixup::Kind::NearCall;
    call.symbol = function_.frame_helper;
    Ins ins;
    ins.op = Mop::Call;
    ins.code = std::make_shared<const InlineCode>(std::move(code));
    return ins;
}

Ins HelperFrame::stack_back(std::int32_t room) const {
    constexpr std::int32_t kBelow = 4 * kWord;      // SI, DI, the bytes to take off, and where the routine goes on
    Ins ins;
    ins.op = Mop::Lea;
    ins.size = kWord;
    ins.a.kind = Operand::Kind::Register;
    ins.a.reg = SP;
    ins.b.kind = Operand::Kind::Memory;
    ins.b.base = BP;
    ins.b.value = -(above_variables(function_) + room + kBelow);
    return ins;
}

Ins HelperFrame::way_out() {
    Ins ins;
    ins.op = Mop::Return;
    return ins;
}

}  // namespace cb::build::codegen16
