#include "build/front/assembler.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "build/front/call_rules.hpp"
#include "build/front/lower.hpp"

namespace cb::build::front {
namespace {

using Bytes = std::vector<std::uint8_t>;
using Patch = AssembledCode::Patch;

struct Wrong {
    int number;
    std::string text;
};

std::string lower_case(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

template <std::size_t N>
int place_in(const std::array<std::string_view, N>& all, std::string_view name) {
    const auto at = std::ranges::find(all, name);
    return at == all.end() ? -1 : static_cast<int>(at - all.begin());
}

enum class RegisterClass : std::uint8_t { None, General, Segment, Float, Control, Debug };

struct Register {
    RegisterClass of = RegisterClass::None;
    int number = 0;
    int size = 0;
};

Register register_named(std::string_view name) {
    static constexpr std::array<std::string_view, 8> kBytes{"al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"}, kWords{"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"},
        kLongs{"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"}, kControl{"cr0", "", "cr2", "cr3", "cr4", "", "", ""}, kDebug{"dr0", "dr1", "dr2", "dr3", "", "", "dr6", "dr7"};
    static constexpr std::array<std::string_view, 6> kSegments{"es", "cs", "ss", "ds", "fs", "gs"};
    if (name.empty()) return {};
    if (const int n = place_in(kBytes, name); n >= 0) return {RegisterClass::General, n, 1};
    if (const int n = place_in(kWords, name); n >= 0) return {RegisterClass::General, n, 2};
    if (const int n = place_in(kLongs, name); n >= 0) return {RegisterClass::General, n, 4};
    if (const int n = place_in(kSegments, name); n >= 0) return {RegisterClass::Segment, n, 2};
    if (const int n = place_in(kControl, name); n >= 0) return {RegisterClass::Control, n, 4};
    if (const int n = place_in(kDebug, name); n >= 0) return {RegisterClass::Debug, n, 4};
    if (name == "st") return {RegisterClass::Float, 0, 10};
    return {};
}

// ---- operands

struct Operand {
    Register reg;                                   // when it is a register and nothing else
    bool is_memory = false;
    int size = 0;                                   // 0: nothing says it
    bool size_is_said = false;                      // `byte ptr`
    int size_of_member = 0;                         // of a number that is the SIZE of a member: only what has its size takes it
    int base = -1, index = -1, scale = 1;
    std::int64_t number = 0;
    const ValueDeclaration* declaration = nullptr;  // its address is part of it
    const LabelDeclaration* label = nullptr;
    int segment = -1;
    bool is_short = false;
    bool is_segment = false;                        // `seg x`
    Distance distance = Distance::Default;          // `near ptr`, `far ptr`

    bool is_register(int of_size = 0) const { return reg.of == RegisterClass::General && (of_size == 0 || reg.size == of_size); }
    bool is_accumulator() const { return is_register() && reg.number == 0; }
    bool is_float() const { return reg.of == RegisterClass::Float; }
    bool is_number() const { return !is_memory && reg.of == RegisterClass::None && base < 0 && index < 0 && label == nullptr; }
    bool is_known() const { return is_number() && declaration == nullptr; }
    bool is_place() const { return is_memory || is_register(); }
};

struct Word {
    enum class Kind : std::uint8_t { End, Name, Number, Character, Mark };
    Kind kind = Kind::End;
    std::string text;                               // a name in small letters
    const Declaration* declaration = nullptr;
};

class OperandReader {
public:
    OperandReader(const Unit& unit, const std::vector<Word>& words, std::size_t from) : types_(unit.types), is_16_(unit.target.is_16()), target_(unit.target), words_(words), at_(from) {}

    bool at_end() const { return peek().kind == Word::Kind::End; }
    bool accept(std::string_view mark) {
        if (!is_mark(mark)) return false;
        ++at_;
        return true;
    }
    Operand read() {
        Operand o = expression(0);
        if (!at_end() && !is_mark(",")) throw Wrong{2400, "inline assembler syntax error; found '" + peek().text + "'"};
        return o;
    }

private:
    const Word& peek(std::size_t further = 0) const { return words_[std::min(at_ + further, words_.size() - 1)]; }
    bool is_mark(std::string_view mark) const { return peek().kind == Word::Kind::Mark && peek().text == mark; }

    // (`or` binds least; `*` most)
    // The operators of C are there as well, but for `==` and `!=` in 16 bits, and bind as the words do.
    int strength() const {
        const Word& w = peek();
        if (w.kind == Word::Kind::Name && w.declaration == nullptr) {
            if (w.text == "or" || w.text == "xor") return 1;
            if (w.text == "and") return 2;
            if (w.text == "eq" || w.text == "ne" || w.text == "lt" || w.text == "le" || w.text == "gt" || w.text == "ge") return 3;
            if (w.text == "mod" || w.text == "shl" || w.text == "shr") return 5;
        }
        if (is_mark("|") || is_mark("^")) return 1;
        if (is_mark("&")) return 2;
        if (is_mark("<") || is_mark("<=") || is_mark(">") || is_mark(">=") || (!is_16_ && (is_mark("==") || is_mark("!=")))) return 3;
        if (is_mark("+") || is_mark("-")) return 4;
        if (is_mark("*") || is_mark("/") || is_mark("%") || is_mark("<<") || is_mark(">>")) return 5;
        return 0;
    }
    Operand expression(int least) {
        Operand left = unary();
        for (int s = strength(); s > least; s = strength()) {
            const std::string op = words_[at_++].text;
            left = combined(op, std::move(left), expression(s));
        }
        return left;
    }
    void as_address(Operand& o) const {        // a register within [ ]
        if (o.reg.of == RegisterClass::None) return;
        if (is_16_) {
            const int n = o.reg.number;
            if (!o.is_register(2) || (n != kBX && n < kBP)) throw Wrong{2403, "register must be base/index"};
            (n >= kSI ? o.index : o.base) = n;
        } else {
            if (!o.is_register(4)) throw Wrong{2404, "illegal register in memory operand"};
            o.base = o.reg.number;
        }
        o.reg = {};
    }
    static constexpr int kBX = 3, kBP = 5, kSI = 6;
    Operand sum(Operand a, Operand b) {
        as_address(a);
        as_address(b);
        if (a.declaration != nullptr && b.declaration != nullptr) throw Wrong{2408, "illegal type on PTR operator"};
        for (const auto& [reg, scale] : {std::pair{b.base, 1}, std::pair{b.index, b.scale}}) {
            if (reg < 0) continue;
            if (is_16_) {       // (one of BX and BP, one of SI and DI)
                int& place = reg >= kSI ? a.index : a.base;
                if (place >= 0) throw Wrong{2402, "register must be " + std::string(reg >= kSI ? "base" : "index")};
                place = reg;
                continue;
            }
            if (scale == 1 && a.base < 0) a.base = reg;
            else if (a.index < 0) {
                a.index = reg;
                a.scale = scale;
            } else throw Wrong{2405, "more than two registers in a memory operand"};
        }
        a.is_memory = a.is_memory || b.is_memory;
        a.number += b.number;
        if (b.size_of_member != 0) a.size_of_member = b.size_of_member;
        if (b.declaration != nullptr) a.declaration = b.declaration;
        if (b.label != nullptr) a.label = b.label;
        if (b.segment >= 0) a.segment = b.segment;
        if (!a.size_is_said && (b.size_is_said || a.size == 0)) {
            a.size = b.size;
            a.size_is_said = b.size_is_said;
        }
        return a;
    }
    Operand combined(const std::string& op, Operand a, Operand b) {
        if (op == "+") return sum(std::move(a), std::move(b));
        if (op == "*" && !is_16_ && (a.reg.of != RegisterClass::None || b.reg.of != RegisterClass::None)) {
            if (b.reg.of != RegisterClass::None) std::swap(a, b);
            if (!a.is_register(4) || !b.is_known() || a.reg.number == 4 || (b.number != 1 && b.number != 2 && b.number != 4 && b.number != 8)) throw Wrong{2404, "illegal register or scale in memory operand"};
            Operand o;
            o.index = a.reg.number;
            o.scale = static_cast<int>(b.number);
            return o;
        }
        if (op == "-" && b.is_known()) {
            b.number = -b.number;
            return sum(std::move(a), std::move(b));
        }
        if (!a.is_known() || !b.is_known()) throw Wrong{2425, "'" + op + "' : non-constant expression"};
        std::int64_t& n = a.number;
        const std::int64_t by = b.number;
        const auto is = [&](std::string_view word, std::string_view mark) { return op == word || op == mark; };
        const auto truth = [](bool is_true) { return is_true ? -1 : 0; };
        if ((op == "/" || is("mod", "%")) && by == 0) throw Wrong{2425, "divide by 0"};
        if (op == "*") n *= by;
        else if (op == "/") n /= by;
        else if (is("mod", "%")) n %= by;
        else if (is("and", "&")) n &= by;
        else if (is("or", "|")) n |= by;
        else if (is("xor", "^")) n ^= by;
        else if (is("eq", "==")) n = truth(n == by);
        else if (is("ne", "!=")) n = truth(n != by);
        else if (is("lt", "<")) n = truth(n < by);
        else if (is("le", "<=")) n = truth(n <= by);
        else if (is("gt", ">")) n = truth(n > by);
        else if (is("ge", ">=")) n = truth(n >= by);
        else if (by < 0 || by > 31) n = 0;
        else if (is("shl", "<<")) n = static_cast<std::int32_t>(static_cast<std::uint32_t>(n) << by);
        else n >>= by;
        return a;
    }

    Operand complement() {
        Operand o = unary();
        if (!o.is_known()) throw Wrong{2425, "'not' : non-constant expression"};
        o.number = ~o.number;
        return o;
    }
    Operand unary() {
        if (accept("-")) {
            Operand o = unary();
            if (!o.is_known()) throw Wrong{2425, "'-' : non-constant expression"};
            o.number = -o.number;
            return o;
        }
        if (accept("+")) return unary();
        if (accept("~")) return complement();
        const Word& w = peek();
        if (w.kind != Word::Kind::Name || w.declaration != nullptr) return with_suffixes(primary());
        if (w.text == "not") {
            ++at_;
            return complement();
        }
        if (w.text == "high" || w.text == "low") {
            ++at_;
            Operand o = unary();
            if (!o.is_known()) throw Wrong{2425, "'" + w.text + "' : non-constant expression"};
            o.number = (w.text == "high" ? o.number >> 8 : o.number) & 0xFF;
            return o;
        }
        if (w.text == "offset") {
            ++at_;
            Operand o = unary();
            if (o.base >= 0 || o.index >= 0 || o.label != nullptr || o.reg.of != RegisterClass::None || is_local(o.declaration)) throw Wrong{2415, "improper operand type"};
            o.is_memory = false;
            o.size = 0;
            return o;
        }
        if (w.text == "short") {
            ++at_;
            Operand o = unary();
            o.is_short = true;
            return o;
        }
        if (w.text == "seg" && is_16_) {
            ++at_;
            Operand o = unary();
            if (o.declaration == nullptr || o.base >= 0 || o.index >= 0 || is_local(o.declaration)) throw Wrong{2415, "improper operand type"};
            o.is_memory = false;
            o.size = 0;
            o.number = 0;
            o.is_segment = true;
            return o;
        }
        if ((w.text == "near" || w.text == "far") && peek(1).text == "ptr") {
            const bool is_far = w.text == "far";
            if (is_far && !is_16_) throw Wrong{2415, "improper operand type"};
            at_ += 2;
            Operand o = unary();
            o.distance = is_far ? Distance::Far : Distance::Near;
            if (is_16_ && o.is_memory && as<FunctionDeclaration>(o.declaration) == nullptr) {
                o.size = is_far ? 4 : 2;
                o.size_is_said = true;
            }
            return o;
        }
        static constexpr std::array<std::pair<std::string_view, int>, 6> kSizes{{{"byte", 1}, {"word", 2}, {"dword", 4}, {"fword", 6}, {"qword", 8}, {"tbyte", 10}}};
        for (const auto& [name, size] : kSizes)
            if (w.text == name && peek(1).text == "ptr") {
                at_ += 2;
                Operand o = expression(3);
                if (o.reg.of != RegisterClass::None) {
                    if (o.reg.size != size) throw Wrong{2408, "illegal type on PTR operator in operand"};
                    return o;
                }
                o.size = size;
                o.size_is_said = true;
                return o;
            }
        if (w.text == "type" || w.text == "size" || w.text == "length") return size_of_name();
        return with_suffixes(primary());
    }
    Operand size_of_name() {
        const std::string what = words_[at_++].text;
        const Word& name = words_[at_];
        QualifiedType t;
        Operand o;
        if (const auto* v = as<ValueDeclaration>(name.declaration)) t = v->type;
        else if (const auto* d = as<TypedefDeclaration>(name.declaration)) t = d->type;
        else if (const auto* c = as<ClassDeclaration>(name.declaration); c != nullptr && c->is_defined) t.type = c->type;
        else if (const auto* e = as<EnumDeclaration>(name.declaration)) t.type = e->type;
        else throw Wrong{2400, "inline assembler syntax error; found '" + name.text + "'"};
        ++at_;
        if (t->is_function()) {
            o.number = what == "size" ? (!is_16_ || target_.of_code(static_cast<const FunctionType*>(t.type)->distance) == Distance::Far ? 4 : 2) : what == "type" ? -1 : 1;
        } else {
            const std::int64_t whole = types_.size_of(t);
            while (const auto* a = as<ArrayType>(t.type)) t = a->element;
            const std::int64_t one = std::max<std::int64_t>(types_.size_of(t), 1);
            o.number = what == "size" ? whole : what == "type" ? one : whole / one;
        }
        // (Microsoft's adds what stands behind the name: SIZE r.b is the size of r and where b is in it)
        while (is_mark(".") || is_mark("[")) {
            if (accept("[")) {
                const Operand n = within_brackets();
                if (!n.is_known()) throw Wrong{2425, "'[' : non-constant expression"};
                o.number += n.number;
                continue;
            }
            ++at_;
            const auto* f = as<FieldDeclaration>(words_[at_].declaration);
            if (f == nullptr || f->is_bit_field) throw Wrong{2411, "'" + words_[at_].text + "' : identifier is not a legal struct/union member name"};
            ++at_;
            o.number += f->offset;
            o.size_of_member = size_of(f->type);
        }
        return o;
    }

    static bool is_local(const ValueDeclaration* d) {
        const auto* v = as<VariableDeclaration>(d);
        return v != nullptr && v->is_local && v->storage != Storage::Static;
    }
    int size_of(QualifiedType t) const {
        while (const auto* a = as<ArrayType>(t.type)) t = a->element;
        if (t->is_class() || t->is_void() || t->is_function()) return 0;
        return static_cast<int>(types_.size_of(t));
    }

    Operand primary() {
        const Word& w = words_[at_];
        Operand o;
        if (accept("(")) {
            o = expression(0);
            if (!accept(")")) throw Wrong{2400, "inline assembler syntax error; found '" + peek().text + "', expected ')'"};
            return o;
        }
        if (accept("[")) return within_brackets();
        if (w.kind == Word::Kind::End) throw Wrong{2400, "inline assembler syntax error; found 'newline'"};
        ++at_;
        if (w.kind == Word::Kind::Number) {
            o.number = number(w.text);
            return o;
        }
        if (w.kind == Word::Kind::Character) {
            for (const char c : std::string_view(w.text).substr(1, w.text.size() - 2)) o.number = o.number << 8 | static_cast<unsigned char>(c);
            return o;
        }
        if (w.kind != Word::Kind::Name) throw Wrong{2400, "inline assembler syntax error; found '" + w.text + "'"};
        if (w.declaration != nullptr) return of_name(w.declaration, w.text);
        o.reg = register_named(w.text);
        if (o.reg.of == RegisterClass::None) throw Wrong{2400, "inline assembler syntax error; found '" + w.text + "'"};
        // (those of the 80386 are not known to a compiler for 16 bits)
        if (is_16_ && (o.is_register(4) || o.reg.of == RegisterClass::Control || o.reg.of == RegisterClass::Debug || (o.reg.of == RegisterClass::Segment && o.reg.number > 3)))
            throw Wrong{2415, "improper operand type"};
        if (o.is_float() && accept("(")) {
            const Operand n = expression(0);
            if (!n.is_known() || n.number < 0 || n.number > 7 || !accept(")")) throw Wrong{2415, "improper operand type"};
            o.reg.number = static_cast<int>(n.number);
        }
        if (o.reg.of == RegisterClass::Segment && accept(":")) {
            const int segment = o.reg.number;
            o = unary();
            if (o.reg.of != RegisterClass::None) throw Wrong{2415, "improper operand type"};
            o.segment = segment;
            o.is_memory = true;
        }
        return o;
    }
    Operand within_brackets() {
        Operand o = expression(0);
        if (!accept("]")) throw Wrong{2400, "inline assembler syntax error; found '" + peek().text + "', expected ']'"};
        as_address(o);
        o.is_memory = !o.is_known();        // ([5] is 5)
        return o;
    }
    Operand of_name(const Declaration* d, const std::string& text) const {
        Operand o;
        if (const auto* e = as<EnumeratorDeclaration>(d)) {
            o.number = e->value;
        } else if (const auto* l = as<LabelDeclaration>(d)) {
            o.label = l;
        } else if (const auto* v = as<VariableDeclaration>(d)) {
            if (v->attributes.is_thread) throw Wrong{2415, "improper operand type"};
            o.declaration = v;
            o.is_memory = true;
            o.size = size_of(v->type);
        } else if (const auto* f = as<FunctionDeclaration>(d)) {
            o.declaration = f;      // (what is read at its address, but for a jump and a call)
            o.is_memory = true;
            o.size = is_16_ ? 2 : 4;
        } else {
            throw Wrong{2400, "inline assembler syntax error; found '" + text + "'"};
        }
        return o;
    }
    // x[ebx], [ebx].member, [ebx]variable.member
    Operand with_suffixes(Operand o) {
        while (true) {
            if (accept("[")) {
                const int size = o.size;
                const bool is_said = o.size_is_said;
                o = sum(std::move(o), within_brackets());
                if (size != 0) {
                    o.size = size;
                    o.size_is_said = is_said;
                }
                continue;
            }
            // (the variable says only which record is meant)
            if (o.is_memory && as<VariableDeclaration>(peek().declaration) != nullptr && peek(1).text == ".") ++at_;
            if (!is_mark(".")) return o;
            ++at_;
            const auto* f = as<FieldDeclaration>(words_[at_].declaration);
            if (f == nullptr || f->is_bit_field) throw Wrong{2411, "'" + words_[at_].text + "' : identifier is not a legal struct/union member name"};
            ++at_;
            as_address(o);
            o.is_memory = true;
            o.number += f->offset;
            if (!o.size_is_said) o.size = size_of(f->type);
        }
    }

    // 10, 0x1F, 1Fh, 17o, 101b
    static std::int64_t number(const std::string& written) {
        std::string s = lower_case(written);
        unsigned base = 10;
        if (s.starts_with("0x")) {
            base = 16;
            s.erase(0, 2);
        } else if (s.back() == 'h') base = 16;
        else if (s.back() == 'o' || s.back() == 'q') base = 8;
        else if (s.back() == 'b') base = 2;
        if (base != 10 && !lower_case(written).starts_with("0x")) s.pop_back();
        std::uint64_t n = 0;
        for (const char c : s) {
            const unsigned digit = c >= '0' && c <= '9' ? static_cast<unsigned>(c - '0') : c >= 'a' && c <= 'f' ? static_cast<unsigned>(c - 'a' + 10) : 99;
            if (digit >= base) throw Wrong{2021, "'" + written + "' : bad number"};
            n = n * base + digit;
        }
        return static_cast<std::int64_t>(n);
    }

    const TypeTable& types_;
    const bool is_16_;
    const Target& target_;
    const std::vector<Word>& words_;
    std::size_t at_;
};

// ---- instructions

struct Plain {
    std::string_view name;
    std::array<std::uint8_t, 3> bytes;
    std::uint8_t count;

    bool begins_with(int b) const { return bytes[0] == b; }
};
constexpr Plain plain(std::string_view name, int a, int b = -1, int c = -1) {
    return {name, {static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b < 0 ? 0 : b), static_cast<std::uint8_t>(c < 0 ? 0 : c)}, static_cast<std::uint8_t>(c >= 0 ? 3 : b >= 0 ? 2 : 1)};
}
// Those that stand alone.
constexpr std::array kPlain{
    plain("nop", 0x90), plain("cdq", 0x99), plain("cwd", 0x66, 0x99), plain("cwde", 0x98), plain("cbw", 0x66, 0x98),
    plain("pushfd", 0x9C), plain("pushf", 0x66, 0x9C), plain("popfd", 0x9D), plain("popf", 0x66, 0x9D), plain("pushad", 0x60), plain("pusha", 0x66, 0x60), plain("popad", 0x61),
    plain("popa", 0x66, 0x61), plain("leave", 0xC9), plain("sahf", 0x9E), plain("lahf", 0x9F), plain("cmc", 0xF5), plain("clc", 0xF8), plain("stc", 0xF9), plain("cli", 0xFA),
    plain("sti", 0xFB), plain("cld", 0xFC), plain("std", 0xFD), plain("hlt", 0xF4), plain("into", 0xCE), plain("iretd", 0xCF), plain("iret", 0x66, 0xCF), plain("daa", 0x27),
    plain("das", 0x2F), plain("aaa", 0x37), plain("aas", 0x3F), plain("aad", 0xD5, 0x0A), plain("aam", 0xD4, 0x0A), plain("wait", 0x9B), plain("fwait", 0x9B), plain("cpuid", 0x0F, 0xA2), plain("rdtsc", 0x0F, 0x31),
    plain("invd", 0x0F, 0x08), plain("wbinvd", 0x0F, 0x09), plain("clts", 0x0F, 0x06), plain("rdmsr", 0x0F, 0x32), plain("wrmsr", 0x0F, 0x30),
    plain("movsb", 0xA4), plain("movsw", 0x66, 0xA5), plain("movsd", 0xA5), plain("cmpsb", 0xA6), plain("cmpsw", 0x66, 0xA7), plain("cmpsd", 0xA7), plain("stosb", 0xAA),
    plain("stosw", 0x66, 0xAB), plain("stosd", 0xAB), plain("lodsb", 0xAC), plain("lodsw", 0x66, 0xAD), plain("lodsd", 0xAD), plain("scasb", 0xAE), plain("scasw", 0x66, 0xAF),
    plain("scasd", 0xAF), plain("insb", 0x6C), plain("insw", 0x66, 0x6D), plain("insd", 0x6D), plain("outsb", 0x6E), plain("outsw", 0x66, 0x6F), plain("outsd", 0x6F),
    plain("fchs", 0xD9, 0xE0), plain("fabs", 0xD9, 0xE1), plain("ftst", 0xD9, 0xE4), plain("fxam", 0xD9, 0xE5), plain("fld1", 0xD9, 0xE8), plain("fldl2t", 0xD9, 0xE9),
    plain("fldl2e", 0xD9, 0xEA), plain("fldpi", 0xD9, 0xEB), plain("fldlg2", 0xD9, 0xEC), plain("fldln2", 0xD9, 0xED), plain("fldz", 0xD9, 0xEE), plain("f2xm1", 0xD9, 0xF0),
    plain("fyl2x", 0xD9, 0xF1), plain("fptan", 0xD9, 0xF2), plain("fpatan", 0xD9, 0xF3), plain("fxtract", 0xD9, 0xF4), plain("fprem1", 0xD9, 0xF5), plain("fdecstp", 0xD9, 0xF6),
    plain("fincstp", 0xD9, 0xF7), plain("fprem", 0xD9, 0xF8), plain("fyl2xp1", 0xD9, 0xF9), plain("fsqrt", 0xD9, 0xFA), plain("fsincos", 0xD9, 0xFB), plain("frndint", 0xD9, 0xFC),
    plain("fscale", 0xD9, 0xFD), plain("fsin", 0xD9, 0xFE), plain("fcos", 0xD9, 0xFF), plain("fnop", 0xD9, 0xD0), plain("fcompp", 0xDE, 0xD9), plain("fucompp", 0xDA, 0xE9),
    plain("finit", 0x9B, 0xDB, 0xE3), plain("fninit", 0xDB, 0xE3), plain("fclex", 0x9B, 0xDB, 0xE2), plain("fnclex", 0xDB, 0xE2),
    plain("feni", 0x9B, 0xDB, 0xE0), plain("fneni", 0xDB, 0xE0), plain("fdisi", 0x9B, 0xDB, 0xE1), plain("fndisi", 0xDB, 0xE1), plain("fsetpm", 0x9B, 0xDB, 0xE4),
};
// Those of strings whose operands are written. The operands say the size and the segment; the addresses are
// SI's and DI's whatever is written, and stay out of the code.
constexpr std::array<std::pair<std::string_view, int>, 9> kStrings{
    {{"lods", 0xAC}, {"stos", 0xAA}, {"scas", 0xAE}, {"movs", 0xA4}, {"cmps", 0xA6}, {"ins", 0x6C}, {"outs", 0x6E}, {"xlat", 0xD7}, {"xlatb", 0xD7}}};
// Those of the 80186 and later ones.
constexpr std::array<std::string_view, 8> kOf186{"pusha", "popa", "leave", "insb", "insw", "outsb", "outsw", "fsetpm"};

// The end of jcc and setcc.
int condition(std::string_view s) {
    static constexpr std::array<std::string_view, 16> kFirst{"o", "no", "b", "ae", "e", "ne", "be", "a", "s", "ns", "p", "np", "l", "ge", "le", "g"},
        kSecond{"", "", "c", "nc", "z", "nz", "na", "nbe", "", "", "pe", "po", "nge", "nl", "ng", "nle"}, kThird{"", "", "nae", "nb", "", "", "", "", "", "", "", "", "", "", "", ""};
    if (s.empty()) return -1;
    return std::max({place_in(kFirst, s), place_in(kSecond, s), place_in(kThird, s)});
}

class Assembler {
public:
    Assembler(Unit& unit, bool short_jumps) : unit_(unit), is_16_(unit.target.is_16()), processor_(unit.target.processor), short_jumps_(short_jumps && !is_16_) {}

