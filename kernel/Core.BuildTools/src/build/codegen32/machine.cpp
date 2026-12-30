#include "build/codegen32/machine.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <stdexcept>

namespace cb::build::codegen32 {

namespace {

using codegen16::Fixup;

constexpr bool is_arithmetic(Mop op) { return op <= Mop::Cmp; }
constexpr bool fits_byte(std::int32_t v) { return v >= -128 && v <= 127; }

class Encoder {
public:
    Encoder(int labels, bool even_tables) : places_(static_cast<std::size_t>(labels), 0), even_tables_(even_tables) {}

    // Jumps are short where they reach: the code is made again until no jump has to grow.
    MachineCode run(const std::vector<Ins>& code) {
        long_.assign(code.size(), false);
        for (;;) {
            out_ = {};
            grew_ = false;
            last_way_ = Ins::Told::Way::None;
            for (std::size_t i = 0; i < code.size(); ++i) {
                at_ = i;
                const auto here = static_cast<std::uint32_t>(out_.bytes.size());
                one(code[i]);
                if (out_.bytes.size() != here) tell(code[i].told, here);
            }
            tables(code);
            if (!grew_ && places_ == before_) return std::move(out_);
            before_ = places_;
        }
    }

    const std::vector<std::uint32_t>& places() const { return places_; }

private:
    // Where the code of each line begins, the way in ends and the last way out begins.
    void tell(const Ins::Told& told, std::uint32_t here) {
        const auto now = static_cast<std::uint32_t>(out_.bytes.size());
        if (told.line != 0 && (out_.lines.empty() || out_.lines.back().line != told.line)) out_.lines.push_back({here, told.line});
        if (told.way == Ins::Told::Way::In) out_.body = now;
        if (told.way == Ins::Told::Way::Out && last_way_ != Ins::Told::Way::Out) out_.end = here;
        last_way_ = told.way;
    }
    void tables(const std::vector<Ins>& code) {
        const auto here = [&] { return static_cast<std::int32_t>(out_.bytes.size()); };
        std::map<SymbolId, std::int32_t> at;
        for (const Ins& i : code) {
            if (i.op != Mop::JumpTable) continue;
            if (even_tables_) fill_to_four();
            at[addresses_of_table(i.label)] = here();
            for (const int t : i.targets) place(codegen16::kThisFunction, static_cast<std::int32_t>(places_[static_cast<std::size_t>(t)]));
            at[bytes_of_table(i.label)] = here();
            for (const std::uint8_t b : i.places) byte(b);
        }
        for (Fixup& f : out_.fixups)
            if (is_table(f.symbol)) {
                f.plus += at.at(f.symbol);
                f.symbol = codegen16::kThisFunction;
            }
    }
    void fill_to_four() {
        switch (out_.bytes.size() % 4) {
        case 1: byte(0x8D); byte(0x49); byte(0x00); break;     // lea ecx,[ecx+0]
        case 2: byte(0x8B); byte(0xFF); break;                 // mov edi,edi
        case 3: byte(0x90); break;
        default: break;
        }
    }
    void byte(int v) { out_.bytes.push_back(static_cast<std::uint8_t>(v)); }
    void word(std::int32_t v) { byte(v); byte(v >> 8); }
    void dword(std::int32_t v) { word(v); word(v >> 16); }
    void number_of(int size, std::int32_t v) { size == 1 ? byte(v) : size == 2 ? word(v) : dword(v); }
    void place(SymbolId symbol, std::int32_t value) {
        if (symbol != 0) {
            out_.fixups.push_back({static_cast<std::uint32_t>(out_.bytes.size()), Fixup::Kind::Offset, symbol, value});
            dword(0);
        } else dword(value);
    }
    void immediate(int size, const Operand& o) {
        if (o.symbol != 0) {
            if (size != 4) throw std::logic_error("an address of fewer than 4 bytes");
            place(o.symbol, o.value);
        } else number_of(size, o.value);
    }
    void prefix(int size) { if (size == 2) byte(0x66); }

