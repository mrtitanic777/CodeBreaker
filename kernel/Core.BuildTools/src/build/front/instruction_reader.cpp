#include "build/front/instruction_reader.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace cb::build::front {
namespace {

using Names = std::array<std::string_view, 8>;
using Operand = Instruction::Operand;
using Flow = Instruction::Flow;

constexpr Names kBytes = {"al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"};
constexpr Names kWords = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
constexpr Names kLongs = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
constexpr Names kSegments = {"es", "cs", "ss", "ds", "fs", "gs", "", ""};
constexpr Names kControl = {"cr0", "cr1", "cr2", "cr3", "cr4", "cr5", "cr6", "cr7"};
constexpr Names kDebug = {"dr0", "dr1", "dr2", "dr3", "dr4", "dr5", "dr6", "dr7"};
constexpr Names kTest = {"tr0", "tr1", "tr2", "tr3", "tr4", "tr5", "tr6", "tr7"};
constexpr Names kStack = {"ST(0)", "ST(1)", "ST(2)", "ST(3)", "ST(4)", "ST(5)", "ST(6)", "ST(7)"};

constexpr Names kArithmetic = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};
constexpr Names kShifts = {"rol", "ror", "rcl", "rcr", "shl", "shr", "shl", "sar"};
constexpr Names kOfOne = {"test", "test", "not", "neg", "mul", "imul", "div", "idiv"};
constexpr std::array<std::string_view, 16> kJumps = {"jo", "jno", "jb", "jae", "je", "jne", "jbe", "ja", "js", "jns", "jp", "jnp", "jl", "jge", "jle", "jg"};
constexpr std::array<std::string_view, 16> kSets = {"seto", "setno", "setb", "setae", "sete", "setne", "setbe", "seta", "sets", "setns", "setp", "setnp", "setl", "setge", "setle", "setg"};

// The coprocessor's instructions with memory: by the first byte's low bits and the middle of the second.
constexpr std::array<Names, 8> kFloatMemory = {{
    {"fadd", "fmul", "fcom", "fcomp", "fsub", "fsubr", "fdiv", "fdivr"},
    {"fld", "", "fst", "fstp", "fldenv", "fldcw", "fnstenv", "fnstcw"},
    {"fiadd", "fimul", "ficom", "ficomp", "fisub", "fisubr", "fidiv", "fidivr"},
    {"fild", "", "fist", "fistp", "", "fld", "", "fstp"},
    {"fadd", "fmul", "fcom", "fcomp", "fsub", "fsubr", "fdiv", "fdivr"},
    {"fld", "", "fst", "fstp", "frstor", "", "fnsave", "fnstsw"},
    {"fiadd", "fimul", "ficom", "ficomp", "fisub", "fisubr", "fidiv", "fidivr"},
    {"fild", "", "fist", "fistp", "fbld", "fild", "fbstp", "fistp"},
}};
constexpr std::array<std::array<int, 8>, 8> kFloatSizes = {{
    {4, 4, 4, 4, 4, 4, 4, 4}, {4, 0, 4, 4, 0, 2, 0, 2}, {4, 4, 4, 4, 4, 4, 4, 4}, {4, 0, 4, 4, 0, 10, 0, 10},
    {8, 8, 8, 8, 8, 8, 8, 8}, {8, 0, 8, 8, 0, 0, 0, 2}, {2, 2, 2, 2, 2, 2, 2, 2}, {2, 0, 2, 2, 10, 8, 10, 8},
}};
// Those of its registers, D9 E0 to FF.
constexpr std::array<std::string_view, 32> kFloatAlone = {
    "fchs", "fabs", "", "", "ftst", "fxam", "", "", "fld1", "fldl2t", "fldl2e", "fldpi", "fldlg2", "fldln2", "fldz", "",
    "f2xm1", "fyl2x", "fptan", "fpatan", "fxtract", "fprem1", "fdecstp", "fincstp", "fprem", "fyl2xp1", "fsqrt", "fsincos", "frndint", "fscale", "fsin", "fcos"};