    AssembledCode run(const std::vector<const AssemblyLine*>& lines) {
        for (const AssemblyLine* line : lines) {
            if (line->label != nullptr) {
                Piece& p = pieces_.emplace_back();
                p.label = line->label;
                p.is_label = true;
            }
            if (line->text.empty()) continue;
            Piece piece;
            now_ = &piece;
            has_waited_ = false;
            try {
                instruction(words_of(*line));
            } catch (const Wrong& w) {
                unit_.diagnostics.error(line->at, w.number, w.text);
                continue;
            }
            pieces_.push_back(std::move(piece));
        }
        return joined();
    }

private:
    // An instruction; a jump's target is put in when all are there.
    struct Piece {
        Bytes bytes;
        std::vector<Patch> patches;
        bool is_label = false;
        const LabelDeclaration* label = nullptr;    // it stands here, or it is jumped to
        Bytes far_form, short_form;                 // of a jump, without the distance
        bool is_short = false;
        std::int32_t plus = 0;
    };

    static std::vector<Word> words_of(const AssemblyLine& line) {
        const std::string& s = line.text;
        std::vector<Word> out;
        const auto is_letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || c == '@' || c == '?'; };
        const auto is_digit = [](char c) { return c >= '0' && c <= '9'; };
        for (std::size_t i = 0; i < s.size();) {
            if (s[i] == ' ' || s[i] == '\t') {
                ++i;
                continue;
            }
            const std::size_t start = i;
            Word w;
            if (is_letter(s[i]) || is_digit(s[i])) {
                w.kind = is_digit(s[i]) ? Word::Kind::Number : Word::Kind::Name;
                while (i < s.size() && (is_letter(s[i]) || is_digit(s[i]))) ++i;
                w.text = lower_case(std::string_view(s).substr(start, i - start));
                for (const AssemblyLine::Use& u : line.uses)
                    if (u.first == start) {
                        w.declaration = u.declaration;
                        w.text = s.substr(start, i - start);
                    }
            } else if (s[i] == '\'' || s[i] == '"') {
                w.kind = Word::Kind::Character;
                i = std::min(s.find(s[i], i + 1), s.size() - 1) + 1;
                w.text = s.substr(start, i - start);
                if (w.text.size() < 2) w.text = "''";
            } else {
                w.kind = Word::Kind::Mark;
                const std::string two = s.substr(i, 2);
                const bool is_one = two == "<<" || two == ">>" || two == "<=" || two == ">=" || two == "==" || two == "!=";
                w.text = s.substr(i, is_one ? 2 : 1);
                i += w.text.size();
            }
            out.push_back(std::move(w));
        }
        out.push_back({Word::Kind::End, "newline", nullptr});
        return out;
    }