    static int code_of(Reg r) {
        if (r >= kFirstVirtual) throw std::logic_error("a register that is not the processor's");
        return static_cast<int>(r);
    }
    void modrm(int reg, const Operand& rm) {
        if (rm.is_register()) { byte(0xC0 | reg << 3 | code_of(rm.reg) | (rm.high ? 4 : 0)); return; }
        if (!rm.is_memory() || rm.local >= 0) throw std::logic_error("an operand without a place");
        const int scale = rm.scale == 1 ? 0 : rm.scale == 2 ? 1 : rm.scale == 4 ? 2 : 3;
        if (rm.base == kNoReg && rm.index == kNoReg) {
            byte(reg << 3 | 5);
            place(rm.symbol, rm.value);
            return;
        }
        if (rm.base == kNoReg) {
            byte(reg << 3 | 4);
            byte(scale << 6 | code_of(rm.index) << 3 | 5);
            place(rm.symbol, rm.value);
            return;
        }
        const int base = code_of(rm.base);
        // (Visual C++ writes [esp+0] with its 0)
        const int mode = rm.symbol != 0 ? 2 : rm.value == 0 && base != static_cast<int>(EBP) && base != static_cast<int>(ESP) ? 0 : fits_byte(rm.value) ? 1 : 2;
        if (rm.index != kNoReg || base == static_cast<int>(ESP)) {
            if (rm.index == ESP) throw std::logic_error("ESP as an index");
            byte(mode << 6 | reg << 3 | 4);
            byte(scale << 6 | (rm.index == kNoReg ? 4 : code_of(rm.index)) << 3 | base);
        } else byte(mode << 6 | reg << 3 | base);
        if (mode == 1) byte(rm.value);
        else if (mode == 2) place(rm.symbol, rm.value);
    }
    static bool is_direct(const Operand& o) { return o.is_memory() && o.base == kNoReg && o.index == kNoReg; }

    void arithmetic(const Ins& i) {
        const int op = static_cast<int>(i.op), wide = i.size == 1 ? 0 : 1;
        prefix(i.size);
        if (i.b.is_immediate()) {
            if (i.size != 1 && i.b.is_number() && fits_byte(i.size == 2 ? static_cast<std::int16_t>(i.b.value) : i.b.value)) {
                byte(0x83);
                modrm(op, i.a);
                byte(i.b.value);
                return;
            }
            if (i.a.is_register() && i.a.reg == EAX && !i.a.high) byte(op << 3 | 4 | wide);
            else {
                byte(0x80 | wide);
                modrm(op, i.a);
            }
            immediate(i.size, i.b);
            return;
        }
        if (i.a.is_register()) {
            byte(op << 3 | 2 | wide);
            modrm(code_of(i.a.reg), i.b);
        } else {
            byte(op << 3 | wide);
            modrm(code_of(i.b.reg), i.a);
        }
    }
    void move(const Ins& i) {
        const int wide = i.size == 1 ? 0 : 1;
        prefix(i.size);
        if (i.b.is_immediate()) {
            if (i.a.is_register()) byte((wide ? 0xB8 : 0xB0) + code_of(i.a.reg));
            else {
                byte(0xC6 | wide);
                modrm(0, i.a);
            }
            immediate(i.size, i.b);
        } else if (i.a.is_register() && i.a.reg == EAX && is_direct(i.b)) {
            byte(0xA0 | wide);
            place(i.b.symbol, i.b.value);
        } else if (i.b.is_register() && i.b.reg == EAX && is_direct(i.a)) {
            byte(0xA2 | wide);
            place(i.a.symbol, i.a.value);
        } else if (i.a.is_register()) {
            byte(0x8A | wide);
            modrm(code_of(i.a.reg), i.b);
        } else {
            byte(0x88 | wide);
            modrm(code_of(i.b.reg), i.a);
        }
    }
    void group(int code, int extension, const Ins& i) {      // F6/F7, FE/FF
        prefix(i.size);
        byte(code | (i.size == 1 ? 0 : 1));
        modrm(extension, i.a);
    }
    void jump(const Ins& i) {
        const bool conditional = i.op == Mop::JumpIf;
        const std::int32_t to = static_cast<std::int32_t>(places_[static_cast<std::size_t>(i.label)]);
        const std::int32_t near = to - (static_cast<std::int32_t>(out_.bytes.size()) + 2);
        if (!long_[at_] && before_ == places_ && !fits_byte(near)) {
            long_[at_] = true;
            grew_ = true;
        }
        if (!long_[at_]) {
            byte(conditional ? 0x70 | static_cast<int>(i.condition) : 0xEB);
            byte(near);
            return;
        }
        if (conditional) {
            byte(0x0F);
            byte(0x80 | static_cast<int>(i.condition));
        } else byte(0xE9);
        dword(to - (static_cast<std::int32_t>(out_.bytes.size()) + 4));
    }

