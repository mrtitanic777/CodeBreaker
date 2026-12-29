#include "build/codegen16/machine.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <stdexcept>
#include <string_view>

#include "build/codegen16/floats.hpp"

namespace cb::build::codegen16 {

Condition condition_of(Relation r, bool with_sign) {
    switch (r) {
    case Relation::Equal: return Condition::Equal;
    case Relation::NotEqual: return Condition::NotEqual;
    case Relation::Less: return with_sign ? Condition::Less : Condition::Below;
    case Relation::LessEqual: return with_sign ? Condition::LessEqual : Condition::BelowEqual;
    case Relation::Greater: return with_sign ? Condition::Greater : Condition::Above;
    case Relation::GreaterEqual: return with_sign ? Condition::GreaterEqual : Condition::AboveEqual;
    }
    return Condition::Equal;
}

Operand in(Reg r, Operand::Part part) {
    Operand o;
    o.kind = Operand::Kind::Register;
    o.reg = r;
    o.part = part;
    return o;
}
Operand immediate(std::int32_t value) {
    Operand o;
    o.kind = Operand::Kind::Immediate;
    o.value = value;
    return o;
}
Operand address_of(SymbolId symbol, std::int32_t value) {
    Operand o = immediate(value);
    o.symbol = symbol;
    return o;
}
Operand segment_of(SymbolId symbol) {
    Operand o = address_of(symbol, 0);
    o.of_segment = true;
    return o;
}

namespace {

// `E`: Effects, or something made in the same way.
template <class E>
E find_effects(const Ins& ins) {
    E e;
    const auto read = [&](const Operand& o) {
        if (o.is_register()) e.reads.push_back(o.reg);
        if (o.is_memory()) {
            for (const Reg r : {o.base, o.index, o.segment})
                if (r != kNoReg) e.reads.push_back(r);
            e.reads_memory = true;
        }
    };
    const auto write = [&](const Operand& o) {
        if (o.is_register()) {
            e.writes.push_back(o.reg);
            if (o.part != Operand::Part::Word && !ins.whole) e.reads.push_back(o.reg);
        }
        if (o.is_memory()) {
            for (const Reg r : {o.base, o.index, o.segment})
                if (r != kNoReg) e.reads.push_back(r);
            e.writes_memory = true;
        }
    };
    const auto change = [&](const Operand& o) {
        read(o);
        write(o);
    };
    switch (ins.op) {
    case Mop::Mov: case Mop::Movsx: read(ins.b); write(ins.a); break;
    case Mop::Lea:
        for (const Reg r : {ins.b.base, ins.b.index})
            if (r != kNoReg) e.reads.push_back(r);
        write(ins.a);
        break;
    case Mop::Les: read(ins.b); write(ins.a); e.writes.push_back(ES); break;
    case Mop::X87:
        if (ins.a.is_memory()) {   // (written or read: it does not matter which)
            read(ins.a);
            write(ins.a);
        }
        if (ins.x87 == x87::kStatusInAx) e.writes.push_back(AX);
        break;
    case Mop::Lahf:
        e.reads.push_back(FLAGS);
        e.writes.push_back(AX);
        break;
    case Mop::Lds: read(ins.b); write(ins.a); e.writes.push_back(DS); break;
    case Mop::InPlace: {
        // ES:DI: what is searched for its end; DS:SI: the other one. AX: 0
        const bool compares = ins.library == Library::Strcmp || ins.library == Library::Memcmp;
        for (const Reg r : {CX, SI, DI, ES, DS}) e.reads.push_back(r);
        for (const Reg r : {CX, SI, DI, FLAGS}) e.writes.push_back(r);
        if (ins.library != Library::Memcpy && ins.library != Library::Memcmp) e.reads.push_back(AX);
        if (compares) e.writes.push_back(AX);
        if (ins.library == Library::Strcat) e.writes.push_back(BX);
        if (ins.crosses)
            for (const Reg r : {ES, DS}) e.writes.push_back(r);
        e.reads_memory = true;
        e.writes_memory = !compares || ins.crosses;
        break;
    }
    case Mop::Adc: case Mop::Sbb:
        e.reads.push_back(FLAGS);
        [[fallthrough]];
    case Mop::Add: case Mop::Or: case Mop::And: case Mop::Sub: case Mop::Xor: {
        // (sub r,r and xor r,r read nothing; sbb r,r reads only the carry)
        const bool same = ins.a.is_register() && ins.a == ins.b && (ins.op == Mop::Sub || ins.op == Mop::Xor || ins.op == Mop::Sbb);
        if (same) write(ins.a);
        else {
            read(ins.b);
            change(ins.a);
        }
        e.writes.push_back(FLAGS);
        break;
    }
    case Mop::Cmp: case Mop::Test: read(ins.a); read(ins.b); e.writes.push_back(FLAGS); break;
    case Mop::Inc: case Mop::Dec: case Mop::Neg: change(ins.a); e.writes.push_back(FLAGS); break;
    case Mop::Not: change(ins.a); break;
    case Mop::ImulBy: read(ins.b); write(ins.a); e.writes.push_back(FLAGS); break;
    case Mop::Mul: case Mop::Imul:
        read(ins.a);
        e.reads.push_back(AX);
        e.writes.push_back(AX);
        if (ins.size != 1) e.writes.push_back(DX);
        e.writes.push_back(FLAGS);
        break;
    case Mop::Div: case Mop::Idiv:
        read(ins.a);
        e.reads.push_back(AX);
        e.writes.push_back(AX);
        if (ins.size != 1) {
            e.reads.push_back(DX);
            e.writes.push_back(DX);
        }
        e.writes.push_back(FLAGS);
        break;
    case Mop::Rcl: case Mop::Rcr:
        e.reads.push_back(FLAGS);
        [[fallthrough]];
    case Mop::Shl: case Mop::Shr: case Mop::Sar: case Mop::Rol: case Mop::Ror: read(ins.b); change(ins.a); e.writes.push_back(FLAGS); break;
    case Mop::Cbw: e.reads.push_back(AX); e.writes.push_back(AX); break;
    case Mop::Cwd: case Mop::Cdq: e.reads.push_back(AX); e.writes.push_back(DX); break;
    case Mop::Push: read(ins.a); e.writes_memory = true; break;
    case Mop::Pop: write(ins.a); e.reads_memory = true; break;
    case Mop::Xchg: change(ins.a); change(ins.b); break;
    case Mop::CallThrough: read(ins.a); [[fallthrough]];
    case Mop::Call:
        for (const Reg r : {AX, CX, DX, BX, ES, SI, DI, DS})
            if (ins.takes & bit(r)) e.reads.push_back(r);
        for (const Reg r : {AX, CX, DX, BX, ES})
            if (r != ES || !ins.keeps_segment) e.writes.push_back(r);
        for (const Reg r : {SI, DI})
            if (ins.loses & bit(r)) e.writes.push_back(r);
        e.writes.push_back(FLAGS);
        e.reads_memory = e.writes_memory = true;
        break;
    case Mop::JumpIf: e.reads.push_back(FLAGS); break;
    case Mop::Cmc:
        e.reads.push_back(FLAGS);
        e.writes.push_back(FLAGS);
        break;
    case Mop::JumpTable: read(ins.a); break;
    case Mop::RepneScas:
        for (const Reg r : {AX, CX, DI, ES, FLAGS}) e.reads.push_back(r);   // (with a count of 0 it leaves the flags alone)
        for (const Reg r : {CX, DI, FLAGS}) e.writes.push_back(r);
        e.reads_memory = true;
        break;
    case Mop::RepStos:
        e.reads.push_back(CX);
        e.writes.push_back(CX);
        [[fallthrough]];
    case Mop::Stos:
        for (const Reg r : {AX, DI, ES}) e.reads.push_back(r);
        e.writes.push_back(DI);
        e.writes_memory = true;
        break;
    case Mop::RepMovs:
        e.reads.push_back(CX);
        e.writes.push_back(CX);
        [[fallthrough]];
    case Mop::Movs:
        for (const Reg r : {SI, DI, ES, DS}) e.reads.push_back(r);
        for (const Reg r : {SI, DI}) e.writes.push_back(r);
        e.reads_memory = e.writes_memory = true;
        break;
    case Mop::Return:
        for (const Reg r : {AX, DX})
            if (ins.gives & bit(r)) e.reads.push_back(r);
        break;
    case Mop::Jump: case Mop::Label: case Mop::Enter: case Mop::Leave: case Mop::Nothing: case Mop::Align: break;
    }
    return e;
}

struct EffectBits {
    struct Bits {
        std::uint64_t bits = 0;
        void push_back(Reg r) { bits |= std::uint64_t{1} << r; }
    };
    Bits reads, writes;
    bool reads_memory = false, writes_memory = false;
};

}  // namespace

Effects effects_of(const Ins& ins) { return find_effects<Effects>(ins); }

bool same_instruction(const Ins& x, const Ins& y) {
    if (x.op != y.op || x.size != y.size || x.a != y.a || x.b != y.b) return false;   // (most differ here, before anything is copied)
    if (x.code != y.code && (!x.code || !y.code || *x.code != *y.code)) return false;
    const auto without_notes = [](Ins ins) {
        ins.line = ins.block = 0;
        ins.after_way_in = ins.begins_way_out = ins.at_entry = false;
        ins.lazy = ins.of_variable = ins.of_halves = ins.of_long = false;
        ins.code = nullptr;
        return ins;
    };
    return without_notes(x) == without_notes(y);
}
RegisterBits register_bits_of(const Ins& ins) {
    const EffectBits e = find_effects<EffectBits>(ins);
    return {e.reads.bits, e.writes.bits};
}

namespace {

class Encoder {
public:
    Encoder(const std::vector<Ins>& code, int labels, int processor) : code_(code), at_(static_cast<std::size_t>(labels), 0), processor_(processor) {}