    // ---- bytes
    void byte(int b) { now_->bytes.push_back(static_cast<std::uint8_t>(b)); }
    void bytes(std::int64_t v, int size) {
        for (int i = 0; i < size; ++i) byte(static_cast<int>(static_cast<std::uint64_t>(v) >> 8 * i & 0xFF));
    }
    // Four bytes, or with 16 bits two: a number, or an address and a number.
    void address(const Operand& o) {
        if (o.declaration != nullptr) {
            Patch p;
            p.at = now_->bytes.size();
            p.declaration = o.declaration;
            const auto* v = as<VariableDeclaration>(o.declaration);
            const auto* f = as<FunctionDeclaration>(o.declaration);
            if (v != nullptr && v->is_local && v->storage != Storage::Static) p.kind = Patch::Kind::Local;
            else if (o.is_segment) p.kind = Patch::Kind::Segment;
            else if (o.declaration->attributes.is_import && !is_16_ && !(f != nullptr ? f->is_defined : v->is_defined)) p.kind = Patch::Kind::Import;
            p.plus = static_cast<std::int32_t>(o.number);
            now_->patches.push_back(p);
            return bytes(0, word());
        }
        bytes(o.number, word());
    }
    void immediate(const Operand& o, int size) {
        if (!o.is_number()) throw improper();
        if (size == word()) return address(o);
        if (o.declaration != nullptr) throw improper();
        bytes(o.number, size);
    }
    static Wrong improper() { return {2415, "improper operand type"}; }
    static Wrong conflict() { return {2443, "operand size conflict"}; }
    static Wrong wrong_count() { return {2414, "illegal number of operands"}; }