class Reader {
public:
    Reader(std::span<const std::uint8_t> code, std::size_t at, bool is_32, bool takes_waits) : code_(code), from_(at), at_(at), is_32_(is_32), data_32_(is_32), address_32_(is_32), takes_waits_(takes_waits) {}

    Instruction run() {
        if (!prefixes() || !opcode() || is_over_) return {};
        out_.length = static_cast<int>(at_ - from_);
        // (those that compare go on as long as they find the same)
        if (out_.name.starts_with("cmps") || out_.name.starts_with("scas")) std::ranges::replace(out_.prefixes, std::string_view("rep"), std::string_view("repz"));
        for (Operand& o : out_.operands)
            if (o.kind == Operand::Kind::Target) o.number += static_cast<std::int64_t>(at_);
        return std::move(out_);
    }

private:
    // ---- bytes
    std::uint8_t byte() {
        if (at_ < code_.size()) return code_[at_++];
        is_over_ = true;
        return 0;
    }
    std::uint8_t next() const { return at_ < code_.size() ? code_[at_] : 0; }
    std::int64_t number(int width, bool is_signed) {
        std::uint64_t v = 0;
        for (int i = 0; i < width; ++i) v |= static_cast<std::uint64_t>(byte()) << 8 * i;
        const std::uint64_t sign = std::uint64_t{1} << (8 * width - 1);
        return is_signed && (v & sign) != 0 ? static_cast<std::int64_t>(v) - static_cast<std::int64_t>(sign << 1) : static_cast<std::int64_t>(v);
    }
    int here() const { return static_cast<int>(at_ - from_); }
    int word() const { return data_32_ ? 4 : 2; }

    bool prefixes() {
        for (int i = 0; i < 14; ++i) {
            switch (next()) {
            case 0x26: case 0x2E: case 0x36: case 0x3E: segment_ = kSegments[next() >> 3 & 3]; break;
            case 0x64: segment_ = "fs"; break;
            case 0x65: segment_ = "gs"; break;
            case 0x66: data_32_ = !is_32_; break;
            case 0x67: address_32_ = !is_32_; break;
            case 0xF0: out_.prefixes.push_back("lock"); break;
            case 0xF2: out_.prefixes.push_back("repnz"); break;
            case 0xF3: out_.prefixes.push_back("rep"); break;
            case 0x9B: {
                // (the prefix of a segment may stand between the two)
                std::size_t to = at_ + 1;
                if (to < code_.size() && (code_[to] & 0xE7) == 0x26) ++to;
                if (!takes_waits_ || to >= code_.size() || (code_[to] & 0xF8) != 0xD8) return true;
                out_.waits = true;
                break;
            }
            default: return true;
            }
            byte();
        }
        return false;
    }

    // ---- operands
    static Operand named(std::string_view name) {
        Operand o;
        o.name = name;
        return o;
    }
    void add(Operand o) { out_.operands.push_back(o); }
    std::string_view register_of(int size, int n) const { return (size == 1 ? kBytes : size == 2 ? kWords : kLongs)[static_cast<std::size_t>(n & 7)]; }
    void add_register(int size, int n) { add(named(register_of(size, n))); }
    void add_number(int width, bool is_signed) {
        Operand o;
        o.kind = Operand::Kind::Number;
        o.at = here();
        o.width = width;
        o.number = number(width, is_signed);
        add(o);
    }
    void add_target(int width) {
        Operand o;
        o.kind = Operand::Kind::Target;
        o.at = here();
        o.width = width;
        o.number = number(width, true);     // (from the instruction's end on, which run() adds)
        add(o);
    }
    void add_far() {
        Operand o;
        o.kind = Operand::Kind::FarPointer;
        o.at = here();
        o.width = word();
        o.number = number(o.width, false);
        o.segment = static_cast<unsigned>(number(2, false));
        out_.is_far = true;
        add(o);
    }