    // The instructions of a function of the library that is done in place.
    void in_place(const Ins& ins) {
        const auto bytes = [&](std::initializer_list<int> some) {
            for (const int b : some) byte(b);
        };
        const auto find_end = [&] { bytes({0xF2, 0xAE, 0xF7, 0xD1}); };                                  // repne scasb; not cx
        const auto back = [&] { bytes({0x2B, 0xF9}); };                                                  // sub di,cx
        const auto change_places = [&] {                                                                 // xchg di,si; push ds; push es; pop ds; pop es
            bytes({0x87, 0xFE});
            if (ins.crosses) bytes({0x1E, 0x06, 0x1F, 0x07});
        };
        const auto copy = [&] { bytes({0xD1, 0xE9, 0xF3, 0xA5, 0x13, 0xC9, 0xF3, 0xA4}); };              // shr cx,1; rep movsw; adc cx,cx; rep movsb
        const auto compare = [&] { bytes({0xF3, 0xA6, 0x74, 0x05, 0x1B, 0xC0, 0x1D, 0xFF, 0xFF}); };     // repe cmpsb; jz past; sbb ax,ax; sbb ax,-1
        switch (ins.library) {
        case Library::Strcpy: find_end(); back(); change_places(); copy(); break;
        case Library::Strcat:
            find_end();
            back();
            bytes({0x8B, 0xD9});                                                                         // mov bx,cx
            change_places();
            bytes({0xB9, 0xFF, 0xFF, 0xF2, 0xAE, 0x4F, 0x8B, 0xCB});                                     // mov cx,-1; repne scasb; dec di; mov cx,bx
            copy();
            break;
        case Library::Strcmp: find_end(); back(); compare(); break;
        case Library::Memcpy: copy(); break;
        case Library::Memcmp: bytes({0x33, 0xC0}); compare(); break;                                     // xor ax,ax: no bytes are the same
        case Library::Strlen: case Library::Memset: case Library::None: break;   // (these are made of instructions of their own)
        }
    }