    static bool is_local(const Operand& o) {
        const auto* v = as<VariableDeclaration>(o.declaration);
        return v != nullptr && v->is_local && v->storage != Storage::Static;
    }
    int word() const { return is_16_ ? 2 : 4; }
    bool fits_byte(const Operand& o) const {
        if (!o.is_known()) return false;
        // (to a compiler for 32 bits 0FFFFh is not -1, though both be 16 bits)
        const std::int32_t v = is_16_ ? static_cast<std::int16_t>(o.number) : static_cast<std::int32_t>(o.number);
        return v >= -128 && v <= 127;
    }
    // (Microsoft's for 16 bits has the short form of `mov` for a name only)
    bool is_direct(const Operand& o) const { return o.is_memory && o.base < 0 && o.index < 0 && !is_local(o) && (!is_16_ || o.declaration != nullptr); }

    // The operation's bytes and the operand `rm`, with `field` beside it.
    void encode(std::initializer_list<int> op, int field, const Operand& rm) {
        for (const int b : op) byte(b);
        const auto modrm = [&](int mod, int r) { byte(mod << 6 | field << 3 | r); };
        if (!rm.is_memory) {
            if (rm.reg.of == RegisterClass::None) throw improper();
            return modrm(3, rm.reg.number);
        }
        if (is_16_) return encode_16(field, rm);
        int base = rm.base, index = rm.index, scale = rm.scale;
        if (is_local(rm)) {
            if (base >= 0 && index >= 0) throw Wrong{2405, "more than two registers in a memory operand"};
            if (base >= 0) index = std::exchange(base, -1);
            if (index == 4) throw improper();
            modrm(2, index < 0 ? 5 : 4);
            if (index >= 0) byte(sib(scale, index, 5));
            const std::size_t behind = index < 0 ? 1 : 2;
            address(rm);
            now_->patches.back().modrm = static_cast<int>(behind);
            return;
        }
        if (index == 4 && scale == 1) std::swap(base, index);
        if (index == 4) throw improper();
        if (base < 0) {
            modrm(0, index < 0 ? 5 : 4);
            if (index >= 0) byte(sib(scale, index, 5));
            return address(rm);
        }
        const bool has_none = rm.declaration == nullptr && rm.number == 0 && base != 5;
        const bool is_small = rm.declaration == nullptr && static_cast<std::int32_t>(rm.number) >= -128 && static_cast<std::int32_t>(rm.number) <= 127;
        const int mod = has_none ? 0 : is_small ? 1 : 2;
        modrm(mod, index >= 0 || base == 4 ? 4 : base);
        if (index >= 0 || base == 4) byte(sib(scale, index < 0 ? 4 : index, base));
        if (mod == 1) byte(static_cast<int>(rm.number & 0xFF));
        else if (mod == 2) address(rm);
    }
    // What a register or two, a variable of the frame and a number say with 16 bits.
    void encode_16(int field, const Operand& rm) {
        int base = rm.base;
        const bool in_frame = is_local(rm);
        if (in_frame) {
            if (base >= 0) throw Wrong{2402, "register must be index"};
            base = 5;
        }
        const auto modrm = [&](int mod, int r) { byte(mod << 6 | field << 3 | r); };
        if (base < 0 && rm.index < 0) {
            modrm(0, 6);
            return address(rm);
        }
        const int r = rm.index < 0 ? (base == 3 ? 7 : 6) : base < 0 ? rm.index - 2 : (base == 5 ? 2 : 0) + rm.index - 6;
        const auto number = static_cast<std::int16_t>(rm.number);
        if (rm.declaration != nullptr || number < -128 || number > 127) {
            modrm(2, r);
            return address(rm);
        }
        const bool has_none = number == 0 && r != 6;
        modrm(has_none ? 0 : 1, r);
        if (!has_none) byte(number & 0xFF);
    }
    static int sib(int scale, int index, int base) { return (scale == 8 ? 3 : scale == 4 ? 2 : scale == 2 ? 1 : 0) << 6 | index << 3 | base; }

    // What comes before an instruction: the segment that is meant, and that it works on 16 bits.
    void prefixes(int size, const Operand* memory = nullptr) {
        static constexpr std::array<int, 6> kSegments{0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65};
        if (memory != nullptr && memory->is_memory && memory->segment >= 0) byte(kSegments[static_cast<std::size_t>(memory->segment)]);
        if (size == 2 && !is_16_) byte(0x66);
    }
    void needs(int processor, std::string_view name) const {
        if (processor_ < processor) throw Wrong{2416, "'" + std::string(name) + "' : illegal opcode for processor"};
    }

    // The size both have.
    int size_of_both(const Operand& a, const Operand& b) const {
        if (a.is_register() && b.is_register() && a.reg.size != b.reg.size) throw conflict();
        const int x = a.is_register() ? a.reg.size : a.size, y = b.is_register() ? b.reg.size : b.is_memory ? b.size : 0;
        if (x != 0 && y != 0 && x != y) throw conflict();
        const int size = x != 0 ? x : y;
        if (size == 0) return 1;        // (nothing says it: Microsoft takes a byte)
        if (size != 1 && size != 2 && (size != 4 || is_16_)) throw conflict();
        return size;
    }
    int own_size(const Operand& o) const { return size_of_both(o, Operand{}); }
    // The size of `o`, which a number is moved into, added to or tested with.
    int size_for(const Operand& o, const Operand& number) const {
        const int size = own_size(o);
        if (number.size_of_member != 0 && number.size_of_member != size && !has_no_size(o)) throw conflict();
        return size;
    }