    void read_modrm() {
        const std::uint8_t b = byte();
        mode_ = b >> 6;
        middle_ = b >> 3 & 7;
        low_ = b & 7;
        place_ = {};
        if (mode_ == 3) return;
        place_.kind = Operand::Kind::Memory;
        place_.segment_register = segment_;
        int width = mode_ == 1 ? 1 : mode_ == 2 ? (address_32_ ? 4 : 2) : 0;
        if (address_32_) {
            int base = low_;
            if (low_ == 4) {
                const std::uint8_t sib = byte();
                base = sib & 7;
                if (const int index = sib >> 3 & 7; index != 4) {
                    place_.index = kLongs[static_cast<std::size_t>(index)];
                    place_.scale = 1 << (sib >> 6);
                }
            }
            if (mode_ == 0 && base == 5) width = 4;
            else place_.base = kLongs[static_cast<std::size_t>(base)];
        } else if (mode_ == 0 && low_ == 6) {
            width = 2;
        } else {
            constexpr Names kBase = {"bx", "bx", "bp", "bp", "", "", "bp", "bx"};
            constexpr Names kIndex = {"si", "di", "si", "di", "si", "di", "", ""};
            place_.base = kBase[static_cast<std::size_t>(low_)];
            place_.index = kIndex[static_cast<std::size_t>(low_)];
            if (place_.base.empty()) std::swap(place_.base, place_.index);
        }
        if (width == 0) return;
        place_.at = here();
        place_.width = width;
        // (without a register it is an address)
        place_.number = number(width, !place_.base.empty() || !place_.index.empty());
    }
    void add_place(int size) {
        if (mode_ == 3) return add_register(size, low_);
        place_.size = size;
        add(place_);
    }

    bool set(std::string_view name) {
        out_.name = name;
        return !name.empty();
    }
    bool jump(std::string_view name, int width) {
        out_.flow = name == "jmp" ? Flow::Jump : name == "call" ? Flow::Call : Flow::Branch;
        out_.is_short = width == 1;
        add_target(width);
        return set(name);
    }
    bool move_string(std::string_view bytes, std::string_view words, std::string_view longs, bool is_byte) { return set(is_byte ? bytes : data_32_ ? longs : words); }

