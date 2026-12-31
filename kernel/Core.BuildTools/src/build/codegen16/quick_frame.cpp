#include "build/codegen16/quick_frame.hpp"

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <utility>

#include "build/codegen16/helper_frame.hpp"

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

bool has_flags(const Registers& registers) { return std::ranges::find(registers, FLAGS) != registers.end(); }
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

// (bytes that need no more said about them)
Ins plain(std::initializer_list<std::uint8_t> bytes) {
    InlineCode code;
    code.bytes = bytes;
    Ins ins = make(Mop::Call);
    ins.code = std::make_shared<const InlineCode>(std::move(code));
    return ins;
}

// The variables' places in what refers to them.
void put_places_in(Ins& ins, const std::vector<std::int32_t>& places) {
    for (Operand* o : {&ins.a, &ins.b})
        if (o->is_memory() && o->local >= 0) {
            o->value += places[static_cast<std::size_t>(o->local)];
            o->local = -1;
        }
    if (!ins.code || ins.code->in_frame.empty()) return;
    InlineCode placed = *ins.code;
    for (const InlineCode::InFrame& o : placed.in_frame) {
        const std::int32_t at = places[static_cast<std::size_t>(o.local)] + o.plus;
        placed.bytes[o.at] = static_cast<std::uint8_t>(at);
        placed.bytes[o.at + 1] = static_cast<std::uint8_t>(at >> 8);
    }
    placed.in_frame.clear();
    ins.code = std::make_shared<const InlineCode>(std::move(placed));
}

}  // namespace

namespace {

// Where the variables are, and how far below BP they end: a word that is not used, then the variables, downwards. A block's are below those of the one
// around it; those of two blocks beside each other are in one place.
struct Places {
    std::vector<std::int32_t> of;
    std::int32_t end = 0;
};

Places places_below(const Function& f, std::int32_t begin, std::int32_t to_parameters) {
    Places made{std::vector<std::int32_t>(f.locals.size(), 0), begin};
    std::vector<std::int32_t> ends(f.blocks.size(), begin);
    const auto put = [&](std::size_t i, std::int32_t& end) {
        end += (std::max(f.locals[i].size, f.locals[i].room) + 1) & ~1;
        made.of[i] = -end;
        made.end = std::max(made.end, end);
    };
    for (std::size_t i = f.locals.size(); i-- > 0;)
        if (f.locals[i].parameter && f.locals[i].passed >= 0) put(i, ends[0]);
        else if (f.locals[i].parameter) made.of[i] = f.locals[i].offset + to_parameters;
    for (std::size_t b = 0; b < f.blocks.size(); ++b) {
        if (f.blocks[b] >= 0) ends[b] = ends[static_cast<std::size_t>(f.blocks[b])];
        for (std::size_t i = 0; i < f.locals.size(); ++i)
            if (!f.locals[i].parameter && f.locals[i].block == static_cast<int>(b)) put(i, ends[b]);
    }
    for (std::size_t i = 0; i < f.locals.size(); ++i)
        if (f.locals[i].block < 0) put(i, made.end);
    return made;
}

std::vector<MachineCode::Home> homes_at(const std::vector<std::int32_t>& places, const std::vector<Reg>& in_register) {
    using Home = MachineCode::Home;
    std::vector<Home> all;
    for (std::size_t i = 0; i < places.size(); ++i) all.push_back(in_register[i] != kNoReg ? Home{Home::Kind::Register, in_register[i]} : Home{Home::Kind::Frame, places[i]});
    return all;
}

// The frame that a routine makes.
MachineCode with_helper(const Function& f, std::vector<Ins> code, const std::vector<Reg>& in_register) {
    const HelperFrame helper(f);
    const std::int32_t above = HelperFrame::above_variables(f);
    const Places places = places_below(f, above + 2, f.far_code ? 6 : 4);
    std::vector<Ins> out = {helper.way_in(places.end - above)};
    for (std::size_t i = 0; i < f.locals.size(); ++i)
        if (f.locals[i].parameter && in_register[i] != kNoReg) out.push_back(make(Mop::Mov, 2, in(in_register[i]), from_bp(places.of[i])));
    const std::size_t body = out.size();
    for (Ins& ins : code) {
        put_places_in(ins, places.of);
        out.push_back(std::move(ins));
    }
    const std::size_t way_out = out.size();
    out.push_back(helper.stack_back(places.end - above));
    out.push_back(HelperFrame::way_out());
    out[way_out].line = static_cast<std::uint16_t>(f.end_line);
    out[body].after_way_in = out[way_out].begins_way_out = true;
    MachineCode made = encode(out, f.labels, f.processor);
    made.homes = homes_at(places.of, in_register);
    return made;
}

}  // namespace