    // ---- instructions
    void instruction(const std::vector<Word>& words) {
        static constexpr std::array<std::pair<std::string_view, int>, 6> kBefore{{{"rep", 0xF3}, {"repe", 0xF3}, {"repz", 0xF3}, {"repne", 0xF2}, {"repnz", 0xF2}, {"lock", 0xF0}}};
        std::size_t at = 0;
        const auto is_before = [&](const auto& p) { return p.first == words[at].text; };
        for (auto known = std::ranges::find_if(kBefore, is_before); known != kBefore.end(); known = std::ranges::find_if(kBefore, is_before)) {
            byte(known->second);
            if (words[++at].kind == Word::Kind::End) return;
        }
        if (words[at].kind != Word::Kind::Name) throw Wrong{2400, "inline assembler syntax error in 'opcode'; found '" + words[at].text + "'"};
        const std::string name = lower_case(words[at].text);
        OperandReader reader(unit_, words, at + 1);
        std::vector<Operand> o;
        if (!reader.at_end())
            do o.push_back(reader.read());
            while (reader.accept(","));
        for (const Operand& x : o)
            for (const int r : {x.reg.of == RegisterClass::General && x.reg.size > 1 ? x.reg.number : 0, x.base, x.index})
                if (r > 0) writes_ |= static_cast<std::uint8_t>(1U << r);
        for (const Operand& x : o)
            if (x.reg.of == RegisterClass::General && x.reg.size == 1) writes_ |= static_cast<std::uint8_t>(1U << (x.reg.number & 3));
        if (name == "_emit" || name == "__emit" || name == "popad") writes_ = 0xFF;     // (anything)
        if (name == "cpuid") writes_ |= 0x0F;
        if (is_16_ && of_386(name)) throw Wrong{2416, "'" + name + "' : illegal opcode for processor"};
        if (is_16_ && name.starts_with('f') && name != "fwait" && (name == "fnop" || !name.starts_with("fn"))) begin_floating(o);
        if (!general(name, o) && !(name.starts_with('f') && floating(name, o))) {
            if (is_known_name(name)) throw wrong_count();
            throw Wrong{2400, "inline assembler syntax error in 'opcode'; found '" + name + "'"};
        }
    }

    static constexpr std::array<std::string_view, 8> kSums{"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"}, kShifts{"rol", "ror", "rcl", "rcr", "shl", "shr", "sal", "sar"},
        kUnary{"", "", "not", "neg", "mul", "imul", "div", "idiv"}, kBits{"", "", "", "", "bt", "bts", "btr", "btc"}, kFloatSums{"fadd", "fmul", "fcom", "fcomp", "fsub", "fsubr", "fdiv", "fdivr"};
    static bool is_known_name(std::string_view name) {
        static constexpr std::array<std::string_view, 40> kOthers{"mov", "movsx", "movzx", "lea", "lds", "les", "lss", "lfs", "lgs", "push", "pop", "xchg", "test", "inc", "dec", "imul", "call", "jmp", "int", "in",
                                                                 "out", "enter", "bswap", "cmpxchg", "xadd", "shld", "shrd", "bsf", "bsr", "loop", "loope", "loopne", "jecxz", "jcxz", "bound", "arpl", "_emit", "__emit", "fld", "fstp"};
        return place_in(kSums, name) >= 0 || place_in(kShifts, name) >= 0 || place_in(kUnary, name) >= 0 || place_in(kBits, name) >= 0 || place_in(kFloatSums, name) >= 0 || place_in(kOthers, name) >= 0 ||
               std::ranges::any_of(kPlain, [&](const Plain& p) { return p.name == name; }) || (name.starts_with('j') && condition(name.substr(1)) >= 0) ||
               (name.starts_with("set") && condition(name.substr(3)) >= 0);
    }

    static bool of_386(std::string_view name) {
        static constexpr std::array<std::string_view, 32> kNames{"cdq", "cwde", "pushfd", "popfd", "pushad", "popad", "iretd", "cpuid", "rdtsc", "invd", "wbinvd", "rdmsr", "wrmsr", "movsd", "cmpsd", "stosd",
                                                                 "lodsd", "scasd", "insd", "outsd", "movsx", "movzx", "lss", "lfs", "lgs", "bswap", "cmpxchg", "xadd", "shld", "shrd", "bsf", "bsr"};
        return place_in(kNames, name) >= 0 || place_in(kBits, name) >= 0 || name == "jecxz" || name == "invlpg" || name == "fsin" || name == "fcos" || name == "fsincos" || name == "fprem1" ||
               name.starts_with("fucom") || (name.starts_with("set") && condition(name.substr(3)) >= 0);
    }
    // An emulator may do it: it begins with a wait, and the linker is told.
    void begin_floating(const std::vector<Operand>& o) {
        Patch p;
        p.at = now_->bytes.size();
        p.kind = Patch::Kind::Emulator;
        if (!o.empty() && o[0].is_memory && o[0].segment >= 0) p.plus = 8 + o[0].segment;
        now_->patches.push_back(p);
        byte(0x9B);
        has_waited_ = true;
    }
    void wait() {
        if (!std::exchange(has_waited_, false)) byte(0x9B);
    }

    // SI and DI go on.
    void moves_pointers(std::string_view name) {
        if (name.starts_with("movs") || name.starts_with("cmps")) writes_ |= 0xC0;
        else if (name.starts_with("stos") || name.starts_with("scas") || name.starts_with("ins")) writes_ |= 0x80;
        else if (name.starts_with("lods") || name.starts_with("outs")) writes_ |= 0x40;
    }
    bool of_strings(std::string_view name, const std::vector<Operand>& o) {
        const auto known = std::ranges::find(kStrings, name, &std::pair<std::string_view, int>::first);
        if (known == kStrings.end()) return false;
        const bool is_in = name == "ins", is_out = name == "outs", is_table = known->second == 0xD7, copies = name == "movs", compares = name == "cmps";
        if (is_16_ && (is_in || is_out)) needs(1, name);
        const std::size_t count = o.size();
        if (count > (is_in || is_out || copies || compares ? 2U : 1U) || (count == 1 && (is_out || compares))) throw wrong_count();
        const Operand *from = nullptr, *to = nullptr;       // what another segment may be said for, and what is in ES
        if (count != 0) {
            if (is_in || is_out) {
                const Operand* const port = is_out ? &o[0] : count == 2 ? &o[1] : nullptr;
                if (port != nullptr && !(port->is_register(2) && port->reg.number == 2)) throw improper();
                (is_in ? to : from) = is_in ? &o[0] : &o[1];
            } else if (copies || name == "stos" || name == "scas") {
                to = &o[0];
                if (count == 2) from = &o[1];
            } else {
                from = &o[0];
                if (count == 2) to = &o[1];
            }
        }
        const auto size_said = [&](const Operand* x) {
            if (x == nullptr) return 0;
            // (a register alone says a size, too)
            if (!x->is_memory && !(x->is_register() && count == 1 && !is_table)) throw improper();
            const int size = x->is_memory ? x->size : x->reg.size;
            if (!is_table && size != 0 && size != 1 && size != 2 && (size != 4 || is_16_)) throw conflict();
            return size;
        };
        // (the first operand's size, but with 16 bits the source's when a string is copied)
        const int of_from = size_said(from), of_to = size_said(to);
        const bool from_first = compares || (copies && is_16_);
        const int first = from_first ? of_from : of_to, second = from_first ? of_to : of_from, size = is_table ? 1 : first != 0 ? first : second;
        constexpr int kES = 0, kDS = 3;
        if (to != nullptr && to->segment > kES) throw improper();
        if (size == 2) prefixes(size);
        if (from != nullptr && from->segment != kDS) prefixes(0, from);
        moves_pointers(name);
        return byte(known->second + (size > 1 ? 1 : 0)), true;
    }

    bool general(const std::string& name, const std::vector<Operand>& o) {
        const std::size_t count = o.size();
        if (of_strings(name, o)) return true;
        if (count == 0) {
            if (name == "ret" || name == "retn") return byte(0xC3), true;
            if (name == "retf") return byte(0xCB), true;
            for (const Plain& p : kPlain)
                if (p.name == name) {
                    if (is_16_ && place_in(kOf186, name) >= 0) needs(name == "fsetpm" ? 2 : 1, name);
                    if (is_16_ && name == "fwait") {
                        Patch mark;
                        mark.at = now_->bytes.size();
                        mark.kind = Patch::Kind::Emulator;
                        mark.plus = 1;
                        now_->patches.push_back(mark);
                        byte(0x90);
                    }
                    // (what works on 16 bits has its prefix only among 32; a wait may be there already)
                    const bool has_first = is_16_ && (p.begins_with(0x66) || (p.count > 1 && p.begins_with(0x9B) && has_waited_));
                    now_->bytes.insert(now_->bytes.end(), p.bytes.begin() + (has_first ? 1 : 0), p.bytes.begin() + p.count);
                    moves_pointers(name);
                    if (name == "popa") writes_ = 0xFF;
                    return true;
                }
            return false;
        }
        if (jump(name, o)) return true;
        const Operand& a = o[0];
        if (count == 1) return one_operand(name, a);
        const Operand& b = o[1];
        if (count == 3) return three_operands(name, a, b, o[2]);
        if (name == "esc" && is_16_) {      // (an instruction of the 8087 by its number)
            if (!a.is_known() || a.number < 0 || a.number > 63 || !b.is_place()) throw improper();
            prefixes(0, &b);
            return encode({0xD8 + static_cast<int>(a.number >> 3)}, static_cast<int>(a.number & 7), b), true;
        }
        return count == 2 && two_operands(name, a, b);
    }

