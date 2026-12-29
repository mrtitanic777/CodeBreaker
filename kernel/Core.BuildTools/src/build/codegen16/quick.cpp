#include "build/codegen16/quick.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <optional>
#include <stdexcept>
#include <utility>

#include "build/codegen16/long_routines.hpp"
#include "build/codegen16/lower.hpp"
#include "build/codegen16/quick_frame.hpp"
#include "build/codegen16/quick_order.hpp"
#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {

namespace {

constexpr int kNone = -1;
constexpr RegSet kIndexes = bit(SI) | bit(DI);

// Where a value is: a word or a byte in one register, 4 bytes in two. The numbers are those of what is held (Registers).
struct Value {
    int low = kNone, high = kNone;
};

// A place in memory (or a variable's register), and what is held for its address.
struct Place {
    Operand at;
    int base = kNone, segment = kNone;
    std::optional<Operand> segment_number;   // the segment, when it is one the linker knows: loaded when it is needed
};

// The right side of an instruction: a number, a place, or a value.
struct Right {
    std::optional<Operand> low, high;   // numbers
    std::optional<Place> place;
    Value value;
};

const Node& without_casts(const Node& e) {   // (those that change nothing)
    const Node* n = &e;
    while (n->op == Op::Cast && size_of(n->type) == size_of(n->a->type)) n = n->a;
    return *n;
}
// The number an expression is, whatever it is converted to.
std::optional<std::int32_t> constant_of(const Node& e) {
    if (e.op == Op::Constant) return e.value;
    const auto of = e.a && e.a->type != Type::Void ? constant_of(*e.a) : std::nullopt;
    if (!of || e.type == Type::Void) return std::nullopt;
    if ((e.op == Op::Add || e.op == Op::Mul || e.op == Op::Shl) && e.type != Type::Far) {
        const auto by = constant_of(*e.b);
        if (!by || (e.op == Op::Shl && (*by < 0 || *by >= 8 * size_of(e.type)))) return std::nullopt;
        const auto a = static_cast<std::uint32_t>(*of), b = static_cast<std::uint32_t>(*by);
        const auto made = static_cast<std::int32_t>(e.op == Op::Add ? a + b : e.op == Op::Mul ? a * b : a << b);
        return size_of(e.type) == 4 ? made : as_type(made, e.type);
    }
    if (e.op != Op::Cast) return std::nullopt;
    const std::int32_t value = e.a->type == Type::U16 ? *of & 0xFFFF : e.a->type == Type::U8 ? *of & 0xFF : *of;
    return size_of(e.type) == 4 ? value : as_type(value, e.type);
}
bool is_constant(const Node& e) { return constant_of(e).has_value(); }
std::int32_t number_of(const Node& e) { return constant_of(e).value_or(0); }

bool is_commutative(Op op) { return op == Op::Add || op == Op::Mul || op == Op::And || op == Op::Or || op == Op::Xor; }

Mop first_half(Op op) {
    switch (op) {
    case Op::Add: return Mop::Add;
    case Op::Sub: return Mop::Sub;
    case Op::And: return Mop::And;
    case Op::Or: return Mop::Or;
    default: return Mop::Xor;
    }
}
Mop second_half(Op op) { return op == Op::Add ? Mop::Adc : op == Op::Sub ? Mop::Sbb : first_half(op); }

// What a condition asks of a value: whether it is not 0.
Relation relation_when(Relation r, bool when) { return when ? r : opposite(r); }

class Quick {
public:
    explicit Quick(Function& f) : f_(f) {}

    MachineCode run() {
        ask_at_the_bottom(f_);
        choose_registers();
        end_ = new_label();
        for (std::size_t i = 0; i < f_.body.size(); ++i) {
            const std::size_t from = code_.size();
            step(i);
            const auto line = static_cast<std::uint16_t>(f_.body[i].line);
            for (std::size_t k = from; k < code_.size(); ++k) {
                code_[k].line = line;
                code_[k].block = static_cast<std::uint16_t>(f_.body[i].block);
            }
        }
        put_label(end_);
        return with_frame(f_, std::move(code_), in_register_);
    }

private:
    // --- instructions ---
    Ins& emit(Mop op, int size = 2, Operand a = {}, Operand b = {}, Operand c = {}) {
        Ins& ins = code_.emplace_back();
        ins.op = op;
        ins.size = size;
        ins.a = a;
        ins.b = b;
        ins.c = c;
        return ins;
    }
    int new_label() { return f_.labels++; }
    void put_label(int label) { emit(Mop::Label).label = label; }
    void jump(int label) {
        Ins& ins = emit(Mop::Jump);
        ins.label = label;
        ins.full = f_.processor < 3;
    }
    void jump_if(Condition c, int label) {
        Ins& ins = emit(Mop::JumpIf);
        ins.label = label;
        ins.condition = c;
        ins.full = f_.processor < 3;
    }
    static Operand byte_or_word(Reg r, int size) { return in(r, size == 1 ? Operand::Part::Low : Operand::Part::Word); }
    static Operand upper(Operand o) {   // the second word of 4 bytes in memory
        o.value += 2;
        return o;
    }

    // --- registers ---
    struct Held {
        Reg reg = kNoReg;       // kNoReg: it waits in the frame
        Operand place;          // ... there
        int other = kNone;      // the other half of 4 bytes, which goes there with it
        bool is_high = false;
    };

    int new_place(int size) {
        Local l;
        l.size = size;
        l.type = Type::Void;
        l.has_place = true;
        l.block = -1;
        f_.locals.push_back(l);
        in_register_.push_back(kNoReg);
        return static_cast<int>(f_.locals.size()) - 1;
    }
    static Operand frame(int local, std::int32_t at = 0) {
        Operand o;
        o.kind = Operand::Kind::Memory;
        o.base = BP;
        o.local = local;
        o.value = at;
        return o;
    }
    Held& held(int id) {
        if (id == kNone) throw std::logic_error("a value that is in no register");
        return held_[static_cast<std::size_t>(id)];
    }
    // (each time into new words)
    void put_away(Reg r) {
        const int id = holder_[r];
        if (id == kNone) return;
        const int other = held(id).other;
        const Reg with = other != kNone && held(other).other == id ? held(other).reg : kNoReg;
        const auto put = [&](int which, const Operand& to) {
            Held& h = held(which);
            emit(Mop::Mov, 2, to, in(h.reg));
            holder_[h.reg] = kNone;
            h.reg = kNoReg;
            h.place = to;
        };
        if (with == kNoReg || (locked_ & bit(with)) != 0) {
            put(id, frame(new_place(2)));
            return;
        }
        const int place = new_place(4), low = held(id).is_high ? other : id;
        put(low, frame(place));
        put(low == id ? other : id, frame(place, 2));
    }
    Value linked(const Value& v) {
        if (v.low != kNone && v.high != kNone) {
            held(v.low).other = v.high;
            held(v.high).other = v.low;
            held(v.high).is_high = true;
        }
        return v;
    }
    void put_away_all(RegSet set) {
        for (Reg r = AX; r <= DS; ++r)
            if ((set & bit(r)) != 0) put_away(r);
    }
    // A register of these that may be written; what is held in it is put into the frame when none is free.
    Reg take(RegSet allowed) {
        static constexpr std::array kOrder{AX, CX, DX, BX, SI, DI, ES};
        const RegSet usable = static_cast<RegSet>(allowed & ~locked_ & ~fixed_);
        for (const Reg r : kOrder)
            if ((usable & bit(r)) != 0 && holder_[r] == kNone) return r;
        for (const Reg r : kOrder)
            if ((usable & bit(r)) != 0) {
                put_away(r);
                return r;
            }
        throw std::logic_error("no register is left");
    }
    int bind(Reg r) {
        held_.push_back({r, {}});
        holder_[r] = static_cast<int>(held_.size()) - 1;
        return holder_[r];
    }
    int hold(RegSet allowed) { return bind(take(allowed)); }
    bool has_free(RegSet set) const {
        for (Reg r = AX; r <= ES; ++r)
            if ((set & ~locked_ & ~fixed_ & bit(r)) != 0 && holder_[r] == kNone) return true;
        return false;
    }
    // One of these when one is free, else any other for words that is; what is loaded goes there and is moved when it has to be.
    int hold_loaded(RegSet wanted, int size) {
        return hold(!has_free(wanted) && has_free(kBytes) ? kBytes : size == 1 ? static_cast<RegSet>(wanted & kBytes) : wanted);
    }
    void release(int id) {
        if (id == kNone) return;
        if (const Reg r = held(id).reg; r != kNoReg) holder_[r] = kNone;
        held(id).reg = kNoReg;
    }
    void release(const Value& v) {
        release(v.low);
        release(v.high);
    }
    // What is held, in a register of these, which no other gets before done().
    Reg get(int id, RegSet allowed = kWords) {
        const Reg now = held(id).reg;
        if (now != kNoReg && (allowed & bit(now)) != 0) {
            locked_ |= bit(now);
            return now;
        }
        const Reg r = take(allowed);
        emit(Mop::Mov, 2, in(r), now != kNoReg ? in(now) : held(id).place);
        if (now != kNoReg) holder_[now] = kNone;
        held(id).reg = r;
        holder_[r] = id;
        locked_ |= bit(r);
        return r;
    }
    void done() { locked_ = 0; }
    void make_room(Reg r) {
        if (holder_[r] != kNone) put_away(r);
    }