    void raw(const Ins& i) {
        const std::size_t start = out_.bytes.size();
        out_.bytes.insert(out_.bytes.end(), i.bytes.begin(), i.bytes.end());
        for (const Ins::Patch& p : i.patches) {
            const std::size_t at = start + p.at;
            if (p.symbol != 0) {
                const std::int32_t inside = p.label < 0 ? 0 : static_cast<std::int32_t>(places_[static_cast<std::size_t>(p.label)]);
                out_.fixups.push_back({static_cast<std::uint32_t>(at), p.section ? Fixup::Kind::Segment : p.relative ? Fixup::Kind::NearCall : Fixup::Kind::Offset, p.symbol, p.plus + inside});
                continue;
            }
            const std::uint32_t v = p.label < 0 ? static_cast<std::uint32_t>(p.plus) : places_[static_cast<std::size_t>(p.label)] - static_cast<std::uint32_t>(at + static_cast<std::size_t>(p.size));
            if (p.size == 1 && before_ == places_ && !fits_byte(static_cast<std::int32_t>(v))) throw std::logic_error("a short jump that does not reach its label");
            for (std::size_t k = 0; k < static_cast<std::size_t>(p.size); ++k) out_.bytes[at + k] = static_cast<std::uint8_t>(v >> (8 * k));
        }
        if (i.a.kind != Operand::Kind::None) modrm(i.extension, i.a);
    }