    MachineCode run() {
        // Jumps start short and grow: no jump gets shorter by it, so this ends.
        long_.assign(code_.size(), false);
        for (std::size_t i = 0; i < code_.size(); ++i) long_[i] = code_[i].full;
        for (bool again = true; again;) {
            again = false;
            pass();
            for (std::size_t i = 0; i < code_.size(); ++i) {
                const Ins& ins = code_[i];
                if ((ins.op != Mop::Jump && ins.op != Mop::JumpIf) || long_[i]) continue;
                const int distance = at_[static_cast<std::size_t>(ins.label)] - (start_[i] + 2);
                if (distance < -128 || distance > 127) long_[i] = again = true;
            }
        }
        is_placed_ = true;
        pass();   // (with every label's final place)
        lines();
        parts();
        return std::move(out_);
    }

private:
    // The way out has the line of its return.
    void lines() {
        std::vector<std::uint16_t> line(code_.size());
        for (std::size_t i = 0; i < code_.size(); ++i) line[i] = code_[i].line;
        for (std::size_t i = code_.size(); i-- > 0;) {
            const bool leads_out = code_[i].op == Mop::Pop || code_[i].op == Mop::Leave;
            if (line[i] == 0 && leads_out && i + 1 < code_.size()) line[i] = line[i + 1];
        }
        int now = 0;
        for (std::size_t i = 0; i < code_.size(); ++i) {
            const int end = i + 1 < code_.size() ? start_[i + 1] : here();
            if (line[i] == 0 || line[i] == now || start_[i] == end) continue;
            now = line[i];
            out_.lines.push_back({static_cast<std::uint32_t>(start_[i]), now});
        }
    }
    void parts() {
        out_.end = static_cast<std::uint32_t>(here());
        for (std::size_t i = 0; i < code_.size(); ++i) {
            const auto begin = static_cast<std::uint32_t>(start_[i]), end = static_cast<std::uint32_t>(i + 1 < code_.size() ? start_[i + 1] : here());
            if (code_[i].after_way_in) out_.body = begin;
            if (code_[i].begins_way_out) out_.end = begin;
            const int block = code_[i].block;
            if (block == 0 || begin == end) continue;
            const auto known = std::ranges::find(out_.blocks, block, &MachineCode::Block::number);
            if (known == out_.blocks.end()) {
                out_.blocks.push_back({block, begin, end});
                continue;
            }
            known->begin = std::min(known->begin, begin);
            known->end = std::max(known->end, end);
        }
    }
    void pass() {
        out_ = {};
        start_.assign(code_.size(), 0);
        entries_.clear();
        for (std::size_t i = 0; i < code_.size(); ++i) {
            start_[i] = here();
            one(code_[i], long_[i]);
        }
        for (const auto& [at, label] : entries_) out_.fixups.push_back({at, Fixup::Kind::Offset, kThisFunction, at_[static_cast<std::size_t>(label)]});
    }