    // Variables of the register class that hold a word and whose address is not used get SI, then DI: parameters first.
    void choose_registers() {
        in_register_.assign(f_.locals.size(), kNoReg);
        std::vector<bool> may(f_.locals.size(), false);
        for (std::size_t i = 0; i < may.size(); ++i) may[i] = f_.locals[i].wants_register && f_.locals[i].size == 2 && !f_.locals[i].is_record && !f_.locals[i].is_volatile;
        const auto walk = [&](const auto& self, const Node& e) -> void {
            if (e.op == Op::LocalAddress) may[static_cast<std::size_t>(e.local)] = false;
            const bool reached = (e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update) && e.a->op == Op::LocalAddress && e.a->value == 0 && size_of(e.type) == 2;
            for (const Node* k : {e.a, e.b, e.c})
                if (k && !(reached && k == e.a)) self(self, *k);
            for (const Node* k : e.arguments) self(self, *k);
        };
        for (const Step& s : f_.body)
            if (s.value) walk(walk, *s.value);
        std::vector<std::size_t> order;
        for (std::size_t i = 0; i < may.size(); ++i)
            if (may[i]) order.push_back(i);
        std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) {
            const Local &x = f_.locals[a], &y = f_.locals[b];
            return x.parameter != y.parameter ? x.parameter : x.declared < y.declared;
        });
        for (std::size_t n = 0; n < order.size() && n < 2; ++n) {
            const Reg r = n == 0 ? SI : DI;
            in_register_[order[n]] = r;
            fixed_ |= bit(r);
        }
    }

    // --- places ---
    static bool starts_in_frame(const Node& e) {
        const Node& n = without_casts(e);
        if (n.op == Op::Comma) return starts_in_frame(*n.b);
        return n.op == Op::LocalAddress || ((n.op == Op::Add || n.op == Op::Sub) && (starts_in_frame(*n.a) || starts_in_frame(*n.b)));
    }
    // An address without the numbers added to it, which go into `plus`.
    static const Node& without_numbers(const Node& e, std::int32_t& plus) {
        const Node* n = &without_casts(e);
        for (;;) {
            if ((n->op == Op::Add || n->op == Op::Sub) && is_constant(*n->b)) {
                plus += n->op == Op::Add ? number_of(*n->b) : -number_of(*n->b);
                n = &without_casts(*n->a);
            } else if (n->op == Op::Add && is_constant(*n->a) && size_of(n->b->type) == size_of(n->type)) {
                plus += number_of(*n->a);
                n = &without_casts(*n->b);
            } else if (n->op == Op::Cast && size_of(n->type) == 2 && n->a->op == Op::MakeFar && !has_effect(*n->a->a)) {
                n = &without_casts(*n->a->b);   // (the offset of what was made far)
            } else return *n;
        }
    }
    Reg register_of(const Node& e) const {   // of the variable that is read, or kNoReg
        const Node& n = without_casts(e);
        return n.op == Op::Load && n.a->op == Op::LocalAddress ? in_register_[static_cast<std::size_t>(n.a->local)] : kNoReg;
    }
    static Operand memory(std::int32_t value, SymbolId symbol = 0) {
        Operand o;
        o.kind = Operand::Kind::Memory;
        o.value = static_cast<std::int16_t>(value);
        o.symbol = symbol;
        if (symbol != 0) o.value = value;
        return o;
    }
    void add_to(int id, RegSet allowed, int other, bool subtract) {
        const Reg r = get(id, allowed);
        emit(subtract ? Mop::Sub : Mop::Add, 2, in(r), in(get(other)));
        done();
        release(other);
    }
    // An address in a register. A pointer that is only read comes after what is added to it, one that is worked out before that.
    static const Node& without_nothing(const Node& address) {   // (0 added to it)
        const Node* n = &without_casts(address);
        while (n->op == Op::Add && is_constant(*n->b) && number_of(*n->b) == 0) n = &without_casts(*n->a);
        return *n;
    }
    int address_in(const Node& address, RegSet where) {
        const Node& n = without_nothing(address);
        if ((n.op != Op::Add && n.op != Op::Sub) || known_word(n)) return word(n, where);
        const Node *a = &without_nothing(*n.a), *b = n.b;
        if (n.op == Op::Add && known_word(*b) && !is_constant(*b)) std::swap(a, b);
        const bool is_ready = known_word(*a) || is_plain(*a) || without_casts(*a).op == Op::LocalAddress;
        int by = is_ready ? word(*b, kWords) : kNone;
        const int base = is_ready ? word(*a, where) : address_in(*a, where);
        if (!is_ready) by = word(*b, kWords);
        add_to(base, where, by, n.op == Op::Sub);
        return base;
    }
    Value far_address(const Node& address, RegSet where) {
        const Node& n = without_nothing(address);
        if ((n.op != Op::Add && n.op != Op::Sub) || known_pair(n)) return pair(n, where);
        const Node& a = without_nothing(*n.a);
        const bool is_ready = known_pair(a) || is_plain(a);
        int by = is_ready ? word(*n.b, kWords) : kNone;
        const Value base = is_ready ? pair(a, where) : far_address(a, where);
        if (!is_ready) by = word(*n.b, kWords);
        add_to(base.low, where, by, n.op == Op::Sub);
        return base;
    }
    Place near_place(const Node& address, std::int32_t plus) {
        const Node& n = without_numbers(address, plus);
        Place p;
        if (n.op == Op::LocalAddress) {
            const Reg r = in_register_[static_cast<std::size_t>(n.local)];
            p.at = r != kNoReg ? in(r) : frame(n.local, n.value + plus);
            return p;
        }
        if (n.op == Op::GlobalAddress || n.op == Op::Constant) {
            p.at = n.op == Op::Constant ? memory(n.value + plus) : memory(n.value + plus, n.symbol);
            return p;
        }
        if (const Reg r = register_of(n); r != kNoReg) {
            p.at = memory(plus);
            p.at.base = r;
            return p;
        }
        if (n.op == Op::Add) {
            for (const auto& [one, other] : {std::pair{n.a, n.b}, std::pair{n.b, n.a}}) {
                std::int32_t of_one = 0;
                const Node& base = without_numbers(*one, of_one);
                if (base.op == Op::GlobalAddress && base.type != Type::Far) {
                    if (base.value + of_one == 0 && plus == 0) {
                        p.base = word(*other, is_multiplied(*other) ? kWords : bit(BX));
                        p.at = memory(0, base.symbol);
                        return p;
                    }
                    const int by = word(*other, kWords);   // (not a place that has the array's address in the instruction)
                    p.base = hold_number(address_of(base.symbol, base.value + of_one), bit(BX));
                    add_to(p.base, bit(BX), by, false);
                    p.at = memory(plus);
                    return p;
                }
                if (base.op == Op::LocalAddress) {
                    const int by = word(*other, kWords);
                    p.base = hold(bit(BX));
                    emit(Mop::Lea, 2, in(held(p.base).reg), frame(base.local, base.value + of_one));
                    add_to(p.base, bit(BX), by, false);
                    p.at = memory(plus);
                    if (f_.floating_stack) p.at.segment = SS;
                    return p;
                }
            }
        }
        p.base = address_in(n, bit(BX));
        p.at = memory(plus);
        if (f_.floating_stack && starts_in_frame(n)) p.at.segment = SS;
        return p;
    }
    static bool is_multiplied(const Node& e) {   // by a number that is no power of 2
        const Node& n = without_casts(e);
        return n.op == Op::Mul && !(is_constant(*n.b) && number_of(*n.b) > 0 && std::has_single_bit(static_cast<unsigned>(number_of(*n.b))));
    }
    int hold_number(const Operand& number, RegSet allowed) {
        const int id = hold(allowed);
        emit(Mop::Mov, 2, in(held(id).reg), number);
        return id;
    }
    Place far_place(const Node& address, std::int32_t plus) {
        const Node& n = without_numbers(address, plus);
        Place p;
        if (n.op == Op::GlobalAddress) {
            p.at = memory(n.value + plus, n.symbol);
            p.segment_number = segment_of(n.symbol);
            return p;
        }
        if (n.op == Op::Constant) {
            p.at = memory(n.value + plus);
            p.segment_number = immediate(n.value >> 16);
            return p;
        }
        if (n.op == Op::MakeFar) {
            const Node& segment = without_casts(*n.a);
            p = near_place(*n.b, plus);
            if (segment.op == Op::SegmentRegister) p.at.segment = static_cast<Reg>(segment.value);
            else p.segment = word(segment, kWords);
            return p;
        }
        if (n.op == Op::Add || n.op == Op::Sub) {
            std::int32_t of_base = 0;
            const Node& base = without_numbers(*n.a, of_base);
            if (base.op == Op::GlobalAddress && n.op == Op::Add && base.value + of_base == 0 && plus == 0) {
                p.base = word(*n.b, bit(BX));
                p.segment_number = segment_of(base.symbol);
                p.at = memory(base.value + of_base + plus, base.symbol);
                return p;
            }
            const Value far = far_address(n, bit(BX));
            p.at = memory(plus);
            p.base = far.low;
            p.segment = far.high;
            get(p.segment, bit(ES));
            done();
            return p;
        }
        if (n.op == Op::Load) {
            Place from = place(*n.a);
            const Operand at = ready(from);
            drop(from);
            const Reg base = take(bit(BX));
            const Reg segment = take(bit(ES));
            emit(Mop::Les, 2, in(base), at);
            p.base = bind(base);
            p.segment = bind(segment);
        } else {
            const Value far = pair(n, bit(BX));
            p.base = far.low;
            p.segment = far.high;
        }
        p.at = memory(plus);
        return p;
    }
    Place place(const Node& address) { return size_of(address.type) == 4 ? far_place(address, 0) : near_place(address, 0); }
    // The place as an instruction has it, its registers loaded and kept until done().
    Operand ready(const Place& p) {
        Operand o = p.at;
        if (p.base != kNone) o.base = get(p.base, bit(BX) | kIndexes);
        if (p.segment != kNone) o.segment = get(p.segment, bit(ES));
        if (p.segment_number) {
            const Reg through = take(kBytes), segment = take(bit(ES));
            emit(Mop::Mov, 2, in(through), *p.segment_number);
            emit(Mop::Mov, 2, in(segment), in(through));
            locked_ |= bit(segment);
            o.segment = segment;
        }
        return o;
    }
    void drop(const Place& p) {   // (what ready() gave is good for the next instruction)
        release(p.base);
        release(p.segment);
        done();
    }

    // --- operands ---
    // A number, or an address the linker knows.
    static std::optional<Operand> known_word(const Node& e) {
        if (const auto number = constant_of(e)) return immediate(e.type == Type::U8 ? *number & 0xFF : static_cast<std::int16_t>(*number));
        const Node* n = &without_casts(e);
        if (n->op == Op::Cast && size_of(n->type) == 2 && size_of(n->a->type) == 4) n = &without_casts(*n->a);   // (the low half)
        switch (n->op) {
        case Op::GlobalAddress: case Op::CodeAddress: return address_of(n->symbol, n->value);
        case Op::SegmentOf: return segment_of(n->symbol);
        case Op::Add: case Op::Sub: {
            std::int32_t plus = 0;
            const Node& base = without_numbers(*n, plus);
            if (base.op != Op::GlobalAddress) return std::nullopt;
            return address_of(base.symbol, base.value + plus);
        }
        default: return std::nullopt;
        }
    }
    static std::optional<std::pair<Operand, Operand>> known_pair(const Node& e) {
        if (const auto number = constant_of(e)) return std::pair{immediate(static_cast<std::int16_t>(*number)), immediate(static_cast<std::int16_t>(*number >> 16))};
        const Node& n = without_casts(e);
        std::int32_t plus = 0;
        const Node& base = without_numbers(n, plus);
        if ((base.op == Op::GlobalAddress || base.op == Op::CodeAddress) && base.type == Type::Far) return std::pair{address_of(base.symbol, base.value + plus), segment_of(base.symbol)};
        return std::nullopt;
    }
    // Whether an instruction may have it for its right side as it stands: 2 or 4 bytes.
    static bool is_direct(const Node& e) {
        const Node& n = without_casts(e);
        return n.op == Op::Load || (size_of(n.type) == 4 ? known_pair(n).has_value() : known_word(n).has_value());
    }
    Right right_side(const Node& e) {
        Right r;
        const Node& n = without_casts(e);
        if (size_of(n.type) == 4) {
            if (const auto known = known_pair(n)) std::tie(r.low, r.high) = *known;
            else if (n.op == Op::Load) r.place = place(*n.a);
            else r.value = pair(n);
        } else if (const auto known = known_word(n)) r.low = known;
        else if (n.op == Op::Load && size_of(n.type) == 2) r.place = place(*n.a);
        else r.value.low = word(n, kWords);
        return r;
    }
    struct Halves {
        Operand low, high;
    };
    Halves ready(const Right& r, RegSet allowed = kWords) {
        if (r.low) return {*r.low, r.high.value_or(Operand{})};
        if (r.place) {
            const Operand at = ready(*r.place);
            return {at, upper(at)};
        }
        const Operand low = in(get(r.value.low, allowed));
        return {low, r.value.high == kNone ? Operand{} : in(get(r.value.high, allowed))};
    }
    void drop(const Right& r) {
        if (r.place) drop(*r.place);
        release(r.value);
        done();
    }

    // --- values of a byte or a word ---
    // A byte as a word.
    int widened(const Node& e, RegSet wanted = kWords) {
        if (size_of(e.type) != 1) return word(e, wanted);
        if (const auto known = known_word(e)) return hold_number(*known, wanted);
        if (is_signed(e.type) && is_plain(e)) make_room(AX);
        return widened_from(word(e, bit(AX)), is_signed(e.type));
    }
    int widened_from(int id, bool with_sign) {
        const Reg r = get(id, with_sign ? bit(AX) : kBytes);
        if (with_sign) emit(Mop::Cbw);
        else emit(Mop::And, 2, in(r), immediate(0xFF));
        done();
        return id;
    }
    // A byte (what is above it in the register means nothing) or a word. `wanted`: where it goes when that is free.
    int word(const Node& e, RegSet wanted) {
        const int size = size_of(e.type);
        if (size == 1 && (wanted & kBytes) != 0) wanted &= kBytes;
        if (size == 1 && (wanted & kBytes) == 0) wanted = kBytes;
        if (size != 0 && size <= 2)
            if (const auto known = known_word(e)) {
                const int id = hold(wanted);
                emit(Mop::Mov, size, byte_or_word(held(id).reg, size), *known);
                return id;
            }
        switch (e.op) {
        case Op::LocalAddress: {
            const int id = hold(wanted);
            emit(Mop::Lea, 2, in(held(id).reg), frame(e.local, e.value));
            return id;
        }
        case Op::SegmentRegister: {
            const int id = hold(wanted);
            emit(Mop::Mov, 2, in(held(id).reg), in(static_cast<Reg>(e.value)));
            return id;
        }
        case Op::Load: {
            const Place p = place(*e.a);
            const Operand at = ready(p);
            drop(p);
            const int id = hold_loaded(wanted, size);
            emit(Mop::Mov, size, byte_or_word(held(id).reg, size), at);
            return id;
        }
        case Op::FloatStatus: return float_status(e);
        case Op::Assign: return assign(e, true).low;
        case Op::Update: return update(e, true, wanted).low;
        case Op::Call: return call(e, true).low;
        case Op::Comma: discard(*e.a); return word(*e.b, wanted);
        case Op::Choose: return choose(e).low;
        case Op::Cast: {
            const int from = size_of(e.a->type);
            if (from == 4) {
                const Value v = pair(*e.a);
                release(v.high);
                return v.low;
            }
            return from == 1 && size == 2 ? widened(*e.a, wanted) : word(*e.a, wanted);
        }
        case Op::Negate: case Op::Complement: {
            const int id = word(*e.a, wanted);
            if (!is_direct(*e.a)) get(id, wanted);
            emit(e.op == Op::Negate ? Mop::Neg : Mop::Not, 2, in(get(id)));
            done();
            return id;
        }
        case Op::Not: case Op::Compare: case Op::AndAnd: case Op::OrOr: return truth(e);
        case Op::Add: case Op::Sub: case Op::And: case Op::Or: case Op::Xor: return sum(e, wanted);
        case Op::Mul: case Op::Div: case Op::Mod: return product(e, wanted);
        case Op::Shl: case Op::Shr: return shifted(e, wanted);
        default: throw std::logic_error("no word of this operator");
        }
    }
    int sum(const Node& e, RegSet wanted) {
        const Mop op = first_half(e.op);
        const Node *a = e.a, *b = e.b;
        if (size_of(e.type) == 1) {   // (as words: what is above the byte means nothing)
            const int right = word(*b, kBytes), left = word(*a, kBytes);
            const Reg r = get(left, kBytes);
            emit(op, 2, in(r), in(get(right)));
            done();
            release(right);
            return left;
        }
        if (is_commutative(e.op) && !is_direct(*b) && is_direct(*a) && (is_constant(*a) || !known_word(*a))) std::swap(a, b);
        if (is_direct(*b)) {
            const int left = word(*a, wanted);
            if (!is_direct(*a)) get(left, wanted);
            if (e.op == Op::Sub && is_constant(*b)) {
                emit(Mop::Add, 2, in(get(left)), immediate(static_cast<std::int16_t>(-number_of(*b))));
                done();
                return left;
            }
            const Right right = right_side(*b);
            const Operand from = ready(right).low;
            emit(op, 2, in(get(left)), from);
            drop(right);
            return left;
        }
        const int right = word(*b, kWords), left = known_word(*a) ? hold_number(*known_word(*a), kBytes) : word(*a, wanted);
        if (!is_direct(*a)) get(left, wanted);   // (there first; what is only loaded is moved when the sum is made)
        emit(op, 2, in(get(left)), in(get(right)));
        done();
        release(right);
        return left;
    }
    // The left side in AX, multiplied by the right one or divided by it: what is asked for of the result.
    int multiplied(Op op, bool with_sign, int left, const Right& right) {
        const Operand by = ready(right, op == Op::Mul ? kWords & ~bit(AX) : bit(CX) | bit(BX) | kIndexes).low;
        get(left, bit(AX));
        const bool is_there = by.is_register() && by.reg == DX;   // (the right side is not needed afterwards)
        if (!is_there) take(bit(DX));
        if (op == Op::Mul) emit(Mop::Imul, 2, by);
        else {
            if (with_sign) emit(Mop::Cwd);
            else emit(Mop::Sub, 2, in(DX), in(DX));
            emit(with_sign ? Mop::Idiv : Mop::Div, 2, by);
        }
        drop(right);
        if (op != Op::Mod) return left;
        release(left);
        return bind(DX);
    }
    int product(const Node& e, RegSet wanted) {
        const Node *a = e.a, *b = e.b;
        const bool of_bytes = size_of(e.type) == 1;
        const bool with_sign = of_bytes || is_signed(e.type);
        if (e.op == Op::Mul) {
            if (is_constant(*a) && !is_constant(*b)) std::swap(a, b);
            if (is_constant(*b)) {
                const auto by = static_cast<std::int16_t>(number_of(*b));
                if ((by > 0 && std::has_single_bit(static_cast<unsigned>(by))) || (f_.processor >= 1 && (of_bytes || is_signed(without_casts(*a).type) || !is_direct(*a)))) return multiplied_by(*a, by, wanted);
                if (!of_bytes && is_direct(*a)) std::swap(a, b);
            } else if (is_direct(*a) && !is_direct(*b)) std::swap(a, b);
            else if (!with_sign && is_direct(*a) && !is_plain(*a) && is_plain(*b)) std::swap(a, b);
        }
        // (what the instruction wants in a register comes first when the left side is a variable)
        const bool in_register = known_word(*b) || (e.op != Op::Mul && !with_sign && is_direct(*b));
        Right right;
        const bool ready_first = is_constant(*a) && is_direct(*b) && !is_plain(*b);
        if (ready_first) right = right_side(*b);
        const auto load = [&] { right.value.low = widened(*b, bit(CX)); };
        if (in_register && is_plain(*a)) load();
        if (is_direct(*a)) make_room(AX);
        const int left = widened(*a, bit(AX));
        get(left, bit(AX));
        done();
        if (right.value.low != kNone || ready_first) {}
        else if (in_register) load();
        else if (of_bytes || !is_direct(*b)) right.value.low = widened(*b, kWords & ~bit(AX));
        else right = right_side(*b);
        return multiplied(e.op, with_sign, left, right);
    }
    int multiplied_by(const Node& e, std::int16_t by, RegSet wanted) {
        constexpr int kMostShifts = 4;   // (up to here 1 at a time)
        if (by > 0 && std::has_single_bit(static_cast<unsigned>(by))) {
            const int id = widened(e, place_to_shift(wanted));
            shift_by(id, Mop::Shl, std::countr_zero(static_cast<unsigned>(by)), kMostShifts);
            return id;
        }
        if (size_of(e.type) == 2 && is_direct(e) && !known_word(e)) {
            const Right from = right_side(e);
            const Operand at = ready(from).low;
            drop(from);
            const int id = hold(bit(AX));
            emit(Mop::ImulBy, 2, in(held(id).reg), at, immediate(by));
            return id;
        }
        const int id = widened(e, wanted);
        const Reg r = get(id);
        emit(Mop::ImulBy, 2, in(r), in(r), immediate(by));
        done();
        return id;
    }
    // By a number: 1 at a time up to `most`.
    void shift_by(int id, Mop op, int count, int most) {
        if (count == 0) return;
        const Operand r = in(get(id, kWords & ~bit(CX)));
        if (count <= most) {
            for (int i = 0; i < count; ++i) emit(op, 2, r, immediate(1));
        } else if (f_.processor >= 1) emit(op, 2, r, immediate(count));
        else {
            take(bit(CX));
            emit(Mop::Mov, 1, in(CX, Operand::Part::Low), immediate(count));
            emit(op, 2, r, in(CX, Operand::Part::Low));
        }
        done();
    }
    static constexpr RegSet kNotCount = kWords & ~bit(CX);
    // Where a value goes to be shifted: free now.
    RegSet place_to_shift(RegSet wanted) {
        const auto where = static_cast<RegSet>((wanted & kNotCount) != 0 ? wanted & kNotCount : kNotCount);
        if (!has_free(where)) take(where);
        return where;
    }
    int shifted(const Node& e, RegSet wanted) {
        constexpr int kMostShifts = 4;
        const Mop op = e.op == Op::Shl ? Mop::Shl : is_signed(e.type) ? Mop::Sar : Mop::Shr;
        const bool count_first = !is_constant(*e.b) && is_direct(*e.b) && is_direct(*e.a);
        int count = count_first ? count_of(*e.b) : kNone;
        const RegSet where = place_to_shift(wanted);
        const int left = e.op == Op::Shl ? word(*e.a, where) : widened(*e.a, where);
        if (is_constant(*e.b)) {
            shift_by(left, op, number_of(*e.b) & 31, kMostShifts);
            return left;
        }
        if (!count_first) count = count_of(*e.b);
        get(count, bit(CX));
        emit(op, 2, in(get(left, kNotCount)), in(CX, Operand::Part::Low));
        done();
        release(count);
        return left;
    }
    int count_of(const Node& e) {   // (its low byte is what counts)
        if (size_of(e.type) != 4) return word(e, bit(CX));
        const Value v = pair(e);
        release(v.high);
        return v.low;
    }

    // --- values of 4 bytes ---
    static constexpr RegSet kLowHalves = bit(AX) | bit(CX), kHighHalves = bit(DX) | bit(BX);

    static constexpr RegSet high_for(RegSet low) {
        if ((low & kIndexes) != 0 && (low & bit(AX)) == 0) return bit(CX) | bit(DX) | bit(BX);
        return low == bit(BX) ? bit(CX) | bit(DX) | bit(AX) : kHighHalves;
    }
    // A word made 4 bytes.
    Value lengthened(int id, bool with_sign) {
        if (with_sign) {
            get(id, bit(AX));
            const Reg high = take(bit(DX));
            emit(Mop::Cwd);
            done();
            return {id, bind(high)};
        }
        get(id);
        const Reg high = take(kHighHalves);
        emit(Mop::Mov, 2, in(high), immediate(0));
        done();
        return {id, bind(high)};
    }
    Value pair(const Node& e, RegSet low = kLowHalves) { return linked(pair_of(e, low)); }
    Value pair_of(const Node& e, RegSet low) {
        if (size_of(e.type) != 4) throw std::logic_error("no value of 4 bytes");
        if (const auto known = known_pair(e)) {
            const int a = hold_number(known->first, low), b = hold_number(known->second, high_for(low));
            return {a, b};
        }
        switch (e.op) {
        case Op::Load: {
            const Place p = place(*e.a);
            const Operand at = ready(p);
            const Reg a = take(low == bit(BX) && p.base != kNone ? kLowHalves : low);
            locked_ |= bit(a);
            const Reg b = take(high_for(low));
            emit(Mop::Mov, 2, in(a), at);
            emit(Mop::Mov, 2, in(b), upper(at));
            drop(p);
            const int first = bind(a);
            return {first, bind(b)};
        }
        case Op::Assign: return assign(e, true);
        case Op::Update: return update(e, true, low == bit(BX) ? low : kBytes);
        case Op::Call: return call(e, true);
        case Op::Comma: discard(*e.a); return pair(*e.b, low);
        case Op::Choose: return choose(e);
        case Op::Cast:
            if (size_of(e.a->type) == 4) return pair(*e.a, low);
            return lengthened(widened(*e.a), is_signed(e.a->type));
        case Op::MakeFar: {
            const int offset = word(*e.b, low), segment = word(*e.a, high_for(low));
            return {offset, segment};
        }
        case Op::Negate: {
            const Value v = pair(*e.a);
            const Reg a = get(v.low), b = get(v.high);
            emit(Mop::Neg, 2, in(a));
            emit(Mop::Adc, 2, in(b), immediate(0));
            emit(Mop::Neg, 2, in(b));
            done();
            return v;
        }
        case Op::Complement: {
            const Value v = pair(*e.a);
            emit(Mop::Not, 2, in(get(v.low)));
            emit(Mop::Not, 2, in(get(v.high)));
            done();
            return v;
        }
        case Op::Add: case Op::Sub: case Op::And: case Op::Or: case Op::Xor: return sum_of_longs(e, low);
        case Op::Mul: case Op::Div: case Op::Mod: return product_of_longs(e);
        case Op::Shl: case Op::Shr: {
            const bool count_first = is_direct(*e.b) && is_plain(*e.a);
            int count = count_first ? count_of(*e.b) : kNone;
            const Value v = pair(*e.a);
            if (!count_first) count = count_of(*e.b);
            return shifted_long(e.op, is_signed(e.type), v, count);
        }
        default: throw std::logic_error("no 4 bytes of this operator");
        }
    }
    Value sum_of_longs(const Node& e, RegSet wanted) {
        const Node *a = e.a, *b = e.b;
        if (e.type == Type::Far) {   // (only the offset changes)
            if (is_constant(*b) && number_of(*b) == 0) return pair(*a, wanted);
            const bool direct = is_direct(*b);
            Right right;
            if (!direct) right.value.low = word(*b, kWords);
            const Value left = pair(*a);
            if (direct) right = right_side(*b);
            const Operand by = ready(right).low;
            emit(first_half(e.op), 2, in(get(left.low)), by);
            drop(right);
            return left;
        }
        if (is_commutative(e.op) && !is_direct(*b) && is_direct(*a)) std::swap(a, b);
        const bool direct = is_direct(*b);
        Right right;
        if (!direct) right.value = pair(*b);
        const Value left = pair(*a);
        if (direct) right = right_side(*b);
        if (wanted == bit(AX) && !direct) {   // (there first, to be given back)
            get(left.low, bit(AX));
            get(left.high, bit(DX));
        }
        const Halves by = ready(right, kBytes);
        const Reg low = get(left.low), high = get(left.high);
        emit(first_half(e.op), 2, in(low), by.low);
        emit(second_half(e.op), 2, in(high), by.high);
        drop(right);
        return left;
    }
    void push_pair(const Value& v) {
        const Reg low = get(v.low), high = get(v.high);
        emit(Mop::Push, 2, in(high));
        emit(Mop::Push, 2, in(low));
        done();
        release(v);
    }
    Value library(LongOperator op) {
        put_away_all(kLostInCall);
        Ins& ins = emit(Mop::Call);
        ins.symbol = kFirstLongRoutine + long_routine(f_.far_routines, LongForm::Values, op);
        ins.far_call = f_.far_routines;
        const int low = bind(AX);
        return {low, bind(DX)};
    }
    static LongOperator routine_for(Op op, bool with_sign) {
        switch (op) {
        case Op::Mul: return LongOperator::Mul;
        case Op::Div: return with_sign ? LongOperator::Div : LongOperator::UnsignedDiv;
        case Op::Mod: return with_sign ? LongOperator::Rem : LongOperator::UnsignedRem;
        case Op::Shl: return LongOperator::Shl;
        default: return with_sign ? LongOperator::Shr : LongOperator::UnsignedShr;
        }
    }
    Value shifted_long(Op op, bool with_sign, const Value& v, int count) {
        get(count, bit(CX));
        get(v.low, bit(AX));
        get(v.high, bit(DX));
        done();
        release(count);
        release(v);
        return library(routine_for(op, with_sign));
    }
    Value product_of_longs(const Node& e) {
        const Node *a = e.a, *b = e.b;
        if (e.op == Op::Mul && is_constant(*a)) std::swap(a, b);
        if (e.op == Op::Mul && is_constant(*b))
            if (const auto by = static_cast<std::uint32_t>(number_of(*b)); std::has_single_bit(by)) {
                const bool count_first = is_direct(*a);
                int count = count_first ? hold_number(immediate(std::countr_zero(by)), bit(CX)) : kNone;
                const Value v = pair(*a);
                if (!count_first) count = hold_number(immediate(std::countr_zero(by)), bit(CX));
                return shifted_long(Op::Shl, false, v, count);
            }
        put_away_all(kLostInCall);
        if (e.in_place && is_constant(*b)) push_pair(pair(*b));   // (`a *= 5`, unlike `a * 5`)
        else push(*b);
        push(*a);
        return library(routine_for(e.op, is_signed(e.type)));
    }

    // --- conditions ---
    // A jump when the value is not 0 (`when`), or when it is 0. Nothing is held.
    void branch(const Node& e, int label, bool when) {
        if (const auto number = constant_of(e)) {
            if ((*number != 0) == when) jump(label);
            return;
        }
        switch (e.op) {
        case Op::Not: branch(*e.a, label, !when); return;
        case Op::Comma:
            discard(*e.a);
            branch(*e.b, label, when);
            return;
        case Op::AndAnd: case Op::OrOr: {
            const bool ends = e.op == Op::OrOr;   // what one side alone settles
            if (when == ends) {
                branch(*e.a, label, when);
                branch(*e.b, label, when);
            } else {
                const int past = new_label();
                branch(*e.a, past, ends);
                branch(*e.b, label, when);
                put_label(past);
            }
            return;
        }
        case Op::Cast:
            if (size_of(e.type) >= size_of(e.a->type) && e.a->type != Type::Void) {
                branch(*e.a, label, when);
                return;
            }
            break;
        case Op::Compare: compare(*e.a, *e.b, relation_when(e.relation, when), label); return;
        default: break;
        }
        compare(e, *f_.constant(e.type, 0), relation_when(Relation::NotEqual, when), label);
    }
    static bool is_truth(const Node& e) { return e.op == Op::Not || e.op == Op::Compare || e.op == Op::AndAnd || e.op == Op::OrOr; }
    void compare(const Node& a, const Node& b, Relation relation, int label) {
        if ((relation == Relation::Equal || relation == Relation::NotEqual) && is_constant(b) && number_of(b) == 0 && is_truth(without_casts(a))) {
            branch(without_casts(a), label, relation == Relation::NotEqual);
            return;
        }
        if (size_of(a.type) == 4) {
            compare_longs(a, b, relation, label);
            return;
        }
        const bool with_sign = size_of(a.type) == 1 || is_signed(a.type);
        const Node* left = &a;
        const Node* right = &b;
        if (size_of(a.type) == 2 && is_constant(a) && !is_constant(b) && !is_direct(b)) {
            std::swap(left, right);
            relation = swapped(relation);
        }
        const auto number = known_word(*right);
        const Node& plain = without_casts(*left);
        const bool in_place = plain.op == Op::Load && size_of(plain.type) == 2;
        if (in_place && (number || !is_direct(*right) || size_of(right->type) == 2)) {   // compared where it is
            const Reg variable = register_of(*right);
            const int by = number || variable != kNoReg ? kNone : word(*right, kWords);
            const Place p = place(*plain.a);
            const Operand at = ready(p);
            emit(Mop::Cmp, 2, at, number ? *number : in(variable != kNoReg ? variable : get(by)));
            drop(p);
            release(by);
        } else if (number) {
            const int l = widened(*left);
            emit(Mop::Cmp, 2, in(get(l)), *number);
            done();
            release(l);
        } else if (size_of(right->type) == 2 && is_direct(*right)) {
            const int l = word(*left, kWords);
            const Right r = right_side(*right);
            const Operand by = ready(r).low;
            emit(Mop::Cmp, 2, in(get(l)), by);
            drop(r);
            release(l);
        } else {
            const int l = widened(*left), r = widened(*right);
            const Reg first = get(l);
            emit(Mop::Cmp, 2, in(first), in(get(r)));
            done();
            release(r);
            release(l);
        }
        jump_if(condition_of(relation, with_sign), label);
    }
    void compare_longs(const Node& a, const Node& b, Relation relation, int label) {
        const bool with_sign = is_signed(a.type);
        const Node* left = &a;
        const Node* right = &b;
        if (known_pair(a) && !known_pair(b)) {
            std::swap(left, right);
            relation = swapped(relation);
        }
        // (one side at most is in memory)
        Right l, r;
        if (is_direct(*left) && !known_pair(*left)) {
            if (known_pair(*right)) r = right_side(*right);
            else r.value = pair(*right);
            l = right_side(*left);
        } else {
            const bool direct = is_direct(*right);
            if (!direct) r.value = pair(*right);
            l.value = pair(*left);
            if (direct) r = right_side(*right);
        }
        const Halves x = ready(l, kBytes), y = ready(r, kBytes);
        const auto half = [&](const Operand& one, const Operand& other) { emit(Mop::Cmp, 2, one, other); };
        if (relation == Relation::Equal || relation == Relation::NotEqual) {
            const int past = new_label();
            half(x.low, y.low);
            jump_if(Condition::NotEqual, relation == Relation::Equal ? past : label);
            half(x.high, y.high);
            jump_if(condition_of(relation, false), label);
            put_label(past);
        } else {
            const int past = new_label();
            const bool greater = relation == Relation::Greater || relation == Relation::GreaterEqual;
            half(x.high, y.high);
            jump_if(condition_of(greater ? Relation::Greater : Relation::Less, with_sign), label);
            jump_if(condition_of(greater ? Relation::Less : Relation::Greater, with_sign), past);
            half(x.low, y.low);
            jump_if(condition_of(relation, false), label);
            put_label(past);
        }
        drop(l);
        drop(r);
    }
    // 1 or 0, as a word.
    int truth(const Node& e) {
        put_away_all(kWords | bit(ES));   // (both ways have to find what is held in one place)
        const int no = new_label(), end = new_label();
        branch(e, no, false);
        emit(Mop::Mov, 2, in(AX), immediate(1));
        jump(end);
        put_label(no);
        emit(Mop::Mov, 2, in(AX), immediate(0));
        put_label(end);
        return bind(AX);
    }
    Value choose(const Node& e) {
        put_away_all(kWords | bit(ES));
        const int no = new_label(), end = new_label();
        const bool is_long = size_of(e.type) == 4;
        const auto arm = [&](const Node& n) {
            const Value v = is_long ? pair(n) : Value{word(n, bit(AX)), kNone};
            get(v.low, bit(AX));
            if (is_long) get(v.high, bit(DX));
            done();
            release(v);
        };
        branch(*e.a, no, false);
        arm(*e.b);
        jump(end);
        put_label(no);
        arm(*e.c);
        put_label(end);
        const int low = bind(AX);
        return {low, is_long ? bind(DX) : kNone};
    }

    // --- changes ---
    // A variable near at hand.
    static bool is_plain(const Node& e) {
        const Node& n = without_casts(e);
        if (n.op != Op::Load || size_of(n.a->type) != 2) return false;
        std::int32_t plus = 0;
        const Op of = without_numbers(*n.a, plus).op;
        return of == Op::LocalAddress || of == Op::GlobalAddress;
    }
    Value assign(const Node& e, bool is_used) {
        const int size = size_of(e.type);
        const auto pair_known = size == 4 ? known_pair(*e.b) : std::nullopt;
        const auto word_known = size != 4 ? known_word(*e.b) : std::nullopt;
        if (pair_known || word_known) {
            const Place p = place(*e.a);
            const Operand at = ready(p);
            emit(Mop::Mov, size == 4 ? 2 : size, at, word_known ? *word_known : pair_known->first);
            if (pair_known) emit(Mop::Mov, 2, upper(at), pair_known->second);
            drop(p);
            if (!is_used) return {};
            return size == 4 ? pair(*e.b) : Value{word(*e.b, kWords), kNone};
        }
        const Reg variable = size == 2 ? register_of(*e.b) : kNoReg;
        if (variable != kNoReg && !is_used) {
            const Place p = place(*e.a);
            const Operand at = ready(p);
            emit(Mop::Mov, 2, at, in(variable));
            drop(p);
            return {};
        }
        // (a value that needs no register to be reached comes after the place)
        const bool place_first = is_plain(*e.b);
        Place p;
        if (place_first) p = place(*e.a);
        const Value v = size == 4 ? pair(*e.b) : Value{word(*e.b, size == 1 ? kBytes : kWords), kNone};
        if (!place_first) p = place(*e.a);
        const Operand at = ready(p);
        const Reg low = get(v.low, size == 2 ? kWords : kBytes);
        emit(Mop::Mov, size == 4 ? 2 : size, at, byte_or_word(low, size));
        if (size == 4) emit(Mop::Mov, 2, upper(at), in(get(v.high, kBytes)));
        drop(p);
        if (is_used) return v;
        release(v);
        return {};
    }
    // What is at a place.
    Value loaded(const Place& p, int size, RegSet wanted = kBytes) {
        const Operand at = ready(p);
        const Reg low = take(size != 1 && has_free(wanted) ? wanted : kBytes);
        locked_ |= bit(low);
        const Reg high = size == 4 ? take(wanted == bit(BX) ? (has_free(bit(ES)) ? bit(ES) : kBytes) : kHighHalves) : kNoReg;
        emit(Mop::Mov, size == 4 ? 2 : size, byte_or_word(low, size), at);
        if (size == 4) emit(Mop::Mov, 2, in(high), upper(at));
        done();
        const int first = bind(low);
        return {first, size == 4 ? bind(high) : kNone};
    }
    Value update(const Node& e, bool is_used, RegSet wanted = kBytes) {
        const int size = size_of(e.type);
        const bool shifts = e.binary == Op::Shl || e.binary == Op::Shr;
        const bool plain = e.binary == Op::Add || e.binary == Op::Sub || e.binary == Op::And || e.binary == Op::Or || e.binary == Op::Xor;
        if (!plain && !(shifts && size == 2)) return (is_used && e.old_value) || has_effect(*e.a) ? worked_out(e, is_used) : assign(written_out(e), is_used);
        // (a variable to change it by is read after the place is known)
        Place p;
        const bool place_first = plain && size == 2 && is_worked_out(*e.a) && is_plain(*e.b) && size_of(e.b->type) == 2;
        if (place_first) p = place(*e.a);
        Right by;
        if (shifts) {
            if (!is_constant(*e.b) || (number_of(*e.b) & 31) != 1) {
                if (is_constant(*e.b)) by.value.low = hold_number(immediate(number_of(*e.b) & 31), bit(CX));
                else by.value.low = count_of(*e.b);
            }
        } else if (size == 4 && e.type != Type::Far) {
            if (known_pair(*e.b)) by = right_side(*e.b);
            else by.value = pair(*e.b);
        } else if (const auto known = known_word(*e.b)) by.low = known;
        else if (size == 2 && register_of(*e.b) != kNoReg) by.low = in(register_of(*e.b));
        else if (size == 2 && size_of(e.b->type) == 2 && is_direct(*e.b) && !place_first && is_in_register(*e.a)) by = right_side(*e.b);
        else by.value.low = size == 1 ? widened(*e.b, kBytes) : word(*e.b, kWords);
        if (!place_first) p = place(*e.a);
        Value old;
        if (is_used && e.old_value) old = loaded(p, size, wanted);
        if (shifts) {
            const Mop op = e.binary == Op::Shl ? Mop::Shl : is_signed(e.type) ? Mop::Sar : Mop::Shr;
            if (by.value.low != kNone) get(by.value.low, bit(CX));
            const Operand at = ready(p);
            emit(op, size, size == 1 && at.is_register() ? byte_or_word(at.reg, 1) : at, by.value.low != kNone ? in(CX, Operand::Part::Low) : immediate(1));
        } else {
            const Operand at = ready(p);
            const Halves from = ready(by, size == 1 ? kBytes : kWords);
            emit(first_half(e.binary), size == 4 ? 2 : size, at, size == 1 && from.low.is_register() ? byte_or_word(from.low.reg, 1) : from.low);
            if (size == 4 && e.type != Type::Far) emit(second_half(e.binary), 2, upper(at), from.high);
        }
        done();
        drop(by);
        if (is_used && !e.old_value) old = loaded(p, size, wanted);
        drop(p);
        return old;
    }
    bool is_in_register(const Node& address) const {   // (the variable there)
        const Node& n = without_casts(address);
        return n.op == Op::LocalAddress && in_register_[static_cast<std::size_t>(n.local)] != kNoReg;
    }
    // `a *= b` as `a = a * b`: the place is worked out twice.
    const Node& written_out(const Node& e) {
        const bool shifts = e.binary == Op::Shl || e.binary == Op::Shr;
        const Type wide = shifts ? (size_of(e.type) == 1 ? Type::I16 : e.type) : size_of(e.b->type) == 1 ? Type::I16 : e.b->type;
        const auto as = [&](Node* n, Type type) {
            if (n->type == type) return n;
            Node* c = f_.make(Op::Cast, type);
            c->a = n;
            return c;
        };
        Node* now = f_.make(Op::Load, e.type);
        now->a = e.a;
        now->is_volatile = e.is_volatile;
        Node* made = f_.make(e.binary, wide);
        made->a = as(now, wide);
        made->b = shifts ? e.b : as(e.b, wide);
        made->in_place = true;
        Node* n = f_.make(Op::Assign, e.type);
        n->a = e.a;
        n->b = as(made, e.type);
        n->is_volatile = e.is_volatile;
        return *n;
    }
    // A change that is worked out in registers and stored. The other side has the type it is worked out as.
    Value worked_out(const Node& e, bool is_used) {
        const int size = size_of(e.type);
        const bool shifts = e.binary == Op::Shl || e.binary == Op::Shr;
        const Type wide = shifts ? e.type : size_of(e.b->type) == 1 ? Type::I16 : e.b->type;
        const bool with_sign = is_signed(wide), is_long = size_of(wide) == 4;
        Value by;
        if (shifts) by.low = count_of(*e.b);
        else if (is_long) by = pair(*e.b);
        else by.low = widened(*e.b);
        const Place p = place(*e.a);
        Value kept;
        if (is_used && e.old_value) kept = loaded(p, size);
        Value now = loaded(p, size);
        if (size == 1) widened_from(now.low, is_signed(e.type));
        if (size < 4 && is_long) now = lengthened(now.low, size == 1 || is_signed(e.type));
        if (size == 4 && !is_long) {
            release(now.high);
            now.high = kNone;
        }
        Value made;
        if (shifts && size == 4) made = shifted_long(e.binary, with_sign, now, by.low);
        else if (shifts) {      // (a byte, in a word)
            get(by.low, bit(CX));
            const Reg r = get(now.low, kWords & ~bit(CX));
            emit(e.binary == Op::Shl ? Mop::Shl : with_sign ? Mop::Sar : Mop::Shr, 2, in(r), in(CX, Operand::Part::Low));
            done();
            release(by.low);
            made.low = now.low;
        } else if (is_long) {
            put_away_all(kLostInCall);
            push_pair(by);
            push_pair(now);
            made = library(routine_for(e.binary, with_sign));
        } else {
            Right right;
            right.value = by;
            made.low = multiplied(e.binary, with_sign, now.low, right);
        }
        const Operand at = ready(p);
        emit(Mop::Mov, size == 4 ? 2 : size, at, byte_or_word(get(made.low, size == 1 ? kBytes : kWords), size));
        if (size == 4) emit(Mop::Mov, 2, upper(at), in(get(made.high)));
        drop(p);
        if (is_used && e.old_value) {
            release(made);
            return kept;
        }
        if (size < 4 && made.high != kNone) {
            release(made.high);
            made.high = kNone;
        }
        if (is_used) return made;
        release(made);
        return {};
    }

    // --- records ---
    // The offset of a place, in a register that is not a variable's.
    int offset_of(const Place& p) {
        Operand at = p.at;
        if (p.base != kNone && at.symbol == 0 && at.value == 0) return p.base;
        if (at.base == kNoReg && p.base == kNone) return hold_number(at.symbol != 0 ? address_of(at.symbol, at.value) : immediate(at.value), kWords);
        at.segment = kNoReg;
        if (p.base != kNone) at.base = get(p.base, bit(BX) | kIndexes);
        release(p.base);
        done();
        const int id = hold(kWords);
        if (at.symbol == 0 && at.value == 0 && at.base != BP) emit(Mop::Mov, 2, in(held(id).reg), in(at.base));
        else emit(Mop::Lea, 2, in(held(id).reg), at);
        return id;
    }
    static Reg segment_register(const Place& p) { return p.at.segment != kNoReg ? p.at.segment : p.at.base == BP ? SS : DS; }
    // SI and DI for as long as `use` runs: variables that are there wait in the frame.
    template <class Use>
    void with_indexes(Use use) {
        const RegSet lent = fixed_;
        std::vector<std::pair<Reg, int>> waiting;
        for (const Reg r : {SI, DI})
            if ((lent & bit(r)) != 0) {
                waiting.emplace_back(r, new_place(2));
                emit(Mop::Mov, 2, frame(waiting.back().second), in(r));
            }
        fixed_ = 0;
        use();
        put_away_all(static_cast<RegSet>(lent & kIndexes));
        fixed_ = lent;
        for (const auto& [r, local] : waiting) emit(Mop::Mov, 2, in(r), frame(local));
    }
    Reg number_in_register(const Operand& number) {
        const Reg r = take(kBytes);
        locked_ |= bit(r);
        emit(Mop::Mov, 2, in(r), number);
        return r;
    }
    // DS:SI and ES:DI are known: the bytes are moved.
    void move_words(int size) {
        const int words = size / 2;
        constexpr int kMostSingle = 4;
        if (words <= kMostSingle) {
            for (int i = 0; i < words; ++i) emit(Mop::Movs, 2);
        } else {
            locked_ &= static_cast<RegSet>(~bit(CX));
            take(bit(CX));
            emit(Mop::Mov, 2, in(CX), immediate(words));
            emit(Mop::RepMovs, 2);
        }
        if (size % 2 != 0) emit(Mop::Movs, 1);
    }
    void load_ds(Reg segment) {   // (what it was waits on the stack)
        emit(Mop::Push, 2, in(DS));
        if (is_segment(segment)) {
            emit(Mop::Push, 2, in(segment));
            emit(Mop::Pop, 2, in(DS));
        } else emit(Mop::Mov, 2, in(DS), in(segment));
    }
    void load_es(Reg from) {
        locked_ |= bit(take(bit(ES)));
        emit(Mop::Push, 2, in(from));
        emit(Mop::Pop, 2, in(ES));
    }
    static constexpr RegSet kBesideIndexes = bit(AX) | bit(CX) | bit(DX) | bit(BX);
    Reg segment_to_load(const Place& from) {
        return from.segment_number ? number_in_register(*from.segment_number) : from.segment != kNone ? get(from.segment, kBesideIndexes) : segment_register(from);
    }
    bool is_in_ds(const Place& p) const {
        if (p.segment != kNone || p.segment_number) return false;
        const Reg r = segment_register(p);
        return r == DS || (r == SS && !f_.floating_stack);
    }
    // `size` bytes from there on, to ES:DI, which is known already or put there by `to`.
    template <class To>
    void move_bytes(const Place& from, int size, To to) {
        const int source = offset_of(from);
        with_indexes([&] {
            const bool other_segment = !is_in_ds(from);
            to();
            const Reg segment = other_segment ? segment_to_load(from) : DS;
            get(source, bit(SI));
            if (other_segment) load_ds(segment);
            release(from.segment);
            move_words(size);
            if (other_segment) emit(Mop::Pop, 2, in(DS));
            done();
            release(source);
        });
    }
    // Microsoft C keeps an address it has worked out on the stack while the record is moved, though nothing asks for it again.
    static bool is_worked_out(const Node& address) {
        const Node& n = without_casts(address);
        return (n.op == Op::Add || n.op == Op::Sub) && !known_word(n) && !(size_of(n.type) == 4 && known_pair(n));
    }
    // A record's place for a copy: `base` holds all of the offset, in SI or DI.
    Place in_index(const Node& address, Reg index) {
        const RegSet where = bit(index);
        const Node& n = without_casts(address);
        const bool is_far = size_of(n.type) == 4;
        Place p;
        if (!is_far && (known_word(n) || n.op == Op::LocalAddress || n.op == Op::Load || n.op == Op::Add)) {
            p.base = address_in(n, where);
            p.at.segment = starts_in_frame(n) ? SS : DS;
        } else if (is_far && n.op == Op::Load && index == DI) {   // (its segment is for ES)
            const Place from = place(*n.a);
            const Operand at = ready(from);
            drop(from);
            const Reg base = take(where), segment = take(bit(ES));
            emit(Mop::Les, 2, in(base), at);
            p.base = bind(base);
            p.segment = bind(segment);
        } else if (is_far && n.op == Op::Load) {
            const Value v = pair(n, where);
            p.base = v.low;
            p.segment = v.high;
        } else if (is_far && is_worked_out(n)) {
            const Value v = far_address(n, where);
            p.base = v.low;
            p.segment = v.high;
            if (index == DI) get(p.segment, bit(ES));
        } else {
            const Place there = place(n);
            p.base = offset_of(there);
            p.segment = there.segment;
            p.segment_number = there.segment_number;
            p.at.segment = segment_register(there);
        }
        get(p.base, where);
        done();
        return p;
    }
    // The same without variables in SI and DI: the offsets go there at once.
    void move_directly(const Place& from, int size) {
        const bool other_segment = !is_in_ds(from);
        const Reg segment = other_segment ? segment_to_load(from) : DS;
        get(from.base, bit(SI));
        if (other_segment) load_ds(segment);
        release(from.segment);
        move_words(size);
        if (other_segment) emit(Mop::Pop, 2, in(DS));
        done();
        release(from.base);
    }
    void es_for(const Place& to) {
        if (to.segment != kNone) get(to.segment, bit(ES));
        else if (to.segment_number) {
            const Reg through = take(kBytes), segment = take(bit(ES));
            emit(Mop::Mov, 2, in(through), *to.segment_number);
            emit(Mop::Mov, 2, in(segment), in(through));
            locked_ |= bit(segment);
        } else load_es(segment_register(to));
    }
    void copy(const Node& e) {
        if (fixed_ == 0) {
            const bool from_sum = is_worked_out(*e.b), to_sum = is_worked_out(*e.a);
            const bool to_first = to_sum && !from_sum;
            Place from, to;
            if (!to_first) {
                from = in_index(*e.b, SI);
                if (from_sum) emit(Mop::Push, 2, in(SI));
            }
            to = in_index(*e.a, DI);
            if (to_sum) emit(Mop::Push, 2, in(DI));
            if (to_first) from = in_index(*e.b, SI);
            es_for(to);
            get(to.base, bit(DI));
            release(to.base);
            release(to.segment);
            move_directly(from, e.value);
            if (to_sum) emit(Mop::Pop, 2, in(DI));
            if (from_sum) emit(Mop::Pop, 2, in(SI));
        } else {
            const Place from = place(*e.b);
            const Place to = place(*e.a);
            const int target = offset_of(to);
            move_bytes(from, e.value, [&] {
                es_for(to);
                get(target, bit(DI));
                release(target);
                release(to.segment);
            });
        }
        if (has_effect(*e.a)) return;
        const Value v = size_of(e.a->type) == 4 ? far_address(*e.a, kLowHalves) : Value{address_in(*e.a, kWords), kNone};   // (what the assignment gives, though nobody asks for it)
        get(v.low, bit(AX));
        done();
        release(v);
    }
    int make_argument(const Node& e) {
        const int size = (e.value + 1) & ~1;
        emit(Mop::Sub, 2, in(SP), immediate(size));
        const Place to = place(*e.a);
        emit(Mop::Mov, 2, ready(to), in(SP));
        drop(to);
        discard(*e.b);
        return size;
    }
    int push_record(const Node& e) {
        if (e.value == 4) {
            const Place from = place(*e.a);
            const Operand at = ready(from);
            emit(Mop::Push, 2, upper(at));
            emit(Mop::Push, 2, at);
            drop(from);
            return 4;
        }
        const int size = (e.value + 1) & ~1;
        const auto to_stack = [&] {
            take(bit(DI));
            emit(Mop::Mov, 2, in(DI), in(SP));
            locked_ |= bit(DI);
            load_es(SS);
        };
        if (fixed_ == 0) {
            emit(Mop::Sub, 2, in(SP), immediate(size));
            const Place from = in_index(*e.a, SI);
            to_stack();
            move_directly(from, size);
            return size;
        }
        const Place from = place(*e.a);
        move_bytes(from, size, [&] {
            emit(Mop::Sub, 2, in(SP), immediate(size));
            to_stack();
        });
        return size;
    }

    // --- floating point ---
    void float_routine(SymbolId symbol) {
        Ins& ins = emit(Mop::Call);
        ins.symbol = symbol;
        ins.far_call = f_.far_routines;
    }
    void float_step(const Node& e) {
        if (e.symbol == 0) {
            const Place p = e.a ? place(*e.a) : Place{};
            const Operand at = e.a ? ready(p) : Operand{};
            Ins& ins = emit(Mop::X87, 2, at);
            ins.x87 = e.value;
            ins.emulated = f_.floats == FloatCode::Emulated;
            drop(p);
            return;
        }
        if (!e.a) {
            put_away_all(kLostInCall);
            float_routine(e.symbol);
            return;
        }
        // (its address in BX, or in ES:BX)
        const bool is_far = size_of(e.a->type) == 4, in_stack = !is_far && f_.floating_stack && starts_in_frame(*e.a);
        const Value at = is_far ? far_address(*e.a, bit(BX)) : Value{address_in(*e.a, bit(BX)), kNone};
        get(at.low, bit(BX));
        if (is_far) get(at.high, bit(ES));
        else if (in_stack) load_es(SS);
        release(at);
        put_away_all(kLostInCall);
        done();
        float_routine(is_far || in_stack ? e.far_symbol : e.symbol);
    }
    int float_status(const Node& e) {
        if (e.symbol != 0) {
            put_away_all(kLostInCall);
            float_routine(e.symbol);
            emit(Mop::Lahf);
        } else {
            take(bit(AX));
            Ins& ins = emit(Mop::X87);
            ins.x87 = e.value;
            ins.emulated = f_.floats == FloatCode::Emulated;
        }
        return bind(AX);
    }

    // --- calls ---
    // Variables in SI and DI that a call takes for its own.
    std::vector<std::pair<Reg, int>> keep_variables(RegSet lost) {
        std::vector<std::pair<Reg, int>> kept;
        for (const Reg r : {SI, DI})
            if ((lost & fixed_ & bit(r)) != 0) {
                kept.emplace_back(r, new_place(2));
                emit(Mop::Mov, 2, frame(kept.back().second), in(r));
            }
        return kept;
    }
    void push_number(const Operand& number) {
        if (f_.processor >= 1) {
            emit(Mop::Push, 2, number);
            return;
        }
        const Reg r = take(kBytes);
        emit(Mop::Mov, 2, in(r), number);
        emit(Mop::Push, 2, in(r));
    }
    int push(const Node& e) {   // the bytes
        if (e.op == Op::Record) return push_record(e);
        if (e.op == Op::MakeArgument) return make_argument(e);
        if (size_of(e.type) == 1 && e.op == Op::Cast && size_of(e.a->type) == 2) return push(*e.a);   // (the byte below is the one that is read)
        if (size_of(e.type) == 4) {
            if (is_direct(e)) {
                const Right r = right_side(e);
                const Halves from = ready(r);
                if (r.low) {
                    push_number(from.high);
                    push_number(from.low);
                } else {
                    emit(Mop::Push, 2, from.high);
                    emit(Mop::Push, 2, from.low);
                }
                drop(r);
            } else push_pair(pair(e));
            return 4;
        }
        if (const auto known = known_word(e)) push_number(*known);
        else {
            Right r;
            if (size_of(e.type) == 1) r.value.low = widened(e);
            else if (e.op == Op::Cast && size_of(e.a->type) == 2 && e.a->op == Op::Load) r.value.low = word(e, kWords);   // (with another sign: not from where it is)
            else r = right_side(e);
            const Operand from = ready(r).low;
            emit(Mop::Push, 2, from);
            drop(r);
        }
        return 2;
    }
    // The value in words of the frame of its own.
    Operand in_frame(const Node& e) {
        const int size = size_of(e.type);
        const Value v = size == 4 ? pair(e) : Value{word(e, kWords), kNone};
        const int local = new_place(size);
        emit(Mop::Mov, 2, frame(local), in(get(v.low)));
        if (size == 4) emit(Mop::Mov, 2, frame(local, 2), in(get(v.high)));
        done();
        release(v);
        return frame(local);
    }
    Value call(const Node& e, bool is_used) {
        if (e.library != Library::None) throw std::logic_error("no function in place");
        // (it may have registers of its own for its arguments, and change others than most do)
        RegSet lost = e.loses;
        for (const int r : e.registers)
            if (r >= 0) lost |= bit(static_cast<Reg>(r));
        const auto also_lost = static_cast<RegSet>(kLostInCall | (lost & kIndexes));
        put_away_all(also_lost);
        const auto variables = keep_variables(lost);
        const std::array around{BP, DS};
        for (const Reg r : around)
            if ((lost & bit(r)) != 0) emit(Mop::Push, 2, in(r));
        const Node& target = without_casts(*e.a);
        const bool direct = target.op == Op::CodeAddress, is_far = size_of(e.a->type) == 4;
        const bool by_registers = !e.registers.empty();
        std::optional<Operand> kept;   // what is called, worked out before the registers are given their arguments
        if (!direct && by_registers) kept = in_frame(*e.a);
        int bytes = 0;
        const auto is_pushed = [&](std::size_t i) { return !by_registers || e.registers[i] < 0; };
        const std::size_t n = e.arguments.size();
        for (std::size_t k = 0; k < n; ++k) {
            const std::size_t i = e.pascal ? k : n - 1 - k;
            if (is_pushed(i)) bytes += push(*e.arguments[i]);
        }
        if (e.by_stack) {
            for (std::size_t i = 0; i < n; ++i)
                if (!is_pushed(i)) push(*e.arguments[i]);
            put_away_all(also_lost);
            for (std::size_t i = n; i-- > 0;)
                if (!is_pushed(i)) emit(Mop::Pop, 2, in(static_cast<Reg>(e.registers[i])));
        }
        std::vector<Value> given(n);
        for (std::size_t i = 0; i < n; ++i) {
            if (is_pushed(i) || e.by_stack) continue;
            const Node& a = *e.arguments[i];
            const RegSet where = bit(static_cast<Reg>(e.registers[i]));
            given[i] = size_of(a.type) == 4 ? pair(a) : Value{word(a, where), kNone};
        }
        for (std::size_t i = 0; i < n; ++i) {
            if (is_pushed(i) || e.by_stack) continue;
            get(given[i].low, bit(static_cast<Reg>(e.registers[i])));
            if (given[i].high != kNone) get(given[i].high, bit(DX));
        }
        done();
        for (const Value& v : given) release(v);
        std::optional<Operand> through = kept;
        if (!direct && !kept) {
            if (target.op == Op::Load && size_of(target.type) == size_of(e.a->type)) {
                const Place p = place(*target.a);
                through = ready(p);
                drop(p);
            } else if (is_far) through = in_frame(*e.a);
            else {
                const int id = word(*e.a, kWords);
                through = in(get(id));
                done();
                release(id);
            }
        }
        put_away_all(also_lost);
        if (e.pushes_flags) emit(Mop::Push, 2, in(FLAGS));
        Ins& ins = emit(direct ? Mop::Call : Mop::CallThrough);
        if (direct) ins.symbol = target.symbol;
        else ins.a = *through;
        ins.code = e.code;
        ins.far_call = is_far;
        ins.pops = (e.callee_pops ? bytes : 0) + (e.pushes_flags ? 2 : 0);
        if (!e.callee_pops && bytes != 0) emit(Mop::Add, 2, in(SP), immediate(bytes));
        for (auto r = around.rbegin(); r != around.rend(); ++r)
            if ((lost & bit(*r)) != 0) emit(Mop::Pop, 2, in(*r));
        if (e.gives_high >= 0) {
            for (const int r : {e.gives_high, e.gives_low}) emit(Mop::Push, 2, in(static_cast<Reg>(r)));
            for (const Reg r : {AX, DX}) emit(Mop::Pop, 2, in(r));
        } else if (e.gives_low >= 0 && static_cast<Reg>(e.gives_low) != AX) emit(Mop::Mov, 2, in(AX), in(static_cast<Reg>(e.gives_low)));
        for (const auto& [r, local] : variables) emit(Mop::Mov, 2, in(r), frame(local));
        if (!is_used || e.type == Type::Void) return {};
        const int low = bind(AX);
        return {low, size_of(e.type) == 4 ? bind(DX) : kNone};
    }

    // --- statements ---
    // What it does, without its value.
    void discard(const Node& e) {
        switch (e.op) {
        case Op::Assign: assign(e, false); return;
        case Op::Update: release(update(e, false)); return;
        case Op::Call: call(e, false); return;
        case Op::Copy: copy(e); return;
        case Op::FloatStep: float_step(e); return;
        case Op::Comma:
            discard(*e.a);
            discard(*e.b);
            return;
        case Op::AndAnd: case Op::OrOr: {
            const int past = new_label();
            put_away_all(kWords | bit(ES));
            branch(*e.a, past, e.op == Op::OrOr);
            discard(*e.b);
            put_label(past);
            return;
        }
        case Op::Choose: {
            const int no = new_label(), end = new_label();
            put_away_all(kWords | bit(ES));
            branch(*e.a, no, false);
            discard(*e.b);
            jump(end);
            put_label(no);
            discard(*e.c);
            put_label(end);
            return;
        }
        case Op::Load:
            if (e.is_volatile) {
                release(size_of(e.type) == 4 ? pair(e) : Value{word(e, kWords), kNone});
                return;
            }
            break;
        case Op::Fill: case Op::Move: case Op::Scan: case Op::Record: case Op::MakeArgument: throw std::logic_error("no statement of this operator");
        default: break;
        }
        for (const Node* k : {e.a, e.b, e.c})
            if (k) discard(*k);
    }
    void step(std::size_t at) {
        const Step& s = f_.body[at];
        switch (s.kind) {
        case Step::Kind::Label:
            for (const Waiting& w : waiting_)
                if (w.end == s.label) {
                    jump(s.label);
                    put_label(w.tests);
                    find_case(f_.body[w.at]);
                }
            put_label(s.label);
            break;
        case Step::Kind::Jump: jump(s.label); break;
        case Step::Kind::Branch: branch(*s.value, s.label, s.when); break;
        case Step::Kind::Evaluate: discard(*s.value); break;
        case Step::Kind::Switch: {
            const bool is_long = size_of(s.value->type) == 4;
            const Value v = is_long ? pair(*s.value) : Value{widened(*s.value, bit(AX)), kNone};
            get(v.low, bit(AX));
            if (is_long) get(v.high, bit(DX));
            if (s.end < 0) {
                find_case(s);
                break;
            }
            waiting_.push_back({at, s.end, new_label()});
            jump(waiting_.back().tests);
            break;
        }
        case Step::Kind::Return:
            if (s.value && s.value->type == Type::Void) discard(*s.value);
            else if (s.value) {
                const bool is_long = size_of(s.value->type) == 4;
                const Value v = is_long ? pair(*s.value, bit(AX)) : Value{word(*s.value, bit(AX)), kNone};
                get(v.low, bit(AX));
                if (is_long) get(v.high, bit(DX));
            }
            if (at + 1 < f_.body.size() && f_.body[at + 1].kind != Step::Kind::Jump) jump(end_);   // (else that one leads there)
            break;
        }
        done();
        holder_.fill(kNone);
        held_.clear();
    }
    // The way to the case for what is in AX, or in DX:AX.
    void find_case(const Step& s) {
        std::vector<Case> cases = s.cases;
        const bool is_long = size_of(s.value->type) == 4;
        constexpr Reg low = AX, high = DX;
        if (is_long) {
            for (const Case& c : cases) {
                const int next = new_label();
                emit(Mop::Cmp, 2, in(low), immediate(static_cast<std::int16_t>(c.value & 0xFFFF)));
                jump_if(Condition::NotEqual, next);
                emit(Mop::Cmp, 2, in(high), immediate(static_cast<std::int16_t>(c.value >> 16)));
                jump_if(Condition::Equal, c.label);
                put_label(next);
            }
            jump(s.label);
            return;
        }
        constexpr Reg r = AX;
        const auto number = [](const Case& c) { return static_cast<int>(static_cast<std::int16_t>(c.value & 0xFFFF)); };
        std::ranges::stable_sort(cases, {}, number);
        const int first = cases.empty() ? 0 : number(cases.front()), last = cases.empty() ? 0 : number(cases.back());
        constexpr std::size_t kFewest = 5;
        if (cases.size() >= kFewest && static_cast<std::size_t>(last - first) < 3 * cases.size()) {
            const int from = first >= 0 && first < 3 ? 0 : first;
            if (from != 0) emit(Mop::Sub, 2, in(r), immediate(from));
            emit(Mop::Cmp, 2, in(r), immediate(last - from));
            jump_if(Condition::Above, s.label);
            emit(Mop::Shl, 2, in(r), immediate(1));
            emit(Mop::Mov, 2, in(BX), in(r));
            Ins& table = emit(Mop::JumpTable, 2, memory(0));
            table.a.base = BX;
            table.targets.assign(static_cast<std::size_t>(last - from) + 1, s.label);
            for (const Case& c : cases) table.targets[static_cast<std::size_t>(number(c) - from)] = c.label;
            return;
        }
        for (const Case& c : cases) {
            emit(Mop::Cmp, 2, in(r), immediate(number(c)));
            jump_if(Condition::Equal, c.label);
        }
        jump(s.label);
    }

    // A switch whose tests stand at its end.
    struct Waiting {
        std::size_t at;     // the step
        int end, tests;     // labels
    };

    Function& f_;
    std::vector<Waiting> waiting_;
    std::vector<Ins> code_;
    std::vector<Reg> in_register_;              // the variables that have one
    std::vector<Held> held_;
    std::array<int, 12> holder_ = [] {
        std::array<int, 12> a{};
        a.fill(kNone);
        return a;
    }();                                        // what each register holds
    RegSet fixed_ = 0;                          // the variables' registers
    RegSet locked_ = 0;                         // those of the instruction that is being made
    int end_ = 0;
};

}  // namespace

namespace {

// What is not known here yet. It would be made wrongly, so nothing of the function is made.
void refuse(const Node& e) {
    if (is_float(e.type)) throw NotYet("a floating value without optimization");
    if (e.op == Op::Absolute || e.op == Op::RotateLeft || e.op == Op::RotateRight) throw NotYet("a function of the library in place without optimization");
    for (const Node* k : {e.a, e.b, e.c})
        if (k) refuse(*k);
    for (const Node* k : e.arguments) refuse(*k);
}
void refuse_what_is_new(const Function& f) {
    // (AX gets the selector for DS before anything can be put away)
    if (f.ds_from != Function::DsFrom::Nothing && ((f.keeps & bit(AX)) != 0 || std::ranges::any_of(f.locals, [](const Local& l) { return l.passed >= 0; })))
        throw NotYet("an exported function that is given a value in AX, without optimization");
    for (const Step& s : f.body)
        if (s.value) refuse(*s.value);
}

}  // namespace

MachineCode quick_code(Function& function) {
    refuse_what_is_new(function);
    return Quick(function).run();
}

}  // namespace cb::build::codegen16