    void one(const Ins& i) {
        if (is_arithmetic(i.op)) return arithmetic(i);
        switch (i.op) {
        case Mop::Mov: move(i); break;
        case Mop::Test:
            prefix(i.size);
            if (i.b.is_immediate()) {
                if (i.a.is_register() && i.a.reg == EAX) byte(i.size == 1 ? 0xA8 : 0xA9);
                else {
                    byte(i.size == 1 ? 0xF6 : 0xF7);
                    modrm(0, i.a);
                }
                immediate(i.size, i.b);
            } else {
                byte(i.size == 1 ? 0x84 : 0x85);
                modrm(code_of(i.b.reg), i.a);
            }
            break;
        case Mop::Inc: case Mop::Dec: {
            const int dec = i.op == Mop::Dec ? 1 : 0;
            if (i.a.is_register() && i.size != 1) {
                prefix(i.size);
                byte((dec ? 0x48 : 0x40) + code_of(i.a.reg));
            } else group(0xFE, dec, i);
            break;
        }
        case Mop::Neg: group(0xF6, 3, i); break;
        case Mop::Not: group(0xF6, 2, i); break;
        case Mop::Div: group(0xF6, 6, i); break;
        case Mop::Idiv: group(0xF6, 7, i); break;
        case Mop::Imul:
            prefix(i.size);
            if (i.c.is_immediate()) {
                const bool small = i.c.is_number() && fits_byte(i.c.value);
                byte(small ? 0x6B : 0x69);
                modrm(code_of(i.a.reg), i.b);
                small ? byte(i.c.value) : immediate(i.size, i.c);
            } else {
                byte(0x0F);
                byte(0xAF);
                modrm(code_of(i.a.reg), i.b);
            }
            break;
        case Mop::Cdq: byte(0x99); break;
        case Mop::ZeroEdx: byte(0x2B); byte(0xD2); break;      // (sub edx,edx)
        case Mop::Shl: case Mop::Shr: case Mop::Sar: case Mop::Rol: case Mop::Ror: {
            const int extension = i.op == Mop::Shl ? 4 : i.op == Mop::Shr ? 5 : i.op == Mop::Sar ? 7 : i.op == Mop::Rol ? 0 : 1;
            if (i.b.is_register()) group(0xD2, extension, i);
            else if (i.b.value == 1) group(0xD0, extension, i);
            else {
                group(0xC0, extension, i);
                byte(i.b.value);
            }
            break;
        }
        case Mop::MovZero: case Mop::MovSign:
            byte(0x0F);
            byte((i.op == Mop::MovZero ? 0xB6 : 0xBE) | (i.size == 1 ? 0 : 1));
            modrm(code_of(i.a.reg), i.b);
            break;
        case Mop::Lea: byte(0x8D); modrm(code_of(i.a.reg), i.b); break;
        case Mop::Push:
            if (i.a.is_register()) byte(0x50 + code_of(i.a.reg));
            else if (i.a.is_immediate()) {
                if (i.a.is_number() && fits_byte(i.a.value)) {
                    byte(0x6A);
                    byte(i.a.value);
                } else {
                    byte(0x68);
                    immediate(4, i.a);
                }
            } else {
                byte(0xFF);
                modrm(6, i.a);
            }
            break;
        case Mop::Pop: byte(0x58 + code_of(i.a.reg)); break;
        case Mop::Call:
            byte(0xE8);
            out_.fixups.push_back({static_cast<std::uint32_t>(out_.bytes.size()), Fixup::Kind::NearCall, i.symbol, 0});
            dword(0);
            break;
        case Mop::JumpAway:
            byte(0xE9);
            out_.fixups.push_back({static_cast<std::uint32_t>(out_.bytes.size()), Fixup::Kind::NearCall, i.symbol, 0});
            dword(0);
            break;
        case Mop::CallThrough: byte(0xFF); modrm(2, i.a); break;
        case Mop::Jump: case Mop::JumpIf: jump(i); break;
        case Mop::JumpTable: byte(0xFF); modrm(4, i.a); break;
        case Mop::Label: places_[static_cast<std::size_t>(i.label)] = static_cast<std::uint32_t>(out_.bytes.size()); break;
        case Mop::Return:
            if (i.pops == 0) byte(0xC3);
            else {
                byte(0xC2);
                word(i.pops);
            }
            break;
        case Mop::ReturnPart: byte(0xC3); break;
        case Mop::MakeFrame: byte(0x55); byte(0x8B); byte(0xEC); break;
        case Mop::DropFrame:
            if (i.size == 1) { byte(0x8B); byte(0xE5); }
            byte(0x5D);
            break;
        case Mop::Nothing: break;
        case Mop::CallLabel:
            byte(0xE8);
            dword(static_cast<std::int32_t>(places_[static_cast<std::size_t>(i.label)]) - (static_cast<std::int32_t>(out_.bytes.size()) + 4));
            break;
        case Mop::Raw: case Mop::Float: raw(i); break;
        default: throw std::logic_error("an instruction without bytes");
        }
    }