MachineCode with_frame(const Function& f, std::vector<Ins> code, const std::vector<Reg>& in_register) {
    const bool naked = f.entry == Entry::Naked, interrupt = f.entry == Entry::Interrupt, saves_all = interrupt || f.entry == Entry::SavesRegisters;
    const bool usual = !naked && !saves_all, windows = usual && f.windows_entry && f.far_code;
    const bool sets_ds = usual && !windows && f.ds_from != Function::DsFrom::Nothing, loads_ds = !naked && f.load_ds;   // (AX has it before the frame is made, or it is loaded then)
    const bool marked = windows || (usual && f.marked && f.far_code);
    const SymbolId stack_check = interrupt || naked ? 0 : f.stack_check;
    const bool ds_first = windows || ((loads_ds || sets_ds) && stack_check != 0);   // DS is pushed above the variables
    const bool ds_later = (loads_ds || sets_ds) && !ds_first;
    if (f.processor >= 3) go_over(code, f.labels);
    if (f.frame_helper != 0) return with_helper(f, std::move(code), in_register);

    constexpr std::int32_t kSaved = 18;   // (what is pushed of the registers beside BP)
    const std::int32_t to_parameters = interrupt ? 0 : (f.far_code ? 6 : 4) + (saves_all ? kSaved : 0);
    const auto [places, room] = places_below(f, ds_first ? 6 : 2, to_parameters);   // (under DS there are two words more that are not used)
    const auto homes = [&places, &in_register] { return homes_at(places, in_register); };

    std::vector<Ins> out;
    if (naked) {
        for (Ins& ins : code) {
            put_places_in(ins, places);
            out.push_back(std::move(ins));
        }
        MachineCode made = encode(out, f.labels, f.processor);
        made.homes = homes();
        return made;
    }
    const auto load_ds = [&] {
        out.push_back(make(Mop::Mov, 2, in(AX), segment_of(f.data_segment)));
        out.push_back(make(Mop::Mov, 2, in(DS), in(AX)));
    };
    const auto ds_from_ax = [&] { out.push_back(make(Mop::Mov, 2, in(DS), in(AX))); };
    const auto make_room = [&] {
        Ins& less = out.emplace_back(make(Mop::Sub, 2, in(SP), immediate(room)));
        less.full = true;
    };
    if ((windows && f.takes_ds) || (sets_ds && f.ds_from == Function::DsFrom::Ds)) {
        out.push_back(make(Mop::Mov, 2, in(AX), in(DS)));
        out.push_back(make(Mop::Nothing));
    } else if (sets_ds) out.push_back(make(Mop::Mov, 2, in(AX), f.ds_from == Function::DsFrom::Stack ? in(SS) : segment_of(f.data_segment)));
    if (marked) out.push_back(make(Mop::Inc, 2, in(BP)));
    if (usual && !marked && !ds_first && stack_check == 0 && f.processor >= 1) out.push_back(make(Mop::Enter, 2, immediate(room)));
    else {
        if (saves_all) out.push_back(f.processor >= 1 ? plain({0x60, 0x1E, 0x06}) : plain({0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x1E, 0x06}));   // (AX, CX, DX, BX, SP, BP, SI, DI, DS, ES)
        else out.push_back(make(Mop::Push, 2, in(BP)));
        out.push_back(make(Mop::Mov, 2, in(BP), in(SP)));
        if (ds_first) {
            out.push_back(make(Mop::Push, 2, in(DS)));
            if (sets_ds || (windows && f.takes_ds)) ds_from_ax();
            else if (!windows) load_ds();
        }
        if (stack_check != 0) {
            out.push_back(make(Mop::Mov, 2, in(f.check_by_cx ? CX : AX), immediate(room)));
            Ins& check = out.emplace_back(make(Mop::Call));
            check.symbol = stack_check;
            check.far_call = f.far_routines;
        } else make_room();
    }
    std::vector<Reg> saved;
    const auto gives = [&](Reg r) { return r == static_cast<Reg>(f.gives_low) || r == static_cast<Reg>(f.gives_high); };
    if (usual) {
        if (f.saves_si_di)
            for (const Reg r : {SI, DI})
                if (!gives(r)) saved.push_back(r);
        for (const Reg r : {AX, CX, DX, BX, ES}) {
            if ((f.keeps & bit(r)) == 0 || gives(r)) continue;
            const bool is_written = (r == AX && loads_ds) || std::ranges::any_of(code, [&](const Ins& ins) { return std::ranges::count(effects_of(ins).writes, r) != 0; });
            if (is_written) saved.push_back(r);
        }
    }
    for (const Reg r : saved) out.push_back(make(Mop::Push, 2, in(r)));
    if (ds_later) out.push_back(make(Mop::Push, 2, in(DS)));
    // parameters that come in registers go to their places, the last one first; those that have SI or DI go there
    // (after the others, when one comes in SI or DI itself; and all before AX is used for DS)
    const auto arrive = [&](std::size_t i, bool to_registers) {
        const Local& l = f.locals[i];
        if (!l.parameter || l.passed < 0 || (in_register[i] != kNoReg) != to_registers) return;
        const auto from = static_cast<Reg>(l.passed);
        if (to_registers) out.push_back(make(Mop::Mov, 2, in(in_register[i]), in(from)));
        else if (l.size == 1) out.push_back(make(Mop::Mov, 1, from_bp(places[i]), in(from, Operand::Part::Low)));
        else out.push_back(make(Mop::Mov, 2, from_bp(places[i]), in(from)));
        if (l.size == 4) out.push_back(make(Mop::Mov, 2, from_bp(places[i] + 2), in(DX)));
    };
    const bool in_indexes = std::ranges::any_of(f.locals, [](const Local& l) { return l.passed == SI || l.passed == DI; });
    for (std::size_t i = f.locals.size(); i-- > 0;) {
        arrive(i, false);
        if (!in_indexes) arrive(i, true);
    }
    if (in_indexes)
        for (std::size_t i = f.locals.size(); i-- > 0;) arrive(i, true);
    if (ds_later && sets_ds) ds_from_ax();
    if (loads_ds && (windows || ds_later)) load_ds();
    if (interrupt) out.push_back(plain({0xFC}));   // cld
    for (std::size_t i = 0; i < f.locals.size(); ++i)
        if (f.locals[i].parameter && f.locals[i].passed < 0 && in_register[i] != kNoReg) out.push_back(make(Mop::Mov, 2, in(in_register[i]), from_bp(places[i])));

    const std::size_t body = out.size();
    for (Ins& ins : code) {
        put_places_in(ins, places);
        out.push_back(std::move(ins));
    }

    const std::size_t way_out = out.size();
    const auto done = [&] {
        out[way_out].line = static_cast<std::uint16_t>(f.end_line);
        out[body].after_way_in = out[way_out].begins_way_out = true;
        MachineCode made = encode(out, f.labels, f.processor);
        made.homes = homes();
        return made;
    };
    if (saves_all) {
        constexpr std::int32_t kSavedAx = 18, kSavedDx = 14;
        if (!interrupt && f.result != Type::Void) {
            out.push_back(make(Mop::Mov, 2, from_bp(kSavedAx), in(AX)));
            if (size_of(f.result) == 4) out.push_back(make(Mop::Mov, 2, from_bp(kSavedDx), in(DX)));
        }
        if (ds_first) {
            out.push_back(make(Mop::Lea, 2, in(SP), from_bp(-2)));
            out.push_back(make(Mop::Pop, 2, in(DS)));
        } else out.push_back(make(Mop::Mov, 2, in(SP), in(BP)));
        out.push_back(f.processor >= 1 ? plain({0x07, 0x1F, 0x61}) : plain({0x07, 0x1F, 0x5F, 0x5E, 0x5D, 0x5B, 0x5B, 0x5A, 0x59, 0x58}));
        if (interrupt) {
            out.push_back(plain({0xCF}));   // iret
            return done();
        }
    } else {
        if (f.gives_high >= 0) {
            for (const Reg r : {DX, AX}) out.push_back(make(Mop::Push, 2, in(r)));
            for (const int r : {f.gives_low, f.gives_high}) out.push_back(make(Mop::Pop, 2, in(static_cast<Reg>(r))));
        } else if (f.gives_low >= 0 && static_cast<Reg>(f.gives_low) != AX) out.push_back(make(Mop::Mov, 2, in(static_cast<Reg>(f.gives_low)), in(AX)));
        if (f.loses_sp) out.push_back(make(Mop::Lea, 2, in(SP), from_bp(-(room + (ds_first || ds_later ? 2 : 0) + 2 * static_cast<std::int32_t>(saved.size())))));
        if (ds_later) out.push_back(make(Mop::Pop, 2, in(DS)));
        for (auto r = saved.rbegin(); r != saved.rend(); ++r) out.push_back(make(Mop::Pop, 2, in(*r)));
        if (ds_first) {
            out.push_back(make(Mop::Lea, 2, in(SP), from_bp(-2)));
            out.push_back(make(Mop::Pop, 2, in(DS)));
            out.push_back(make(Mop::Pop, 2, in(BP)));
        } else if (f.processor < 1 || marked) {
            out.push_back(make(Mop::Mov, 2, in(SP), in(BP)));
            out.push_back(make(Mop::Pop, 2, in(BP)));
        } else out.push_back(make(Mop::Leave));
        if (marked) out.push_back(make(Mop::Dec, 2, in(BP)));
    }
    Ins leave = make(Mop::Return);
    leave.far_call = f.far_code;
    leave.pops = f.pops;
    out.push_back(leave);
    return done();
}

}  // namespace cb::build::codegen16
