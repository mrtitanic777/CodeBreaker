#include "build/codegen32/frame.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace cb::build::codegen32 {

namespace {

constexpr std::array<Reg, 4> kKept{EBX, ESI, EDI, EBP};

template <class F>
void each_slot(Unit& u, F&& f) {
    for (Ins& i : u.code)
        for (Operand* o : {&i.a, &i.b, &i.c})
            if (o->is_memory() && o->local >= 0) f(*o, u.slots[static_cast<std::size_t>(o->local)]);
}

int lay_out(Unit& u) {
    std::vector<bool> used(u.slots.size(), false);
    each_slot(u, [&](Operand& o, Slot&) { used[static_cast<std::size_t>(o.local)] = true; });
    int size = 0;
    for (std::size_t i = 0; i < u.slots.size(); ++i) {
        Slot& s = u.slots[i];
        if (s.parameter || !used[i]) continue;
        s.offset = size;
        size += (s.size + 3) & ~3;
    }
    return size;
}

}  // namespace

void add_entry_and_exit(Unit& u) {
    const int room = lay_out(u);
    RegSet written = 0;
    for (const Ins& i : u.code)
        for (const Reg r : effects_of(i).writes) written |= bit(r);
    std::vector<Ins> code;
    const auto put = [&](Mop op, Operand a, Operand b = {}) {
        Ins i;
        i.op = op;
        i.a = a;
        i.b = b;
        code.push_back(i);
    };
    u.entry = room;
    if (room != 0) put(Mop::Sub, in(ESP), number(room));
    for (const Reg r : kKept)
        if (written & bit(r)) {
            put(Mop::Push, in(r));
            u.entry += 4;
        }
    for (const Ins& i : u.code) {
        if (i.op == Mop::Return) {
            for (std::size_t k = kKept.size(); k-- > 0;)
                if (written & bit(kKept[k])) put(Mop::Pop, in(kKept[k]));
            if (room != 0) put(Mop::Add, in(ESP), number(room));
        }
        code.push_back(i);
    }
    u.code = std::move(code);
}

void place_operands(Unit& u) {
    const int room = lay_out(u);
    std::vector<int> at_label(static_cast<std::size_t>(u.labels), -1);
    int depth = 0;      // the bytes between ESP and the return address
    bool known = true;
    const auto reach = [&](int label) {
        int& there = at_label[static_cast<std::size_t>(label)];
        if (there >= 0 && there != depth) throw std::logic_error("two depths of the stack at one place");
        there = depth;
    };
    for (Ins& i : u.code) {
        if (i.op == Mop::Label) {
            if (known) reach(i.label);
            else if (at_label[static_cast<std::size_t>(i.label)] >= 0) depth = at_label[static_cast<std::size_t>(i.label)];
            else depth = u.entry;      // (only reached from below: a loop's, between statements)
            known = true;
        }
        for (Operand* o : {&i.a, &i.b, &i.c}) {
            if (!o->is_memory() || o->local < 0) continue;
            const Slot& s = u.slots[static_cast<std::size_t>(o->local)];
            o->value += s.parameter ? depth + 4 + s.offset : depth - room + s.offset;
            o->local = -1;
            if (o->base != kNoReg && o->index != kNoReg) throw std::logic_error("an address of three registers");
            if (o->base == kNoReg) o->base = ESP;
            else if (o->scale == 1) {
                o->index = o->base;
                o->base = ESP;
            }
        }
        switch (i.op) {
        case Mop::Push: depth += 4; break;
        case Mop::Pop: depth -= 4; break;
        case Mop::Call: case Mop::CallThrough: depth -= i.pops; break;
        case Mop::Add: if (i.a.is_register() && i.a.reg == ESP) depth -= i.b.value; break;
        case Mop::Sub: if (i.a.is_register() && i.a.reg == ESP) depth += i.b.value; break;
        case Mop::Jump: reach(i.label); known = false; break;
        case Mop::JumpIf: reach(i.label); break;
        case Mop::Return: known = false; break;
        default: break;
        }
    }
}

}  // namespace cb::build::codegen32