    // ---- instructions
    bool opcode() {
        const std::uint8_t op = byte();
        const int size = (op & 1) != 0 ? word() : 1, low = op & 7;
        if (op < 0x40) return arithmetic(op, size);
        switch (op >> 4) {
        case 0x4: add_register(word(), low); return set(op < 0x48 ? "inc" : "dec");
        case 0x5: add_register(word(), low); return set(op < 0x58 ? "push" : "pop");
        case 0x7: return jump(kJumps[op & 15], 1);
        case 0xB:
            add_register(op < 0xB8 ? 1 : word(), low);
            add_number(op < 0xB8 ? 1 : word(), true);
            return set("mov");
        default: break;
        }
        if (op >= 0xD8 && op <= 0xDF) return coprocessor(low);
        switch (op) {
        case 0x0F: return two_bytes();
        case 0x60: return set(data_32_ == is_32_ ? "pusha" : is_32_ ? "pushaw" : "pushad");
        case 0x61: return set(data_32_ == is_32_ ? "popa" : is_32_ ? "popaw" : "popad");
        case 0x62: read_modrm(); add_register(word(), middle_); add_place(2 * word()); return set("bound");
        case 0x63: read_modrm(); add_place(2); add_register(2, middle_); return set("arpl");
        case 0x68: add_number(word(), true); return set("push");
        case 0x69: case 0x6B: read_modrm(); add_register(word(), middle_); add_place(word()); add_number(op == 0x69 ? word() : 1, true); return set("imul");
        case 0x6A: add_number(1, true); return set("push");
        case 0x6C: case 0x6D: return move_string("insb", "insw", "insd", size == 1);
        case 0x6E: case 0x6F: return move_string("outsb", "outsw", "outsd", size == 1);
        case 0x80: case 0x81: case 0x82: case 0x83:
            read_modrm();
            add_place(size);
            add_number(op == 0x81 ? size : 1, true);
            return set(kArithmetic[static_cast<std::size_t>(middle_)]);
        case 0x84: case 0x85: case 0x86: case 0x87: read_modrm(); add_place(size); add_register(size, middle_); return set(op < 0x86 ? "test" : "xchg");
        case 0x88: case 0x89: read_modrm(); add_place(size); add_register(size, middle_); return set("mov");
        case 0x8A: case 0x8B: read_modrm(); add_register(size, middle_); add_place(size); return set("mov");
        case 0x8C: read_modrm(); add_place(2); add(named(kSegments[static_cast<std::size_t>(middle_)])); return middle_ < 6 && set("mov");
        case 0x8D: read_modrm(); add_register(word(), middle_); add_place(word()); return mode_ != 3 && set("lea");
        case 0x8E: read_modrm(); add(named(kSegments[static_cast<std::size_t>(middle_)])); add_place(2); return middle_ < 6 && set("mov");
        case 0x8F: read_modrm(); add_place(word()); return middle_ == 0 && set("pop");
        case 0x90: return set("nop");
        case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: add_register(word(), 0); add_register(word(), low); return set("xchg");
        case 0x98: return set(data_32_ ? "cwde" : "cbw");
        case 0x99: return set(data_32_ ? "cdq" : "cwd");
        case 0x9A: add_far(); out_.flow = Flow::Call; return set("call");
        case 0x9B: return set("fwait");
        case 0x9C: return set(data_32_ == is_32_ ? "pushf" : is_32_ ? "pushfw" : "pushfd");
        case 0x9D: return set(data_32_ == is_32_ ? "popf" : is_32_ ? "popfw" : "popfd");
        case 0x9E: return set("sahf");
        case 0x9F: return set("lahf");
        case 0xA0: case 0xA1: add_register(size, 0); add_absolute(size); return set("mov");
        case 0xA2: case 0xA3: add_absolute(size); add_register(size, 0); return set("mov");
        case 0xA4: case 0xA5: return string_of_memory("movsb", "movsw", "movsd", size, "movs");
        case 0xA6: case 0xA7: return string_of_memory("cmpsb", "cmpsw", "cmpsd", size, "cmps");
        case 0xA8: case 0xA9: add_register(size, 0); add_number(size, true); return set("test");
        case 0xAA: case 0xAB: return move_string("stosb", "stosw", "stosd", size == 1);
        case 0xAC: case 0xAD: return string_of_memory("lodsb", "lodsw", "lodsd", size, "lods");
        case 0xAE: case 0xAF: return move_string("scasb", "scasw", "scasd", size == 1);
        case 0xC0: case 0xC1: read_modrm(); add_place(size); add_number(1, false); return set(kShifts[static_cast<std::size_t>(middle_)]);
        case 0xC2: case 0xCA: add_number(2, false); return returns(op);
        case 0xC3: case 0xCB: return returns(op);
        case 0xC4: case 0xC5: read_modrm(); add_register(word(), middle_); add_place(word() + 2); return mode_ != 3 && set(op == 0xC4 ? "les" : "lds");
        case 0xC6: case 0xC7: read_modrm(); add_place(size); add_number(size, true); return middle_ == 0 && set("mov");
        case 0xC8: add_number(2, false); add_number(1, false); return set("enter");
        case 0xC9: return set("leave");
        case 0xCC: add_three(); return set("int");
        case 0xCD: add_number(1, false); return set("int");
        case 0xCE: return set("into");
        case 0xCF: out_.flow = Flow::Return; return set(data_32_ ? "iretd" : "iret");
        case 0xD0: case 0xD1: read_modrm(); add_place(size); add_one(); return set(kShifts[static_cast<std::size_t>(middle_)]);
        case 0xD2: case 0xD3: read_modrm(); add_place(size); add_register(1, 1); return set(kShifts[static_cast<std::size_t>(middle_)]);
        case 0xD4: case 0xD5: return byte() == 10 && set(op == 0xD4 ? "aam" : "aad");
        case 0xD7: return segment_.empty() && set("xlatb");
        case 0xE0: return jump("loopne", 1);
        case 0xE1: return jump("loope", 1);
        case 0xE2: return jump("loop", 1);
        case 0xE3: return jump(address_32_ ? "jecxz" : "jcxz", 1);
        case 0xE4: case 0xE5: add_register(size, 0); add_number(1, false); return set("in");
        case 0xE6: case 0xE7: add_number(1, false); add_register(size, 0); return set("out");
        case 0xE8: return jump("call", word());
        case 0xE9: return jump("jmp", word());
        case 0xEA: add_far(); out_.flow = Flow::Jump; return set("jmp");
        case 0xEB: return jump("jmp", 1);
        case 0xEC: case 0xED: add_register(size, 0); add_register(2, 2); return set("in");
        case 0xEE: case 0xEF: add_register(2, 2); add_register(size, 0); return set("out");
        case 0xF4: return set("hlt");
        case 0xF5: return set("cmc");
        case 0xF6: case 0xF7:
            read_modrm();
            add_place(size);
            if (middle_ < 2) add_number(size, true);
            return set(kOfOne[static_cast<std::size_t>(middle_)]);
        case 0xF8: return set("clc");
        case 0xF9: return set("stc");
        case 0xFA: return set("cli");
        case 0xFB: return set("sti");
        case 0xFC: return set("cld");
        case 0xFD: return set("std");
        case 0xFE: case 0xFF: return of_a_place(op, size);
        default: return false;
        }
    }