    static bool has_no_size(const Operand& o) { return o.is_memory && o.size == 0; }
    // The function itself, not what a word of its code leads to.
    static bool is_function(const Operand& o) { return as<FunctionDeclaration>(o.declaration) != nullptr && !o.size_is_said && o.base < 0 && o.index < 0 && o.segment < 0; }
    bool jump(const std::string& name, const std::vector<Operand>& o) {
        if (o.size() != 1) return false;
        const Operand& to = o[0];
        Bytes far_form, short_form;
        const bool is_call = name == "call";
        if (is_16_ && (is_call || name == "jmp") && (to.is_memory || is_function(to)) && jump_16(is_call, to)) return true;
        if (is_call || name == "jmp") {
            if (to.label == nullptr && !is_function(to)) {
                if (!to.is_place()) throw improper();
                const int size = has_no_size(to) ? word() : own_size(to);
                if (size == 1) throw conflict();
                prefixes(size, &to);
                encode({0xFF}, is_call ? 2 : 4, to);
                return true;
            }
            far_form = {static_cast<std::uint8_t>(is_call ? 0xE8 : 0xE9)};
            if (!is_call) short_form = {0xEB};
        } else if (const int c = name.starts_with('j') ? condition(name.substr(1)) : -1; c >= 0) {
            if (!is_16_) far_form = {0x0F, static_cast<std::uint8_t>(0x80 + c)};
            short_form = {static_cast<std::uint8_t>(0x70 + c)};
        } else {
            static constexpr std::array<std::pair<std::string_view, int>, 6> kNear{{{"loopne", 0xE0}, {"loopnz", 0xE0}, {"loope", 0xE1}, {"loopz", 0xE1}, {"loop", 0xE2}, {"jecxz", 0xE3}}};
            const auto known = std::ranges::find(kNear, name, &std::pair<std::string_view, int>::first);
            if (known == kNear.end() && name != "jcxz") return false;
            if (name == "jcxz" && !is_16_) short_form = {0x67, 0xE3};
            else short_form = {static_cast<std::uint8_t>(name == "jcxz" ? 0xE3 : known->second)};
        }
        if (to.label != nullptr && !to.is_memory) {
            now_->label = to.label;
            now_->far_form = far_form;
            now_->short_form = short_form;
            now_->plus = static_cast<std::int32_t>(to.number);
            now_->is_short = far_form.empty() || (to.is_short && !short_form.empty());
            return true;
        }
        if (!is_function(to) || far_form.empty()) throw improper();
        for (const std::uint8_t b : far_form) byte(b);
        Patch p;
        p.at = now_->bytes.size();
        p.kind = Patch::Kind::Relative;
        p.declaration = to.declaration;
        p.plus = static_cast<std::int32_t>(to.number);
        now_->patches.push_back(p);
        bytes(0, word());
        return true;
    }
    // By a far pointer, or to a far function.
    bool jump_16(bool is_call, const Operand& to) {
        if (!is_function(to)) {
            if (to.size != 4) return false;
            prefixes(0, &to);
            encode({0xFF}, is_call ? 3 : 5, to);
            return true;
        }
        const auto* f = static_cast<const FunctionDeclaration*>(to.declaration);
        if ((to.distance == Distance::Default ? unit_.target.of_code(f->function_type()->distance) : to.distance) != Distance::Far) return false;
        byte(is_call ? 0x9A : 0xEA);
        Patch p;
        p.at = now_->bytes.size();
        p.kind = Patch::Kind::FarPointer;
        p.declaration = f;
        p.plus = static_cast<std::int32_t>(to.number);
        now_->patches.push_back(p);
        bytes(0, 4);
        return true;
    }

    bool one_operand(const std::string& name, const Operand& a) {
        if (name == "_emit" || name == "__emit") {
            if (!a.is_known()) throw improper();
            return byte(static_cast<int>(a.number & 0xFF)), true;
        }
        if (name == "int") {
            if (!a.is_known()) throw improper();
            if (a.number == 3) return byte(0xCC), true;
            byte(0xCD);
            return byte(static_cast<int>(a.number & 0xFF)), true;
        }
        if (name == "ret" || name == "retn" || name == "retf") {
            byte(name == "retf" ? 0xCA : 0xC2);
            return immediate(a, 2), true;
        }
        if (name == "push" || name == "pop") return push_or_pop(name == "push", a), true;
        if (name == "inc" || name == "dec") {
            const int n = name == "dec" ? 1 : 0, size = own_size(a);
            prefixes(size, &a);
            if (a.is_register() && size != 1) return byte(0x40 + 8 * n + a.reg.number), true;
            if (!a.is_place()) throw improper();
            return encode({size == 1 ? 0xFE : 0xFF}, n, a), true;
        }
        if (const int n = place_in(kUnary, name); n >= 0) {
            if (!a.is_place()) throw improper();
            const int size = own_size(a);
            prefixes(size, &a);
            return encode({size == 1 ? 0xF6 : 0xF7}, n, a), true;
        }
        if (const int c = name.starts_with("set") ? condition(name.substr(3)) : -1; c >= 0) {
            if (!a.is_place() || (a.is_register() ? a.reg.size : a.size) > 1) throw conflict();
            prefixes(1, &a);
            return encode({0x0F, 0x90 + c}, 0, a), true;
        }
        if (name == "bswap") {
            if (!a.is_register(4)) throw improper();
            byte(0x0F);
            return byte(0xC8 + a.reg.number), true;
        }
        static constexpr std::array<std::string_view, 8> kSystem{"sgdt", "sidt", "lgdt", "lidt", "smsw", "", "lmsw", "invlpg"}, kTables{"sldt", "str", "lldt", "ltr", "verr", "verw", "", ""};
        for (const bool is_table : {false, true})
            if (const int n = place_in(is_table ? kTables : kSystem, name); n >= 0) {
                if (is_16_) needs(2, name);
                prefixes(0, &a);
                return encode({0x0F, is_table ? 0x00 : 0x01}, n, a), true;
            }
        return false;
    }
    void push_or_pop(bool pushes, const Operand& a) {
        if (a.reg.of == RegisterClass::Segment) {
            const int n = a.reg.number;
            if (!pushes && n == 1) throw improper();
            if (n >= 4) byte(0x0F);
            return byte((n >= 4 ? 0xA0 + 8 * (n - 4) : 8 * n + 6) + (pushes ? 0 : 1));
        }
        if (a.is_number()) {
            if (!pushes || (is_16_ && processor_ < 1)) throw improper();
            const bool is_small = fits_byte(a);
            byte(is_small ? 0x6A : 0x68);
            return immediate(a, is_small ? 1 : word());
        }
        const int size = has_no_size(a) ? pushes ? word() : 2 : own_size(a);
        if (size == 1 || !a.is_place()) throw conflict();
        prefixes(size, &a);
        if (a.is_register()) return byte((pushes ? 0x50 : 0x58) + a.reg.number);
        encode({pushes ? 0xFF : 0x8F}, pushes ? 6 : 0, a);
    }

    // `op`: with a byte; one more with 2 or 4. The other way round, 2 less.
    void register_and_place(int op, const Operand& a, const Operand& b) {
        const int size = size_of_both(a, b), wide = size == 1 ? 0 : 1;
        if (a.is_register() && b.is_place()) {
            prefixes(size, &b);
            return encode({op + 2 + wide}, a.reg.number, b);
        }
        if (!a.is_memory || !b.is_register()) throw improper();
        prefixes(size, &a);
        encode({op + wide}, b.reg.number, a);
    }

