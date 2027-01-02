// endless.cpp -- a run that will never end, known by its state coming back.
//
// A function that waits for something no stand-in ever gives (`while (!GetMessage(...))`, a list whose next entry is itself) goes round until the
// step limit, and those rounds were most of what a judge emulated. A processor's next step follows from its registers and memory alone: when the
// registers, the stack and everything written come back to what they were, and no call in between is answered by its number, the round is made
// again and again. The run is then ended where the limit would have ended it, with the same record.
//
// The places looked at double their distance (Brent's way), so that a round of any length is found soon after it is as long as what came before.
#include <algorithm>

#include "emulate/tracer/run.hpp"

namespace cb::emulate::tracer {

namespace {

constexpr int64_t FIRST_LOOK = 128;           // instructions before the first place is kept
constexpr uint64_t BELOW = 0x2000;            // of what earlier calls left below the stack pointer, where a later one may read it
constexpr int REGISTERS[Endless::REGISTERS] = {UC_X86_REG_ESP, UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_ESI,
                                               UC_X86_REG_EDI, UC_X86_REG_EBP, UC_X86_REG_EFLAGS, UC_X86_REG_FPSW, UC_X86_REG_FPCW, UC_X86_REG_FPTAG,
                                               UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_FS, UC_X86_REG_GS};
constexpr int NUMBERS[Endless::NUMBERS] = {UC_X86_REG_FP0, UC_X86_REG_FP1, UC_X86_REG_FP2, UC_X86_REG_FP3, UC_X86_REG_FP4, UC_X86_REG_FP5,
                                           UC_X86_REG_FP6, UC_X86_REG_FP7, UC_X86_REG_XMM0, UC_X86_REG_XMM1, UC_X86_REG_XMM2, UC_X86_REG_XMM3,
                                           UC_X86_REG_XMM4, UC_X86_REG_XMM5, UC_X86_REG_XMM6, UC_X86_REG_XMM7};

// The stack from a little below its pointer up; false: the pointer is not in it.
bool read_stack(Run *r, uint64_t esp, std::vector<uint8_t> &out) {
    if (esp < r->quiet_lo || esp >= r->quiet_hi)
        return false;
    const uint64_t from = std::max(r->quiet_lo, esp - std::min(esp, BELOW));
    out.resize(size_t(r->quiet_hi - from));
    return ucl().mem_read(r->uc, from, out.data(), out.size()) == UC_ERR_OK;
}

std::array<uint64_t, 2 * Endless::NUMBERS> read_numbers(Run *r) {
    std::array<uint64_t, 2 * Endless::NUMBERS> out{};
    for (size_t i = 0; i < Endless::NUMBERS; i++) {
        uint64_t v[8] = {0};
        ucl().reg_read(r->uc, NUMBERS[i], v);
        out[2 * i] = v[0];
        out[2 * i + 1] = v[1];
    }
    return out;
}

void keep(Run *r, uint64_t address) {
    Endless &e = r->endless;
    e.at = address;
    e.kept = false;
    for (size_t i = 0; i < Endless::REGISTERS; i++)
        e.registers[i] = reg(r->uc, REGISTERS[i]);
    if (!read_stack(r, e.registers[0], e.stack))
        return;
    e.numbers = read_numbers(r);
    e.kept = true;
    e.insns = r->insn_count;
    e.writes = r->lean_seen;
    e.calls = r->napi_calls;
    e.by_call = r->counted_calls;
    e.entered = r->stubbed;
    e.counted = r->counted;
    e.bogus = r->bogus;
    e.by_turn = r->given_by_turn;
    e.by_host = r->given_by_host;
    e.mapped = r->mapped.size();
}

// As the step limit ends a run.
void end_at_the_limit(Run *r) {
    r->insn_count = std::max(r->insn_count, r->insn_cap);
    r->last = nullptr;
    r->truncated = true;
    r->stop();
}

// Whether the last `words` of what was written are the same as the `words` before them: the same values at the same places.
bool written_twice(const std::vector<uint64_t> &rows, size_t words) {
    constexpr size_t WRITTEN_FROM = 3;         // (the instruction, which a fast run does not know)
    if (rows.size() < 2 * words)
        return false;
    const uint64_t *const last = rows.data() + rows.size() - words, *const before = last - words;
    for (size_t i = 0; i < words; i++)
        if (i % CBT_LEAN_WORDS != WRITTEN_FROM && last[i] != before[i])
            return false;
    return true;
}

}  // namespace

bool never_ends(Run *r, uint64_t address) {
    Endless &e = r->endless;
    if (!r->lean || !r->quiet || r->dirty || r->unique || r->stack_log || r->shadow || r->entered)
        return false;
    if (r->insn_count >= e.next) {
        e.next = std::max(FIRST_LOOK, 2 * r->insn_count);
        if (r->insn_count >= FIRST_LOOK)
            keep(r, address);
        e.rounds = 0;
        return false;
    }
    if (!e.kept || address != e.at)
        return false;
    for (size_t i = 0; i < Endless::REGISTERS; i++)
        if (reg(r->uc, REGISTERS[i]) != e.registers[i])
            return false;
    std::vector<uint8_t> stack;
    if (!read_stack(r, e.registers[0], stack) || stack != e.stack || read_numbers(r) != e.numbers)
        return false;

    // Here as it was there. Out of the stack, nothing may have been given by a call's number and no page be new; and what was written in one round must
    // be written again in the next, the same values at the same places: the memory is then what it was a round ago.
    const int64_t wrote = r->lean_seen - e.writes;
    bool again = r->lean_seen <= MAX_MEM && r->given_by_turn == e.by_turn && r->mapped.size() == e.mapped && r->bogus == e.bogus;
    // A call in the round is answered as it was only when nothing goes by how many there were: the answers in order are used up, and so are the turns
    // that give something back, the record of calls is full, and so is that of the calls whose arguments are counted by what the original's took.
    if (r->stubbed != e.entered)
        again = again && e.calls >= MAX_CALLS && e.counted >= std::max<int64_t>(int64_t(r->in_order.size()), native_trace::kTurns) &&
                (r->counted_calls == e.by_call || e.by_call >= MAX_CALLS);
    if (wrote != 0 || r->given_by_host != e.by_host)
        again = again && e.rounds > 0 && wrote == e.round_writes && written_twice(r->writes_rec, size_t(wrote) * CBT_LEAN_WORDS);
    if (again) {
        r->lean_seen += wrote * ((r->insn_cap - r->insn_count) / (r->insn_count - e.insns));   // (of the rounds not made)
        end_at_the_limit(r);
        return true;
    }
    keep(r, address);
    e.rounds++;
    e.round_writes = wrote;
    return false;
}

// A function that calls itself without end comes back to nothing: each round lies lower in the stack. Past a run's common limit, out of the stack
// altogether, it is ended too -- it would go on through pages mapped for it one by one.
bool left_the_stack(Run *r) {
    constexpr int64_t COMMON = 20000, EVERY = 1024;   // (emulator::kMaxInsns: a run that returns within it is never looked at)
    Endless &e = r->endless;
    if (r->insn_count < e.look_at_stack)
        return false;
    e.look_at_stack = std::max(COMMON + 1, r->insn_count + EVERY);
    if (r->insn_count <= COMMON || !r->lean || !r->quiet || r->shadow || reg(r->uc, UC_X86_REG_ESP) >= r->quiet_lo)
        return false;
    r->lean_seen = std::max(r->lean_seen, MAX_MEM + 1);   // (its pushes are writes out of the stack by now, more than are written down)
    end_at_the_limit(r);
    return true;
}

}  // namespace cb::emulate::tracer
