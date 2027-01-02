#include "verify/gate16/result16.hpp"

namespace cb::verify::gate16 {

namespace w16 = emulate::windows16;

GateResult gate_result(const w16::Trace16& t, bool wide) {
    const w16::EntryRegisters& entry = t.entry_regs;
    const std::int64_t value = static_cast<std::int64_t>(wide ? t.dx_ax : t.ax), word = value & 0xFFFF;
    if (t.unsure) return {ResultKind::Number, value, false};
    if (wide) {
        if (value == ((static_cast<std::int64_t>(entry.dx) << 16) | entry.ax)) return {ResultKind::NoResult, value, false};   // (DX:AX as they came in)
        return {ResultKind::Number, value, entry.dx == w16::kEntryDx && (value >> 16) == w16::kEntryDx};
    }
    if (entry.ds != 0 && word == entry.ds) return {ResultKind::DataSelector, value, false};
    if (word == entry.ax) return {ResultKind::NoResult, value, false};   // (AX as it came in: no result set)
    // (BX as it came in: SETUPX's 22:231C goes into its table with `xchg bx, ax`)
    if ((word == w16::kEntryBx && entry.bx == w16::kEntryBx) || (word == w16::kEntryCx && entry.cx == w16::kEntryCx)) return {ResultKind::NoResult, value, false};
    if ((word & 0xFF00) == (entry.ax & 0xFF00)) return {ResultKind::Byte, value & 0xFF, false};   // (AL set, AH the caller's: a byte result)
    return {ResultKind::Number, value, false};
}

bool same_result(const GateResult& original, const GateResult& ours) {
    if (original.kind == ResultKind::NoResult || original.kind == ResultKind::DataSelector) return true;
    if (original.kind == ours.kind && original.value == ours.value) return true;
    if (original.kind == ResultKind::Byte) return ours.kind == ResultKind::Number && (ours.value & 0xFF) == original.value;   // (the original returns a byte: AL is all)
    return original.low_word_only && ours.kind == ResultKind::Number && (original.value & 0xFFFF) == (ours.value & 0xFFFF);
}

bool loads_segment(std::string_view insn) {
    for (const std::string_view start : {"mov es, ", "mov ds, ", "les ", "lds ", "pop es", "pop ds"})
        if (insn.starts_with(start)) return true;
    return false;
}

}  // namespace cb::verify::gate16