    bool two_operands(const std::string& name, const Operand& a, const Operand& b) {
        if (name == "mov") return move(a, b), true;
        if (const int n = place_in(kSums, name); n >= 0) {
            if (!b.is_number()) return register_and_place(8 * n, a, b), true;
            const int size = size_for(a, b);
            prefixes(size, &a);
            if (size != 1 && fits_byte(b) && !(size == 2 && a.is_accumulator())) {
                encode({0x83}, n, a);
                return immediate(b, 1), true;
            }
            if (a.is_accumulator()) byte(8 * n + (size == 1 ? 4 : 5));
            else encode({size == 1 ? 0x80 : 0x81}, n, a);
            return immediate(b, size), true;
        }
        if (const int n = place_in(kShifts, name); n >= 0) {
            const int size = own_size(a), wide = size == 1 ? 0 : 1, field = n == 6 ? 4 : n;
            prefixes(size, &a);
            if (b.is_register(1) && b.reg.number == 1) return encode({0xD2 + wide}, field, a), true;
            if (!b.is_known()) throw improper();
            if (is_16_ && b.number == 1) return encode({0xD0 + wide}, field, a), true;
            if (is_16_ && processor_ < 1) throw improper();
            encode({0xC0 + wide}, field, a);
            return byte(static_cast<int>(b.number & 0xFF)), true;
        }
        if (name == "test") {
            if (b.is_number()) {
                const int size = size_for(a, b), wide = size == 1 ? 0 : 1;
                prefixes(size, &a);
                if (a.is_accumulator()) byte(0xA8 + wide);
                else encode({0xF6 + wide}, 0, a);
                return immediate(b, size), true;
            }
            return exchanged(0x84, a, b), true;
        }
        if (name == "xchg") {
            const int size = size_of_both(a, b);
            if (size != 1 && a.is_register() && b.is_register() && (a.is_accumulator() || b.is_accumulator())) {
                prefixes(size);
                return byte(0x90 + (a.is_accumulator() ? b : a).reg.number), true;
            }
            return exchanged(0x86, a, b), true;
        }
        if (name == "lea" || name == "les" || name == "lds" || name == "lss" || name == "lfs" || name == "lgs") {
            if (!a.is_register() || !b.is_memory || a.reg.size == 1) throw improper();
            prefixes(a.reg.size, &b);
            if (name == "lea" || name == "les" || name == "lds") encode({name == "lea" ? 0x8D : name == "les" ? 0xC4 : 0xC5}, a.reg.number, b);
            else encode({0x0F, name == "lss" ? 0xB2 : name == "lfs" ? 0xB4 : 0xB5}, a.reg.number, b);
            return true;
        }
        if (name == "movsx" || name == "movzx") {
            const int from = b.is_register() ? b.reg.size : has_no_size(b) ? 1 : b.size;
            if (!a.is_register() || !b.is_place() || (from != 1 && from != 2) || a.reg.size <= from) throw conflict();
            prefixes(a.reg.size, &b);
            return encode({0x0F, (name == "movsx" ? 0xBE : 0xB6) + (from == 2 ? 1 : 0)}, a.reg.number, b), true;
        }
        if (name == "imul") {
            if (!b.is_number()) {
                if (is_16_) needs(3, name);
                return with_register(0xAF, a, b), true;
            }
            return three_operands(name, a, a, b);
        }
        if (name == "bsf" || name == "bsr") return with_register(name == "bsf" ? 0xBC : 0xBD, a, b), true;
        if (const int n = place_in(kBits, name); n >= 0) {
            const int size = b.is_register() ? size_of_both(a, b) : has_no_size(a) ? 2 : own_size(a);
            if (size == 1) throw conflict();
            prefixes(size, &a);
            if (b.is_register()) return encode({0x0F, 0xA3 + 8 * (n - 4)}, b.reg.number, a), true;
            encode({0x0F, 0xBA}, n, a);
            return immediate(b, 1), true;
        }
        if (name == "cmpxchg" || name == "xadd") {
            if (!b.is_register() || !a.is_place()) throw improper();
            const int size = size_of_both(a, b);
            prefixes(size, &a);
            return encode({0x0F, (name == "xadd" ? 0xC0 : 0xB0) + (size == 1 ? 0 : 1)}, b.reg.number, a), true;
        }
        if (name == "in" || name == "out") {
            const Operand &port = name == "in" ? b : a, &with = name == "in" ? a : b;
            if (!with.is_accumulator()) throw improper();
            const int op = (name == "in" ? 0xE4 : 0xE6) + (with.reg.size == 1 ? 0 : 1);
            prefixes(with.reg.size);
            if (port.is_register(2) && port.reg.number == 2) return byte(op + 8), true;
            if (!port.is_known()) throw improper();
            byte(op);
            return byte(static_cast<int>(port.number & 0xFF)), true;
        }
        if (name == "arpl") {
            if (is_16_) needs(2, name);
            if (!b.is_register(2) || !a.is_place()) throw improper();
            prefixes(0, &a);
            return encode({0x63}, b.reg.number, a), true;
        }
        if (name == "enter") {
            if (is_16_) needs(1, name);
            byte(0xC8);
            immediate(a, 2);
            return immediate(b, 1), true;
        }
        if (name == "bound") {
            if (is_16_) needs(1, name);
            if (!a.is_register() || !b.is_memory) throw improper();
            prefixes(a.reg.size, &b);
            return encode({0x62}, a.reg.number, b), true;
        }
        return false;
    }
    // test and xchg: either way round the same.
    void exchanged(int op, const Operand& a, const Operand& b) {
        const int size = size_of_both(a, b);
        const Operand &place = a.is_register() ? b : a, &with = a.is_register() ? a : b;
        if (!with.is_register() || !place.is_place()) throw improper();
        prefixes(size, &place);
        encode({op + (size == 1 ? 0 : 1)}, with.reg.number, place);
    }
    // 0F `op`
    void with_register(int op, const Operand& a, const Operand& b) {
        const int size = size_of_both(a, b);
        if (!a.is_register() || !b.is_place() || size == 1) throw improper();
        prefixes(size, &b);
        encode({0x0F, op}, a.reg.number, b);
    }

    void move(const Operand& a, const Operand& b) {
        using Class = RegisterClass;
        for (const Class c : {Class::Control, Class::Debug}) {
            const int op = c == Class::Control ? 0x20 : 0x21;
            if (a.reg.of == c && b.is_register(4)) return encode({0x0F, op + 2}, a.reg.number, b);
            if (b.reg.of == c && a.is_register(4)) return encode({0x0F, op}, b.reg.number, a);
        }
        if (a.reg.of == Class::Segment || b.reg.of == Class::Segment) {
            const bool loads = a.reg.of == Class::Segment;
            const Operand &place = loads ? b : a, &segment = loads ? a : b;
            if (!place.is_place() || place.reg.of == Class::Segment) throw improper();
            if (place.is_memory && place.size != 0 && place.size != 2) throw conflict();
            prefixes(place.is_register() ? place.reg.size : 2, &place);
            return encode({loads ? 0x8E : 0x8C}, segment.reg.number, place);
        }
        if (b.is_number()) {
            const int size = size_for(a, b), wide = size == 1 ? 0 : 1;
            prefixes(size, &a);
            if (a.is_register()) byte(0xB0 + 8 * wide + a.reg.number);
            else if (a.is_memory) encode({0xC6 + wide}, 0, a);
            else throw improper();
            return immediate(b, size);
        }
        const bool loads = a.is_accumulator() && is_direct(b);
        if (loads || (b.is_accumulator() && is_direct(a))) {
            const int size = size_of_both(a, b);
            const Operand& place = loads ? b : a;
            prefixes(size, &place);
            byte((loads ? 0xA0 : 0xA2) + (size == 1 ? 0 : 1));
            return address(place);
        }
        register_and_place(0x88, a, b);
    }

    bool three_operands(const std::string& name, const Operand& a, const Operand& b, const Operand& c) {
        if (name == "imul") {
            const int size = size_of_both(a, b);
            if (!a.is_register() || !b.is_place() || size == 1 || (is_16_ && processor_ < 1)) throw improper();
            const bool is_small = fits_byte(c);
            prefixes(size, &b);
            encode({is_small ? 0x6B : 0x69}, a.reg.number, b);
            return immediate(c, is_small ? 1 : size), true;
        }
        if (name == "shld" || name == "shrd") {
            const int size = size_of_both(a, b), op = name == "shld" ? 0xA4 : 0xAC;
            if (!b.is_register() || !a.is_place() || size == 1) throw improper();
            prefixes(size, &a);
            if (c.is_register(1) && c.reg.number == 1) return encode({0x0F, op + 1}, b.reg.number, a), true;
            encode({0x0F, op}, b.reg.number, a);
            return immediate(c, 1), true;
        }
        return false;
    }