    bool arithmetic(std::uint8_t op, int size) {
        const int form = op & 7;
        if (form >= 6) {
            constexpr std::array<std::string_view, 4> kDecimal = {"daa", "das", "aaa", "aas"};
            if (op == 0x0F) return two_bytes();
            if (op >= 0x20) return form == 7 && set(kDecimal[static_cast<std::size_t>(op >> 3 & 3)]);
            add(named(kSegments[static_cast<std::size_t>(op >> 3 & 3)]));
            return set(form == 6 ? "push" : "pop");
        }
        if (form >= 4) {
            add_register(size, 0);
            add_number(size, true);
        } else {
            read_modrm();
            if (form < 2) add_place(size);
            add_register(size, middle_);
            if (form >= 2) add_place(size);
        }
        return set(kArithmetic[static_cast<std::size_t>(op >> 3)]);
    }

    void add_absolute(int size) {
        Operand o;
        o.kind = Operand::Kind::Memory;
        o.size = size;
        o.segment_register = segment_;
        o.at = here();
        o.width = address_32_ ? 4 : 2;
        o.number = number(o.width, false);
        add(o);
    }
    void add_known(int value) {
        Operand o;
        o.kind = Operand::Kind::Number;
        o.number = value;
        add(o);
    }
    void add_one() { add_known(1); }
    void add_three() { add_known(3); }

    // With a segment register in front the operands have to be written.
    bool string_of_memory(std::string_view bytes, std::string_view words, std::string_view longs, int size, std::string_view written) {
        if (segment_.empty()) return move_string(bytes, words, longs, size == 1);
        Operand from, to;
        from.kind = to.kind = Operand::Kind::Memory;
        from.size = to.size = size;
        from.base = address_32_ ? "esi" : "si";
        from.segment_register = segment_;
        to.base = address_32_ ? "edi" : "di";
        to.segment_register = "es";
        if (written == "movs") add(to);
        add(from);
        if (written == "cmps") add(to);
        return set(written);
    }
    bool returns(std::uint8_t op) {
        out_.flow = Flow::Return;
        out_.is_far = op >= 0xCA;
        return set("ret");
    }
    bool of_a_place(std::uint8_t op, int size) {
        read_modrm();
        if (op == 0xFE && middle_ > 1) return false;
        out_.is_far = middle_ == 3 || middle_ == 5;
        if (out_.is_far && mode_ == 3) return false;
        add_place(out_.is_far ? size + 2 : size);
        constexpr Names kNames = {"inc", "dec", "call", "call", "jmp", "jmp", "push", ""};
        if (middle_ == 2 || middle_ == 3) out_.flow = Flow::Call;
        if (middle_ == 4 || middle_ == 5) out_.flow = Flow::Jump;
        return set(kNames[static_cast<std::size_t>(middle_)]);
    }

