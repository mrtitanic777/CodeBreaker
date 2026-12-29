#include "build/codegen16/quick_frame.hpp"

#include <algorithm>
#include <utility>

namespace cb::build::codegen16 {

namespace {

Ins make(Mop op, int size = 2, Operand a = {}, Operand b = {}) {
    Ins ins;
    ins.op = op;
    ins.size = size;
    ins.a = a;
    ins.b = b;
    return ins;
}
Operand from_bp(std::int32_t value) {
    Operand o;
    o.kind = Operand::Kind::Memory;
    o.base = BP;
    o.value = value;
    return o;
}

bool has_flags(const std::vector<Reg>& registers) { return std::ranges::find(registers, FLAGS) != registers.end(); }
bool changes_flags(const Ins& ins) {
    return has_flags(effects_of(ins).writes);
}
bool reads_flags(const Ins& ins) {
    return has_flags(effects_of(ins).reads);
}
bool flags_are_free(const std::vector<Ins>& code, std::size_t at) {
    for (std::size_t i = at; i < code.size(); ++i) {
        if (reads_flags(code[i])) return false;
        if (changes_flags(code[i]) || code[i].op == Mop::Label || code[i].op == Mop::Jump) return true;
    }
    return true;
}

// Only for the 80386 this code is gone over once more: no jumps to what follows, registers cleared by xor, doubled by add, inc and dec, and even places after jumps.
void go_over(std::vector<Ins>& code, int labels) {
    for (bool again = true; again;) {
        again = false;
        std::vector<int> leads(static_cast<std::size_t>(labels), 0);
        for (const Ins& ins : code) {
            if ((ins.op == Mop::Jump || ins.op == Mop::JumpIf) && ins.label >= 0) ++leads[static_cast<std::size_t>(ins.label)];
            for (const int t : ins.targets) ++leads[static_cast<std::size_t>(t)];
        }
        std::vector<Ins> out;
        for (std::size_t i = 0; i < code.size(); ++i) {
            const Ins& ins = code[i];
            const auto follows = [&](int label, std::size_t from) {
                while (from < code.size() && code[from].op == Mop::Label)
                    if (code[from++].label == label) return true;
                return false;
            };
            const bool is_jump = ins.op == Mop::Jump || ins.op == Mop::JumpIf;
            const bool unreached = !out.empty() && (out.back().op == Mop::Jump || out.back().op == Mop::JumpTable) && ins.op == Mop::Jump;
            if (unreached || (is_jump && follows(ins.label, i + 1)) || (ins.op == Mop::Label && leads[static_cast<std::size_t>(ins.label)] == 0)) {
                again = true;
                continue;
            }
            if (ins.op == Mop::JumpIf && i + 1 < code.size() && code[i + 1].op == Mop::Jump && follows(ins.label, i + 2)) {
                Ins other = ins;
                other.condition = opposite(ins.condition);
                other.label = code[i + 1].label;
                out.push_back(std::move(other));
                ++i;
                again = true;
                continue;
            }
            out.push_back(ins);
        }
        code = std::move(out);
    }
    std::vector<Ins> out;
    for (std::size_t i = 0; i < code.size(); ++i) {
        Ins ins = code[i];
        const bool whole = ins.size == 2 && ins.a.is_register() && !is_segment(ins.a.reg);
        if (ins.op == Mop::Mov && whole && ins.b.is_constant() && ins.b.value == 0 && flags_are_free(code, i + 1)) {
            ins.op = Mop::Xor;
            ins.b = ins.a;
        } else if (ins.op == Mop::Shl && whole && ins.b.is_constant() && ins.b.value == 1) {
            ins.op = Mop::Add;
            ins.b = ins.a;
        } else if ((ins.op == Mop::Add || ins.op == Mop::Sub) && ins.b.is_constant() && ins.b.symbol == 0 && (ins.b.value == 1 || ins.b.value == -1) && flags_are_free(code, i + 1)) {
            ins.op = (ins.op == Mop::Add) == (ins.b.value == 1) ? Mop::Inc : Mop::Dec;
            ins.b = {};
        }
        const bool leaves = ins.op == Mop::Jump;
        out.push_back(std::move(ins));
        if (leaves && i + 1 < code.size()) out.push_back(make(Mop::Align));
    }
    code = std::move(out);
}

}  // namespace

MachineCode with_frame(const Function& f, std::vector<Ins> code, const std::vector<Reg>& in_register) {
    const bool windows = f.windows_entry && f.far_code;
    const bool ds_first = windows || (f.load_ds && f.stack_check != 0);   // DS is pushed above the variables
    if (f.processor >= 3) go_over(code, f.labels);

    // a word that is not used, then the variables, downwards; under DS there are two more
    // (a block's below those of the one around it; those of two blocks beside each other are in one place)
    std::int32_t room = ds_first ? 6 : 2;
    std::vector<std::int32_t> places(f.locals.size(), 0), ends(f.blocks.size(), room);
    const auto put = [&](std::size_t i, std::int32_t& end) {
        end += (std::max(f.locals[i].size, f.locals[i].room) + 1) & ~1;
        places[i] = -end;
        room = std::max(room, end);
    };
    for (std::size_t i = f.locals.size(); i-- > 0;)
        if (f.locals[i].parameter && f.locals[i].passed >= 0) put(i, ends[0]);
        else if (f.locals[i].parameter) places[i] = f.locals[i].offset + (f.far_code ? 6 : 4);
    for (std::size_t b = 0; b < f.blocks.size(); ++b) {
        if (f.blocks[b] >= 0) ends[b] = ends[static_cast<std::size_t>(f.blocks[b])];
        for (std::size_t i = 0; i < f.locals.size(); ++i)
            if (!f.locals[i].parameter && f.locals[i].block == static_cast<int>(b)) put(i, ends[b]);
    }
    for (std::size_t i = 0; i < f.locals.size(); ++i)
        if (f.locals[i].block < 0) put(i, room);

    std::vector<Ins> out;
    const auto load_ds = [&] {
        out.push_back(make(Mop::Mov, 2, in(AX), segment_of(f.data_segment)));
        out.push_back(make(Mop::Mov, 2, in(DS), in(AX)));
    };
    if (windows) {
        out.push_back(make(Mop::Mov, 2, in(AX), in(DS)));
        out.push_back(make(Mop::Nothing));
        out.push_back(make(Mop::Inc, 2, in(BP)));
    }
    if (!ds_first && f.stack_check == 0 && f.processor >= 1) out.push_back(make(Mop::Enter, 2, immediate(room)));
    else {
        out.push_back(make(Mop::Push, 2, in(BP)));
        out.push_back(make(Mop::Mov, 2, in(BP), in(SP)));
        if (windows) {
            out.push_back(make(Mop::Push, 2, in(DS)));
            out.push_back(make(Mop::Mov, 2, in(DS), in(AX)));
        } else if (ds_first) {
            out.push_back(make(Mop::Push, 2, in(DS)));
            load_ds();
        }
        if (f.stack_check) {
            out.push_back(make(Mop::Mov, 2, in(f.check_by_cx ? CX : AX), immediate(room)));
            Ins& check = out.emplace_back(make(Mop::Call));
            check.symbol = f.stack_check;
            check.far_call = f.far_routines;
        } else {
            Ins& less = out.emplace_back(make(Mop::Sub, 2, in(SP), immediate(room)));
            less.full = true;
        }
    }
    int saved = 0;   // bytes
    if (f.saves_si_di) {
        out.push_back(make(Mop::Push, 2, in(SI)));
        out.push_back(make(Mop::Push, 2, in(DI)));
        saved = 4;
    }
    if (f.load_ds && (windows || !ds_first)) {
        if (!windows) {
            out.push_back(make(Mop::Push, 2, in(DS)));
            saved += 2;
        }
        load_ds();
    }
    // parameters that come in registers go to their places, the last one first; those that have SI or DI go there
    for (std::size_t i = f.locals.size(); i-- > 0;) {
        const Local& l = f.locals[i];
        if (!l.parameter || l.passed < 0) continue;
        const auto from = static_cast<Reg>(l.passed);
        if (in_register[i] != kNoReg) out.push_back(make(Mop::Mov, 2, in(in_register[i]), in(from)));
        else if (l.size == 1) out.push_back(make(Mop::Mov, 1, from_bp(places[i]), in(from, Operand::Part::Low)));
        else out.push_back(make(Mop::Mov, 2, from_bp(places[i]), in(from)));
        if (l.size == 4) out.push_back(make(Mop::Mov, 2, from_bp(places[i] + 2), in(DX)));
    }
    for (std::size_t i = 0; i < f.locals.size(); ++i)
        if (f.locals[i].parameter && f.locals[i].passed < 0 && in_register[i] != kNoReg) out.push_back(make(Mop::Mov, 2, in(in_register[i]), from_bp(places[i])));

    for (Ins& ins : code) {
        for (Operand* o : {&ins.a, &ins.b})
            if (o->is_memory() && o->local >= 0) {
                o->value += places[static_cast<std::size_t>(o->local)];
                o->local = -1;
            }
        out.push_back(std::move(ins));
    }

    if (f.loses_sp) out.push_back(make(Mop::Lea, 2, in(SP), from_bp(-(room + (ds_first ? 2 : 0) + saved))));
    if (f.load_ds && !ds_first) out.push_back(make(Mop::Pop, 2, in(DS)));
    if (f.saves_si_di) {
        out.push_back(make(Mop::Pop, 2, in(DI)));
        out.push_back(make(Mop::Pop, 2, in(SI)));
    }
    if (ds_first) {
        out.push_back(make(Mop::Lea, 2, in(SP), from_bp(-2)));
        out.push_back(make(Mop::Pop, 2, in(DS)));
        out.push_back(make(Mop::Pop, 2, in(BP)));
        if (windows) out.push_back(make(Mop::Dec, 2, in(BP)));
    } else if (f.processor < 1) {
        out.push_back(make(Mop::Mov, 2, in(SP), in(BP)));
        out.push_back(make(Mop::Pop, 2, in(BP)));
    } else out.push_back(make(Mop::Leave));
    Ins leave = make(Mop::Return);
    leave.far_call = f.far_code;
    leave.pops = f.pops;
    out.push_back(leave);
    return encode(out, f.labels, f.processor);
}

}  // namespace cb::build::codegen16