    // ---- the 80x87
    void float_registers(int first, int second) {
        byte(first);
        byte(second);
    }
    bool floating(const std::string& name, const std::vector<Operand>& o) {
        const std::size_t count = o.size();
        const Operand* const a = count > 0 ? &o[0] : nullptr;
        if (count > 2) return false;
        // The four sums and the comparisons.
        for (const bool pops : {false, true}) {
            if (pops && (!name.ends_with('p') || name == "fcomp")) break;
            const int n = place_in(kFloatSums, pops ? std::string_view(name).substr(0, name.size() - 1) : std::string_view(name));
            if (n < 0) continue;
            const bool compares = n == 2 || n == 3;
            // (from ST(i) - ST to ST - ST(i): the two change places in the codes of ST(i))
            const int reversed = n >= 4 ? n ^ 1 : n;
            if (count == 0) {
                if (pops) throw wrong_count();
                if (compares) float_registers(0xD8, 0xC0 + 8 * n + 1);
                else float_registers(is_16_ ? 0xDC : 0xDE, 0xC0 + 8 * reversed + 1);   // (Visual C++ 1.52c takes nothing off the stack, 2.0 and 4.0 do)
                return true;
            }
            if (a->is_memory && count == 1 && !pops) {
                if (a->size != 0 && a->size != 4 && a->size != 8) throw conflict();
                prefixes(0, a);
                return encode({a->size == 4 ? 0xD8 : 0xDC}, n, *a), true;
            }
            const Operand* const last = &o.back();
            if ((pops && count != 2) || (compares && count == 2)) throw wrong_count();
            if (!a->is_float() || !last->is_float()) throw improper();
            if (pops) {
                if (last->reg.number != 0) throw improper();
                return float_registers(0xDE, 0xC0 + 8 * reversed + a->reg.number), true;
            }
            if (count == 1 && !compares) throw improper();
            if (count == 1 || a->reg.number == 0) return float_registers(0xD8, 0xC0 + 8 * n + last->reg.number), true;
            if (last->reg.number != 0) throw improper();
            return float_registers(0xDC, 0xC0 + 8 * reversed + a->reg.number), true;
        }
        static constexpr std::array<std::string_view, 8> kIntegerSums{"fiadd", "fimul", "ficom", "ficomp", "fisub", "fisubr", "fidiv", "fidivr"};
        if (const int n = place_in(kIntegerSums, name); n >= 0 && count == 1) {
            if (!a->is_memory || (a->size != 0 && a->size != 2 && a->size != 4)) throw conflict();
            prefixes(0, a);
            return encode({a->size == 4 ? 0xDA : 0xDE}, n, *a), true;
        }
        if (name == "fxch" || name == "fucom" || name == "fucomp") {
            const int n = count == 0 ? 1 : a->reg.number;
            if (count > 1) throw wrong_count();
            if (count == 1 && !a->is_float()) throw improper();
            float_registers(name == "fxch" ? 0xD9 : 0xDD, (name == "fxch" ? 0xC8 : name == "fucom" ? 0xE0 : 0xE8) + n);
            return true;
        }
        if (count != 1) return false;
        if (a->is_float()) {
            if (name == "fld") return float_registers(0xD9, 0xC0 + a->reg.number), true;
            if (name == "fst") return float_registers(0xDD, 0xD0 + a->reg.number), true;
            if (name == "fstp") return float_registers(0xDD, 0xD8 + a->reg.number), true;
            if (name == "ffree") return float_registers(0xDD, 0xC0 + a->reg.number), true;
            throw improper();
        }
        if ((name == "fstsw" || name == "fnstsw") && a->is_register(2) && a->reg.number == 0) {
            if (name == "fstsw") wait();
            return float_registers(0xDF, 0xE0), true;
        }
        struct WithMemory {
            std::string_view name;
            int size;                       // 0: any. The first of a name is the one when nothing says a size
            int op, field;
            bool waits;
        };
        static constexpr std::array<WithMemory, 27> kWithMemory{{
            {"fld", 4, 0xD9, 0, false}, {"fld", 8, 0xDD, 0, false}, {"fld", 10, 0xDB, 5, false}, {"fst", 8, 0xDD, 2, false}, {"fst", 4, 0xD9, 2, false},
            {"fstp", 4, 0xD9, 3, false}, {"fstp", 8, 0xDD, 3, false}, {"fstp", 10, 0xDB, 7, false}, {"fild", 2, 0xDF, 0, false}, {"fild", 4, 0xDB, 0, false}, {"fild", 8, 0xDF, 5, false},
            {"fist", 2, 0xDF, 2, false}, {"fist", 4, 0xDB, 2, false}, {"fistp", 2, 0xDF, 3, false}, {"fistp", 4, 0xDB, 3, false}, {"fistp", 8, 0xDF, 7, false},
            {"fbld", 0, 0xDF, 4, false}, {"fbstp", 0, 0xDF, 6, false}, {"fldcw", 0, 0xD9, 5, false}, {"fnstcw", 0, 0xD9, 7, false}, {"fstcw", 0, 0xD9, 7, true}, {"fnstsw", 0, 0xDD, 7, false},
            {"fstsw", 0, 0xDD, 7, true}, {"fldenv", 0, 0xD9, 4, false}, {"fnstenv", 0, 0xD9, 6, false}, {"fstenv", 0, 0xD9, 6, true}, {"frstor", 0, 0xDD, 4, false},
        }};
        if (name == "fsave" || name == "fnsave") {
            if (name == "fsave") wait();
            if (!a->is_memory) throw improper();
            prefixes(0, a);
            return encode({0xDD}, 6, *a), true;
        }
        bool is_known = false;
        for (const WithMemory& w : kWithMemory) {
            if (w.name != name) continue;
            is_known = true;
            if (!a->is_memory) throw improper();
            if (w.size != 0 && a->size != 0 && w.size != a->size) continue;
            if (is_16_ && a->size == 0 && name == "fst" && w.size != 4) continue;
            if (w.waits) wait();
            prefixes(0, a);
            return encode({w.op}, w.field, *a), true;
        }
        if (is_known) throw conflict();
        return false;
    }

    // ---- all together
    AssembledCode joined() {
        std::vector<std::size_t> starts(pieces_.size() + 1);
        const auto is_jump = [](const Piece& p) { return !p.is_label && p.label != nullptr; };
        const auto distance_size = static_cast<std::size_t>(word());
        const auto length = [&](const Piece& p) { return !is_jump(p) ? p.bytes.size() : p.is_short ? p.short_form.size() + 1 : p.far_form.size() + distance_size; };
        const auto place = [&](const LabelDeclaration* l) -> std::optional<std::size_t> {
            for (std::size_t i = 0; i < pieces_.size(); ++i)
                if (pieces_[i].is_label && pieces_[i].label == l) return starts[i];
            return std::nullopt;
        };
        const auto lay = [&] {
            for (std::size_t i = 0; i < pieces_.size(); ++i) starts[i + 1] = starts[i] + length(pieces_[i]);
        };
        const auto distance = [&](std::size_t i, std::size_t to) { return static_cast<std::int64_t>(to) + pieces_[i].plus - static_cast<std::int64_t>(starts[i + 1]); };
        const auto fits = [](std::int64_t d) { return d >= -128 && d <= 127; };
        // (all long at first: what fits then fits when others are short)
        lay();
        for (bool changed = short_jumps_; changed;) {
            changed = false;
            for (std::size_t i = 0; i < pieces_.size(); ++i) {
                Piece& p = pieces_[i];
                if (!is_jump(p) || p.is_short || p.short_form.empty()) continue;
                const auto to = place(p.label);
                if (!to || !fits(distance(i, *to))) continue;
                p.is_short = changed = true;
                lay();
            }
        }
        // (what the generator may make shorter moves what is behind it: then it works the distances out)
        const bool moves = !is_16_ && std::ranges::any_of(pieces_, [&](const Piece& p) {
            return std::ranges::any_of(p.patches, [](const Patch& x) { return x.modrm != 0; }) || (is_jump(p) && p.is_short && !p.far_form.empty() && !place(p.label));
        });
        AssembledCode out;
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            Piece& p = pieces_[i];
            if (p.is_label) {
                out.labels.push_back({out.bytes.size(), p.label});
                continue;
            }
            for (Patch x : p.patches) {
                x.at += out.bytes.size();
                out.patches.push_back(x);
            }
            out.bytes.insert(out.bytes.end(), p.bytes.begin(), p.bytes.end());
            if (!is_jump(p)) continue;
            const auto to = moves ? std::nullopt : place(p.label);
            const bool has_one_byte = p.is_short && (is_16_ || to || p.far_form.empty());
            const Bytes& form = has_one_byte ? p.short_form : p.far_form;
            out.bytes.insert(out.bytes.end(), form.begin(), form.end());
            if (to) {
                const std::int64_t d = distance(i, *to);
                if (p.is_short && !fits(d)) unit_.diagnostics.error(p.label->at, 2418, "'" + *p.label->name + "' : too far for a short jump");
                for (int k = 0; k < (p.is_short ? 1 : word()); ++k) out.bytes.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(d) >> 8 * k));
                continue;
            }
            Patch x;
            x.at = out.bytes.size();
            x.kind = Patch::Kind::Label;
            x.label = p.label;
            x.plus = p.plus;
            if (has_one_byte) x.size = 1;
            x.shortens = !has_one_byte && !p.short_form.empty() && (p.is_short || (short_jumps_ && place(p.label)));
            out.patches.push_back(x);
            out.bytes.insert(out.bytes.end(), has_one_byte ? 1 : distance_size, 0);
        }
        out.writes = writes_;
        return out;
    }

    Unit& unit_;
    const bool is_16_;
    const int processor_;                           // 0: 8086 ... 3: 80386
    const bool short_jumps_;
    bool has_waited_ = false;                       // this instruction's wait is there
    std::uint8_t writes_ = 0;
    std::vector<Piece> pieces_;
    Piece* now_ = nullptr;
};

}  // namespace

AssembledCode assemble(Unit& unit, const std::vector<const AssemblyLine*>& lines, bool short_jumps) { return Assembler(unit, short_jumps).run(lines); }

AssembledCode code_of_rules(Unit& unit, const CallRules& rules) {
    AssembledCode out;
    if (rules.lines.empty()) {
        // IN and OUT of DX (EC to EF, 66 for the word) change nothing but EAX. Other bytes are not looked into: the four that no convention keeps.
        const bool is_port = std::ranges::all_of(rules.bytes, [](std::uint8_t b) { return b == 0x66 || (b >= 0xEC && b <= 0xEF); });
        out.bytes = rules.bytes;
        out.writes = is_port ? 0x01 : 0x0F;
        return out;
    }
    std::vector<const AssemblyLine*> lines;
    for (const AssemblyLine& l : rules.lines) lines.push_back(&l);
    const Diagnostics::Silence silence(unit.diagnostics);
    out = assemble(unit, lines, true);
    if (silence.failed()) throw NotTaken("#pragma aux : its assembly is not understood");
    return out;
}

}  // namespace cb::build::front