    MachineCode out_;
    std::vector<std::uint32_t> places_, before_;
    std::vector<bool> long_;
    std::size_t at_ = 0;
    bool grew_ = false;
    Ins::Told::Way last_way_ = Ins::Told::Way::None;       // of the instruction before
    const bool even_tables_;
};

}  // namespace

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

Operand in(Reg r) {
    Operand o;
    o.kind = Operand::Kind::Register;
    o.reg = r;
    return o;
}
Operand number(std::int32_t value) {
    Operand o;
    o.kind = Operand::Kind::Immediate;
    o.value = value;
    return o;
}

bool writes_first(const Ins& i) {
    if (is_arithmetic(i.op)) return i.op != Mop::Cmp;
    switch (i.op) {
    case Mop::Mov: case Mop::Inc: case Mop::Dec: case Mop::Neg: case Mop::Not: case Mop::Imul: case Mop::Shl: case Mop::Shr: case Mop::Sar: case Mop::Rol: case Mop::Ror:
    case Mop::MovZero: case Mop::MovSign: case Mop::Lea: case Mop::Pop: return true;
    case Mop::Float: return i.a.is_memory() && (i.bytes[0] == 0xD9 || i.bytes[0] == 0xDD) && (i.extension == 2 || i.extension == 3);      // (fst, fstp)
    default: return false;
    }
}
bool reads_first(const Ins& i) {
    if (is_arithmetic(i.op)) return !((i.op == Mop::Xor || i.op == Mop::Sbb) && i.a.is_register() && i.a == i.b);     // (0, or the carry spread)
    switch (i.op) {
    case Mop::Test: case Mop::Inc: case Mop::Dec: case Mop::Neg: case Mop::Not: case Mop::Div: case Mop::Idiv: case Mop::Shl: case Mop::Shr: case Mop::Sar: case Mop::Rol: case Mop::Ror:
    case Mop::Push: case Mop::CallThrough: case Mop::JumpTable: return true;
    case Mop::Imul: return !i.c.is_immediate();
    case Mop::Float: return i.a.is_memory() && !writes_first(i);
    default: return false;
    }
}
bool ends_block(Mop op) { return op == Mop::Jump || op == Mop::JumpIf || op == Mop::Return || op == Mop::ReturnPart || op == Mop::JumpTable; }

Effects effects_of(const Ins& i) {
    Effects e;
    const auto address = [&](const Operand& o) {
        if (!o.is_memory()) return;
        if (o.base != kNoReg) e.reads.push_back(o.base);
        if (o.index != kNoReg) e.reads.push_back(o.index);
    };
    const bool changes = writes_first(i), looks = reads_first(i);
    address(i.a);
    if (i.a.is_register()) {
        if (looks) e.reads.push_back(i.a.reg);
        if (changes) e.writes.push_back(i.a.reg);
    } else if (i.a.is_memory()) {
        e.reads_memory = looks;
        e.writes_memory = changes;
    }
    address(i.b);
    if (i.b.is_register() && !(i.b == i.a && !looks && (i.op == Mop::Xor || i.op == Mop::Sbb))) e.reads.push_back(i.b.reg);
    if (i.b.is_memory() && i.op != Mop::Lea) e.reads_memory = true;
    switch (i.op) {
    case Mop::Div: case Mop::Idiv:
        e.reads.insert(e.reads.end(), {EAX, EDX});
        e.writes.insert(e.writes.end(), {EAX, EDX});
        break;
    case Mop::Cdq: e.reads.push_back(EAX); e.writes.push_back(EDX); break;
    case Mop::ZeroEdx: e.writes.push_back(EDX); break;
    case Mop::Call: case Mop::CallThrough:
        e.writes.insert(e.writes.end(), {EAX, ECX, EDX});
        for (const Reg r : {EBX, ESI, EDI})
            if (i.changes & bit(r)) e.writes.push_back(r);
        e.reads_memory = e.writes_memory = true;
        [[fallthrough]];
    case Mop::Return: case Mop::ReturnPart:
        for (Reg r = EAX; r < kFirstVirtual; ++r)
            if (i.takes & bit(r)) e.reads.push_back(r);
        break;
    case Mop::Raw:
        for (Reg r = EAX; r < kFirstVirtual; ++r) {
            if (i.takes & bit(r)) e.reads.push_back(r);
            if (i.changes & bit(r)) e.writes.push_back(r);
        }
        e.reads_memory = e.writes_memory = true;
        break;
    case Mop::Push: e.writes_memory = true; break;
    case Mop::Float:
        if (i.changes & bit(EAX)) e.writes.push_back(EAX);
        break;
    default: break;
    }
    e.reads_flags = i.op == Mop::JumpIf || i.op == Mop::Adc || i.op == Mop::Sbb || i.is_assembly;
    e.writes_flags = i.is_assembly || is_arithmetic(i.op) || is_shift(i.op) || i.op == Mop::Test || i.op == Mop::Inc || i.op == Mop::Dec || i.op == Mop::Neg || i.op == Mop::Imul || i.op == Mop::Div
                     || i.op == Mop::Idiv || i.op == Mop::ZeroEdx || i.op == Mop::Call || i.op == Mop::CallThrough
                     || (i.op == Mop::Float && i.changes != 0);
    return e;
}

bool may_fault(const Ins& i) {
    const auto is_somewhere = [](const Operand& o) { return o.is_memory() && (o.base != kNoReg || o.index != kNoReg); };
    return i.op == Mop::Div || i.op == Mop::Idiv || (i.op != Mop::Lea && (is_somewhere(i.a) || is_somewhere(i.b)));
}

void jump_to_last_calls(std::vector<Ins>& code, int Ins::* taken) {
    for (std::size_t at = 0; at < code.size(); ++at) {
        if (code[at].op != Mop::Call || code[at].*taken != 0) continue;
        std::size_t end = at + 1;
        while (end < code.size() && (code[end].op == Mop::Label || code[end].op == Mop::Nothing)) ++end;
        if (end == code.size() || (code[end].op != Mop::Return && code[end].op != Mop::ReturnPart) || code[end].pops != 0) continue;
        code[at].op = Mop::JumpAway;
        if (end == at + 1) code[end].op = Mop::Nothing;   // (nothing else comes to that return)
    }
}

MachineCode encode(const std::vector<Ins>& code, int labels, bool even_tables, std::vector<std::uint32_t>* places) {
    Encoder encoder(labels, even_tables);
    MachineCode made = encoder.run(code);
    if (places != nullptr) *places = encoder.places();
    return made;
}

void tell_line(std::vector<Ins>& code, std::size_t first, int line) {
    for (std::size_t i = first; i < code.size(); ++i)
        if (code[i].told.line == 0) code[i].told.line = line;
}

void tell_end_line(std::vector<Ins>& code, int line) {
    if (line == 0) return;
    for (Ins& i : code)
        if (i.told.way == Ins::Told::Way::Out || i.op == Mop::Return) i.told.line = line;
}

std::string text_of(const std::vector<Ins>& code) {
    static constexpr const char* kNames[] = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp", "mov", "test", "inc", "dec", "neg", "not", "imul", "div", "idiv", "cdq", "zero-edx", "shl", "shr", "sar", "rol", "ror",
                                             "movzx", "movsx", "lea", "push", "call", "call-through", "jmp", "j", "label", "ret", "jump-table", "make-frame", "drop-frame", "pop", "nothing", "ret-part", "call-label", "raw", "jump-away", "float"};
    static constexpr const char* kRegisters[] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
    const auto reg = [](Reg r) { return r < kFirstVirtual ? std::string(kRegisters[r]) : std::format("v{}", r); };
    const auto operand = [&](const Operand& o) -> std::string {
        if (o.is_register()) return " " + reg(o.reg);
        if (o.is_immediate()) return std::format(" {}{}", o.value, o.symbol ? std::format("+s{}", o.symbol) : "");
        if (!o.is_memory()) return "";
        std::string s = " [";
        if (o.local >= 0) s += std::format("local{} ", o.local);
        if (o.symbol) s += std::format("s{} ", o.symbol);
        if (o.base != kNoReg) s += reg(o.base) + " ";
        if (o.index != kNoReg) s += std::format("{}*{} ", reg(o.index), o.scale);
        return s + std::format("{}]", o.value);
    };
    std::string out;
    for (const Ins& i : code) {
        out += std::format("{}{}{}{}{}", kNames[static_cast<std::size_t>(i.op)], i.size == 4 ? "" : std::format(".{}", i.size), operand(i.a), operand(i.b), operand(i.c));
        if (i.label >= 0) out += std::format(" L{}{}", i.label, i.op == Mop::JumpIf ? std::format(" cond{}", static_cast<int>(i.condition)) : "");
        for (const int t : i.targets) out += std::format(" L{}", t);
        out += "\n";
    }
    return out;
}

}  // namespace cb::build::codegen32