    int here() const { return static_cast<int>(out_.bytes.size()); }
    void byte(int v) { out_.bytes.push_back(static_cast<std::uint8_t>(v)); }
    void word(int v) {
        byte(v & 0xFF);
        byte((v >> 8) & 0xFF);
    }
    [[noreturn]] static void impossible(const Ins& ins) { throw std::logic_error("codegen16: no such instruction: " + text_of({ins})); }

    static int number(const Operand& o) {
        if (o.reg >= ES) return o.reg - ES;
        if (o.part == Operand::Part::Word) return o.reg;
        return o.reg + (o.part == Operand::Part::High ? 4 : 0);
    }

    void fixup(const Operand& o) {
        out_.fixups.push_back({static_cast<std::uint32_t>(here()), o.of_segment ? Fixup::Kind::Segment : Fixup::Kind::Offset, o.symbol, o.of_segment ? 0 : o.value});
        word(0);
    }
    void prefix(const Operand& o) {
        if (!o.is_memory() || o.segment == kNoReg) return;
        const Reg usual = o.base == BP ? SS : DS;
        if (o.segment != usual) byte(0x26 + 8 * (o.segment - ES));
    }
    // The 8087 waits for the last instruction by itself only from the 80287 on; an emulator needs the byte for its interrupt.
    void floating(const Ins& ins) {
        const bool waits = ins.x87 == x87::kWait;
        if (ins.emulated) {
            const Operand& o = ins.a;
            const bool over = o.is_memory() && o.segment != kNoReg && o.segment != (o.base == BP ? SS : DS);
            out_.fixups.push_back({static_cast<std::uint32_t>(here()), Fixup::Kind::Emulator, 0, waits ? Fixup::kWaits : over ? static_cast<std::int32_t>(o.segment) : 0});
            if (waits) byte(0x90);
        }
        if (waits || ins.emulated || processor_ < 2) byte(0x9B);
        if (waits) return;
        prefix(ins.a);
        byte(ins.x87 >> 8);
        if (ins.a.is_memory()) operand(ins.x87 & 7, ins.a, ins);
        else byte(ins.x87);
    }
    // The ModRM byte and what follows it: the register field and the operand.
    void operand(int field, const Operand& o, const Ins& ins) {
        if (o.is_register()) {
            byte(0xC0 | field << 3 | number(o));
            return;
        }
        if (!o.is_memory()) impossible(ins);
        Reg base = o.base, index = o.index;
        if (base == SI || base == DI) std::swap(base, index);
        int rm = -1;
        if (base == BX && index != kNoReg) rm = index == SI ? 0 : 1;
        else if (base == BP && index != kNoReg) rm = index == SI ? 2 : 3;
        else if (base == kNoReg && index == SI) rm = 4;
        else if (base == kNoReg && index == DI) rm = 5;
        else if (base == BP) rm = 6;
        else if (base == BX) rm = 7;
        else if (base == kNoReg && index == kNoReg) {
            byte(field << 3 | 6);
            place(o);
            return;
        }
        if (rm < 0 || (index != kNoReg && index != SI && index != DI)) impossible(ins);
        if (o.symbol != 0) {
            byte(0x80 | field << 3 | rm);
            fixup(o);
        } else if (o.value == 0 && rm != 6) {
            byte(field << 3 | rm);
        } else if (static_cast<std::int16_t>(o.value) >= -128 && static_cast<std::int16_t>(o.value) <= 127) {
            byte(0x40 | field << 3 | rm);
            byte(o.value);
        } else {
            byte(0x80 | field << 3 | rm);
            word(o.value);
        }
    }
    void place(const Operand& o) {   // an address of its own, or an immediate word
        if (o.symbol != 0) fixup(o);
        else word(o.value);
    }
    void number(const Operand& o, const Ins& ins) {   // an immediate of the instruction's size
        if (ins.size == 1) byte(o.value);
        else place(o);
        if (ins.size == 4) word(o.value >> 16);
    }
    static bool is_plain(const Operand& o) { return o.is_memory() && o.base == kNoReg && o.index == kNoReg; }
    static bool is_accumulator(const Operand& o) { return o.is_register() && o.reg == AX && o.part != Operand::Part::High; }
    static bool fits_byte(const Operand& o, int size = 2) {
        const std::int32_t v = size == 4 ? o.value : static_cast<std::int16_t>(o.value);
        return o.is_constant() && v >= -128 && v <= 127;
    }