    bool two_bytes() {
        const std::uint8_t op = byte();
        const int size = (op & 1) != 0 ? word() : 1;
        const auto register_and_place = [&](int from, std::string_view name) {
            read_modrm();
            add_register(word(), middle_);
            add_place(from);
            return set(name);
        };
        const auto place_and_register = [&](int of, std::string_view name) {
            read_modrm();
            add_place(of);
            add_register(of, middle_);
            return set(name);
        };
        const auto special = [&](const Names& names, bool is_read) {
            read_modrm();
            if (mode_ != 3) return false;
            const Operand other = named(names[static_cast<std::size_t>(middle_)]);
            if (!is_read) add(other);
            add_register(4, low_);
            if (is_read) add(other);
            return set("mov");
        };
        switch (op >> 4) {
        case 0x8: return jump(kJumps[op & 15], word());
        case 0x9: read_modrm(); add_place(1); return set(kSets[op & 15]);
        default: break;
        }
        if (op >= 0xC8 && op <= 0xCF) {
            add_register(4, op & 7);
            return set("bswap");
        }
        switch (op) {
        case 0x00: {
            constexpr Names kNames = {"sldt", "str", "lldt", "ltr", "verr", "verw", "", ""};
            read_modrm();
            add_place(2);
            return set(kNames[static_cast<std::size_t>(middle_)]);
        }
        case 0x01: {
            constexpr Names kNames = {"sgdt", "sidt", "lgdt", "lidt", "smsw", "", "lmsw", "invlpg"};
            read_modrm();
            add_place(middle_ < 4 ? 6 : middle_ == 7 ? 1 : 2);
            return set(kNames[static_cast<std::size_t>(middle_)]);
        }
        case 0x02: return register_and_place(word(), "lar");
        case 0x03: return register_and_place(word(), "lsl");
        case 0x06: return set("clts");
        case 0x08: return set("invd");
        case 0x09: return set("wbinvd");
        case 0x20: return special(kControl, true);
        case 0x21: return special(kDebug, true);
        case 0x22: return special(kControl, false);
        case 0x23: return special(kDebug, false);
        case 0x24: return special(kTest, true);
        case 0x26: return special(kTest, false);
        case 0x30: return set("wrmsr");
        case 0x31: return set("rdtsc");
        case 0x32: return set("rdmsr");
        case 0xA0: add(named("fs")); return set("push");
        case 0xA1: add(named("fs")); return set("pop");
        case 0xA2: return set("cpuid");
        case 0xA3: return place_and_register(word(), "bt");
        case 0xA4: case 0xAC: place_and_register(word(), op == 0xA4 ? "shld" : "shrd"); add_number(1, false); return true;
        case 0xA5: case 0xAD: place_and_register(word(), op == 0xA5 ? "shld" : "shrd"); add_register(1, 1); return true;
        case 0xA8: add(named("gs")); return set("push");
        case 0xA9: add(named("gs")); return set("pop");
        case 0xAB: return place_and_register(word(), "bts");
        case 0xAF: return register_and_place(word(), "imul");
        case 0xB0: case 0xB1: return place_and_register(size, "cmpxchg");
        case 0xB2: return register_and_place(word() + 2, "lss") && mode_ != 3;
        case 0xB3: return place_and_register(word(), "btr");
        case 0xB4: return register_and_place(word() + 2, "lfs") && mode_ != 3;
        case 0xB5: return register_and_place(word() + 2, "lgs") && mode_ != 3;
        case 0xB6: return register_and_place(1, "movzx");
        case 0xB7: return register_and_place(2, "movzx");
        case 0xBA: {
            constexpr Names kNames = {"", "", "", "", "bt", "bts", "btr", "btc"};
            read_modrm();
            add_place(word());
            add_number(1, false);
            return set(kNames[static_cast<std::size_t>(middle_)]);
        }
        case 0xBB: return place_and_register(word(), "btc");
        case 0xBC: return register_and_place(word(), "bsf");
        case 0xBD: return register_and_place(word(), "bsr");
        case 0xBE: return register_and_place(1, "movsx");
        case 0xBF: return register_and_place(2, "movsx");
        case 0xC0: case 0xC1: return place_and_register(size, "xadd");
        case 0xC7: read_modrm(); add_place(8); return mode_ != 3 && middle_ == 1 && set("cmpxchg8b");
        default: return false;
        }
    }

