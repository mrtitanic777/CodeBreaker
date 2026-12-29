#include "build/codegen32/for_speed.hpp"

#include <algorithm>

namespace cb::build::codegen32 {

namespace {

// Whether something after instruction `at` looks at the flags as they are before it. (A comparison and what looks at it stand in one block.)
bool flags_wanted(const std::vector<Ins>& code, std::size_t at) {
    for (std::size_t k = at + 1; k < code.size() && code[k].op != Mop::Label; ++k) {
        const Effects e = effects_of(code[k]);
        if (e.reads_flags) return true;
        if (e.writes_flags || ends_block(code[k].op)) return false;
    }
    return false;
}

Ins make(Mop op, Operand a, Operand b, const Ins& like, int size = 4) {
    Ins i;
    i.op = op;
    i.a = a;
    i.b = b;
    i.size = size;
    i.pushed = like.pushed;
    return i;
}

}  // namespace

void shift_in_copying(Unit& u) {
    for (std::size_t at = 0; at + 1 < u.code.size(); ++at) {
        Ins& i = u.code[at];
        const Ins& next = u.code[at + 1];
        if (i.op != Mop::Mov || i.size != 4 || !i.a.is_register() || !i.b.is_register() || i.a.reg == i.b.reg || i.b.reg == ESP) continue;
        const bool doubled = next.op == Mop::Add && next.b.is_register() && next.b.reg == i.a.reg;
        const bool shifted = next.op == Mop::Shl && next.b.is_immediate() && next.b.value >= 1 && next.b.value <= 3;
        if ((!doubled && !shifted) || next.size != 4 || !next.a.is_register() || next.a.reg != i.a.reg || flags_wanted(u.code, at + 1)) continue;
        Operand m;
        m.kind = Operand::Kind::Memory;
        m.index = i.b.reg;
        m.scale = doubled ? 2 : 1 << next.b.value;
        i = make(Mop::Lea, i.a, m, i);
        u.code.erase(u.code.begin() + static_cast<std::ptrdiff_t>(at) + 1);
    }
}

void widen_in_two_steps(Unit& u) {
    std::vector<Ins> code;
    for (std::size_t at = 0; at < u.code.size(); ++at) {
        const Ins& i = u.code[at];
        const bool has_part = i.size == 2 || (i.a.is_register() && (kWithBytes & bit(i.a.reg)) != 0 && (!i.b.is_register() || (kWithBytes & bit(i.b.reg)) != 0));
        if (i.op != Mop::MovZero || !has_part || flags_wanted(u.code, at)) {
            code.push_back(i);
            continue;
        }
        const Reg r = i.a.reg;
        const std::int32_t part = i.size == 1 ? 0xFF : 0xFFFF;
        const bool of_parameter = i.size == 2 && i.b.is_memory() && i.b.local >= 0 && i.b.base == kNoReg && i.b.index == kNoReg && u.slots[static_cast<std::size_t>(i.b.local)].parameter && i.b.value == 0;
        const bool from_itself = i.b.is_register() ? i.b.reg == r : i.b.base == r || i.b.index == r;
        if (!from_itself && !of_parameter) {
            code.push_back(make(Mop::Xor, in(r), in(r), i));
            code.push_back(make(Mop::Mov, in(r), i.b, i, i.size));
            continue;
        }
        if (!i.b.is_register()) code.push_back(make(Mop::Mov, in(r), i.b, i, of_parameter ? 4 : i.size));
        code.push_back(make(Mop::And, in(r), number(part), i));
    }
    u.code = std::move(code);
}

}  // namespace cb::build::codegen32