    void mov(const Ins& ins) {
        const int w = ins.size != 1;
        const Operand &a = ins.a, &b = ins.b;
        if (b.is_immediate()) {
            if (a.is_register() && !is_segment(a.reg)) {
                byte((w ? 0xB8 : 0xB0) + number(a));
            } else {
                byte(0xC6 | w);
                operand(0, a, ins);
            }
            number(b, ins);
        } else if (a.is_register() && is_segment(a.reg)) {
            byte(0x8E);
            operand(number(a), b, ins);
        } else if (b.is_register() && is_segment(b.reg)) {
            byte(0x8C);
            operand(number(b), a, ins);
        } else if (is_accumulator(a) && is_plain(b)) {
            byte(0xA0 | w);
            place(b);
        } else if (is_accumulator(b) && is_plain(a)) {
            byte(0xA2 | w);
            place(a);
        } else if (a.is_register()) {
            byte(0x8A | w);
            operand(number(a), b, ins);
        } else {
            byte(0x88 | w);
            operand(number(b), a, ins);
        }
    }

    void arithmetic(const Ins& ins) {
        const int w = ins.size != 1, n = static_cast<int>(ins.op) - static_cast<int>(Mop::Add);
        const Operand &a = ins.a, &b = ins.b;
        if (b.is_immediate()) {
            // (the accumulator's own form is as long as the short one, and it is what Microsoft C writes, but for adc and sbb)
            if (w && !ins.full && fits_byte(b, ins.size) && !(is_accumulator(a) && ins.op != Mop::Adc && ins.op != Mop::Sbb)) {
                byte(0x83);
                operand(n, a, ins);
                byte(b.value);
            } else if (is_accumulator(a)) {
                byte(n << 3 | 4 | w);
                number(b, ins);
            } else {
                byte(0x80 | w);
                operand(n, a, ins);
                number(b, ins);
            }
        } else if (a.is_register()) {
            byte(n << 3 | 2 | w);
            operand(number(a), b, ins);
        } else {
            byte(n << 3 | w);
            operand(number(b), a, ins);
        }
    }