    bool coprocessor(int group) {
        read_modrm();
        const auto of = static_cast<std::size_t>(group), middle = static_cast<std::size_t>(middle_);
        const auto as_waiting = [&](std::string_view name) {
            // (fnstsw with FWAIT in front is fstsw)
            constexpr std::array<std::pair<std::string_view, std::string_view>, 8> kPairs = {{
                {"fnstenv", "fstenv"}, {"fnstcw", "fstcw"}, {"fnsave", "fsave"}, {"fnstsw", "fstsw"}, {"fnclex", "fclex"}, {"fninit", "finit"}, {"fneni", "feni"}, {"fndisi", "fdisi"}}};
            for (const auto& [without, with] : kPairs)
                if (out_.waits && name == without) return with;
            return name;
        };
        if (mode_ != 3) {
            add_place(kFloatSizes[of][middle]);
            return set(as_waiting(kFloatMemory[of][middle]));
        }
        const Operand top = named(kStack[0]), other = named(kStack[static_cast<std::size_t>(low_)]);
        const auto one = [&](std::string_view name) {
            add(other);
            return set(name);
        };
        const auto two = [&](std::string_view name, bool to_top) {
            add(to_top ? top : other);
            add(to_top ? other : top);
            return set(name);
        };
        switch (group) {
        case 0: return middle_ == 2 || middle_ == 3 ? one(kFloatMemory[0][middle]) : two(kFloatMemory[0][middle], true);
        case 1:
            if (middle_ == 0) return one("fld");
            if (middle_ == 1) return one("fxch");
            if (middle_ == 2) return low_ == 0 && set("fnop");
            return middle_ >= 4 && set(kFloatAlone[static_cast<std::size_t>((middle_ - 4) * 8 + low_)]);
        case 2: return middle_ == 5 && low_ == 1 && set("fucompp");
        case 3: {
            constexpr Names kNames = {"fneni", "fndisi", "fnclex", "fninit", "fsetpm", "", "", ""};
            return middle_ == 4 && set(as_waiting(kNames[static_cast<std::size_t>(low_)]));
        }
        case 4: {
            constexpr Names kNames = {"fadd", "fmul", "", "", "fsubr", "fsub", "fdivr", "fdiv"};
            return two(kNames[middle], false);
        }
        case 5: {
            constexpr Names kNames = {"ffree", "", "fst", "fstp", "fucom", "fucomp", "", ""};
            return one(kNames[middle]);
        }
        case 6: {
            constexpr Names kNames = {"faddp", "fmulp", "", "", "fsubrp", "fsubp", "fdivrp", "fdivp"};
            if (middle_ == 3) return low_ == 1 && set("fcompp");
            return two(kNames[middle], false);
        }
        default:
            if (middle_ != 4 || low_ != 0) return false;
            add_register(2, 0);
            return set(as_waiting("fnstsw"));
        }
    }

    std::span<const std::uint8_t> code_;
    std::size_t from_, at_;
    const bool is_32_;
    bool data_32_, address_32_;
    const bool takes_waits_;
    bool is_over_ = false;
    std::string_view segment_;
    int mode_ = 0, middle_ = 0, low_ = 0;       // of the byte that says the operands
    Operand place_;                             // ... and the memory it means
    Instruction out_;
};

}  // namespace

Instruction read_instruction(std::span<const std::uint8_t> code, std::size_t at, bool is_32, bool takes_waits) { return Reader(code, at, is_32, takes_waits).run(); }

}  // namespace cb::build::front