    void shift(const Ins& ins) {
        const int w = ins.size != 1;
        int n = 0;
        switch (ins.op) {
        case Mop::Shl: n = 4; break;
        case Mop::Shr: n = 5; break;
        case Mop::Sar: n = 7; break;
        case Mop::Rcl: n = 2; break;
        case Mop::Rol: n = 0; break;
        case Mop::Ror: n = 1; break;
        default: n = 3; break;
        }
        if (ins.b.is_register()) {
            byte(0xD2 | w);
            operand(n, ins.a, ins);
        } else if (ins.b.value == 1) {
            byte(0xD0 | w);
            operand(n, ins.a, ins);
        } else {
            byte(0xC0 | w);
            operand(n, ins.a, ins);
            byte(ins.b.value);
        }
    }

    void one(const Ins& ins, bool is_long) {
        const int w = ins.size != 1;
        if (ins.size == 4) {
            const bool of_address = std::ranges::any_of(std::array{&ins.a, &ins.b}, [](const Operand* o) { return o->is_immediate() && o->symbol != 0; });
            if (processor_ < 3 || of_address) impossible(ins);
            if (ins.op != Mop::RepMovs) byte(0x66);
        }
        for (const Operand* o : {&ins.a, &ins.b})
            if (ins.op != Mop::Lea) prefix(*o);
        const bool shifts = ins.op == Mop::Shl || ins.op == Mop::Shr || ins.op == Mop::Sar || ins.op == Mop::Rol || ins.op == Mop::Ror;
        const bool later = ins.op == Mop::Enter || ins.op == Mop::Leave || ins.op == Mop::ImulBy || (ins.op == Mop::Push && ins.a.is_immediate()) || (shifts && ins.b.is_constant() && ins.b.value != 1);
        if (processor_ < 1 && later) impossible(ins);   // (the 8086 does not have it)
        switch (ins.op) {
        case Mop::Mov: mov(ins); break;
        case Mop::Add: case Mop::Or: case Mop::Adc: case Mop::Sbb: case Mop::And: case Mop::Sub: case Mop::Xor: case Mop::Cmp: arithmetic(ins); break;
        case Mop::Test:
            if (ins.b.is_immediate()) {
                if (is_accumulator(ins.a)) byte(0xA8 | w);
                else {
                    byte(0xF6 | w);
                    operand(0, ins.a, ins);
                }
                number(ins.b, ins);
            } else {
                byte(0x84 | w);
                if (ins.b.is_register()) operand(number(ins.b), ins.a, ins);
                else operand(number(ins.a), ins.b, ins);
            }
            break;
        case Mop::Inc: case Mop::Dec: {
            const int n = ins.op == Mop::Dec;
            if (ins.a.is_register() && w) byte(0x40 + 8 * n + number(ins.a));
            else {
                byte(0xFE | w);
                operand(n, ins.a, ins);
            }
            break;
        }
        case Mop::Not: byte(0xF6 | w); operand(2, ins.a, ins); break;
        case Mop::Neg: byte(0xF6 | w); operand(3, ins.a, ins); break;
        case Mop::Mul: byte(0xF6 | w); operand(4, ins.a, ins); break;
        case Mop::Imul: byte(0xF6 | w); operand(5, ins.a, ins); break;
        case Mop::Div: byte(0xF6 | w); operand(6, ins.a, ins); break;
        case Mop::Idiv: byte(0xF6 | w); operand(7, ins.a, ins); break;
        case Mop::ImulBy:
            byte(fits_byte(ins.c) ? 0x6B : 0x69);
            operand(number(ins.a), ins.b, ins);
            if (fits_byte(ins.c)) byte(ins.c.value);
            else word(ins.c.value);
            break;
        case Mop::Shl: case Mop::Shr: case Mop::Sar: case Mop::Rcl: case Mop::Rcr: case Mop::Rol: case Mop::Ror: shift(ins); break;
        case Mop::Cbw: byte(0x98); break;
        case Mop::Cwd: case Mop::Cdq: byte(0x99); break;
        case Mop::Movsx:
            byte(0x0F);
            byte(0xBF);
            operand(number(ins.a), ins.b, ins);
            break;
        case Mop::Push:
            if (ins.a.is_immediate()) {
                if (fits_byte(ins.a, ins.size)) {
                    byte(0x6A);
                    byte(ins.a.value);
                } else {
                    byte(0x68);
                    number(ins.a, ins);
                }
            } else if (ins.a.is_register()) {
                if (is_segment(ins.a.reg)) byte(0x06 + 8 * (ins.a.reg - ES));
                else if (ins.a.reg == FLAGS) byte(0x9C);
                else byte(0x50 + ins.a.reg);
            } else {
                byte(0xFF);
                operand(6, ins.a, ins);
            }
            break;
        case Mop::Pop:
            if (!ins.a.is_register()) impossible(ins);
            if (is_segment(ins.a.reg)) byte(0x07 + 8 * (ins.a.reg - ES));
            else byte(0x58 + ins.a.reg);
            break;
        case Mop::Lea: byte(0x8D); operand(number(ins.a), ins.b, ins); break;
        case Mop::Les: byte(0xC4); operand(number(ins.a), ins.b, ins); break;
        case Mop::Lds: byte(0xC5); operand(number(ins.a), ins.b, ins); break;
        case Mop::InPlace: in_place(ins); break;
        case Mop::Xchg:
            if (is_accumulator(ins.a) && ins.b.is_register() && w) byte(0x90 + ins.b.reg);
            else {
                byte(0x86 | w);
                operand(number(ins.a), ins.b, ins);
            }
            break;
        case Mop::Call:
            if (ins.code) {
                const auto from = static_cast<std::uint32_t>(here());
                for (Fixup f : ins.code->fixups) {
                    f.at += from;
                    out_.fixups.push_back(f);
                }
                out_.bytes.insert(out_.bytes.end(), ins.code->bytes.begin(), ins.code->bytes.end());
                for (const InlineCode::Place& l : ins.code->labels) at_[static_cast<std::size_t>(l.label)] = static_cast<int>(from + l.at);
                for (const InlineCode::Place& j : ins.code->jumps) {
                    const int by = at_[static_cast<std::size_t>(j.label)] + j.plus - static_cast<int>(from + j.at + (j.is_short ? 1 : 2));
                    if (j.is_short && is_placed_ && (by < -128 || by > 127)) throw std::range_error("a short jump of _asm to a label too far away");
                    out_.bytes[from + j.at] = static_cast<std::uint8_t>(by);
                    if (!j.is_short) out_.bytes[from + j.at + 1] = static_cast<std::uint8_t>(by >> 8);
                }
                break;
            }
            if (ins.push_cs) byte(0x0E);
            if (ins.far_call && !ins.push_cs) {
                byte(0x9A);
                out_.fixups.push_back({static_cast<std::uint32_t>(here()), Fixup::Kind::FarPointer, ins.symbol, 0});
                word(0);
                word(0);
            } else {
                byte(0xE8);
                out_.fixups.push_back({static_cast<std::uint32_t>(here()), Fixup::Kind::NearCall, ins.symbol, 0});
                word(0);
            }
            break;
        case Mop::CallThrough: byte(0xFF); operand(ins.far_call ? 3 : 2, ins.a, ins); break;
        case Mop::Jump: {
            const int target = at_[static_cast<std::size_t>(ins.label)];
            if (is_long) {
                byte(0xE9);
                word(target - (here() + 2));
            } else {
                byte(0xEB);
                byte(target - (here() + 1));
            }
            break;
        }
        case Mop::JumpIf: {
            const int target = at_[static_cast<std::size_t>(ins.label)];
            if (ins.counts_down && !is_long) {
                byte(0xE2);
                byte(target - (here() + 1));
                break;
            }
            if (ins.counts_down) byte(0x49);
            if (!is_long) {
                byte(0x70 | static_cast<int>(ins.condition));
                byte(target - (here() + 1));
            } else if (processor_ >= 3) {
                byte(0x0F);
                byte(0x80 | static_cast<int>(ins.condition));
                word(target - (here() + 2));
            } else {
                byte(0x70 | static_cast<int>(opposite(ins.condition)));
                byte(3);
                byte(0xE9);
                word(target - (here() + 2));
            }
            break;
        }
        case Mop::JumpTable: {
            byte(0x2E);
            byte(0xFF);
            Operand table = ins.a;
            table.symbol = kThisFunction;
            operand(4, table, ins);
            if (ins.even_table && here() % 2 != 0) byte(0x90);
            out_.fixups.back().plus = here();   // (the table follows the jump)
            for (const int target : ins.targets) {
                entries_.emplace_back(static_cast<std::uint32_t>(here()), target);
                word(0);
            }
            break;
        }
        case Mop::Label: at_[static_cast<std::size_t>(ins.label)] = here(); break;
        case Mop::Return:
            byte((ins.far_call ? 0xCB : 0xC3) & (ins.pops ? 0xFE : 0xFF));
            if (ins.pops) word(ins.pops);
            break;
        case Mop::Enter:
            byte(0xC8);
            word(ins.a.value);
            byte(0);
            break;
        case Mop::Leave: byte(0xC9); break;
        case Mop::Cmc: byte(0xF5); break;
        case Mop::Movs: byte(0xA4 | w); break;
        case Mop::RepMovs:
            byte(0xF3);
            if (ins.size == 4) byte(0x66);
            byte(0xA4 | w);
            break;
        case Mop::Stos: byte(0xAA | w); break;
        case Mop::RepStos:
            byte(0xF3);
            byte(0xAA | w);
            break;
        case Mop::RepneScas:
            byte(0xF2);
            byte(0xAE);
            break;
        case Mop::X87: floating(ins); break;
        case Mop::Lahf: byte(0x9F); break;
        case Mop::Nothing: byte(0x90); break;
        case Mop::Align:
            if (here() & 1) byte(0x90);
            break;
        }
    }


    const std::vector<Ins>& code_;
    std::vector<int> at_, start_;
    std::vector<bool> long_;
    bool is_placed_ = false;            // every label's place is known
    std::vector<std::pair<std::uint32_t, int>> entries_;   // of the jump tables: where each is, and the label it leads to
    int processor_;
    MachineCode out_;
};

std::string text_of(const Operand& o) {
    static constexpr std::array<std::string_view, 12> kNames{"ax", "cx", "dx", "bx", "sp", "bp", "si", "di", "es", "cs", "ss", "ds"};
    const auto reg = [&](Reg r) { return r < kNames.size() ? std::string(kNames[r]) : std::format("v{}", r - kFirstVirtual); };
    const std::string number = o.symbol != 0 ? std::format("{}sym{}{:+}", o.of_segment ? "seg " : "", o.symbol, o.value) : std::format("{}", o.value);
    switch (o.kind) {
    case Operand::Kind::None: return {};
    case Operand::Kind::Register: return reg(o.reg) + (o.part == Operand::Part::Low ? ".l" : o.part == Operand::Part::High ? ".h" : "");
    case Operand::Kind::Immediate: return number;
    case Operand::Kind::Memory: {
        std::string s = "[";
        if (o.segment != kNoReg) s += reg(o.segment) + ":";
        if (o.local >= 0) s += std::format("local{}+", o.local);
        if (o.base != kNoReg) s += reg(o.base) + "+";
        if (o.index != kNoReg) s += reg(o.index) + "+";
        return s + number + "]";
    }
    }
    return {};
}

}  // namespace

MachineCode encode(const std::vector<Ins>& code, int labels, int processor) { return Encoder(code, labels, processor).run(); }

std::string text_of(const std::vector<Ins>& code) {
    static constexpr std::array<std::string_view, 56> kNames{
        "mov", "add", "or", "adc", "sbb", "and", "sub", "xor", "cmp", "test", "inc", "dec", "neg", "not", "mul", "imul", "div", "idiv", "imulby",
        "shl", "shr", "sar", "rcl", "rcr", "rol", "ror", "cbw", "cwd", "movsx", "cdq", "cmc", "push", "pop", "lea", "les", "xchg", "call", "callthrough", "jump", "jumpif", "jumptable",
        "label", "return", "enter", "leave", "movs", "repmovs", "stos", "repstos", "repnescas", "lds", "inplace", "x87", "lahf", "nothing", "align"};
    std::string out;
    for (const Ins& ins : code) {
        out += kNames[static_cast<std::size_t>(ins.op)];
        if (ins.op == Mop::JumpIf) out += std::format(" if{}", static_cast<int>(ins.condition));
        if (ins.label >= 0) out += std::format(" L{}", ins.label);
        if (ins.op == Mop::Call) out += std::format(" sym{}", ins.symbol);
        for (const Operand* o : {&ins.a, &ins.b, &ins.c})
            if (o->kind != Operand::Kind::None) out += (o == &ins.a ? " " : ", ") + text_of(*o);
        if (ins.size == 1) out += " (byte)";
        if (ins.size == 4) out += " (dword)";
        out += '\n';
    }
    return out;
}

}  // namespace cb::build::codegen16
