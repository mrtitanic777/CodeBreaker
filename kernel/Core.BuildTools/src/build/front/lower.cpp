#include "build/front/lower.hpp"


#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <string_view>
#include <utility>

#include "build/front/placing.hpp"

namespace cb::build::front {
namespace {

using codegen16::Function;
using codegen16::Library;
using codegen16::Local;
using codegen16::Node;
using codegen16::Op;
using codegen16::Relation;
using codegen16::size_of;
using codegen16::Step;
using codegen16::SymbolId;
using Type16 = codegen16::Type;

constexpr std::int32_t kCS = 9, kSS = 10, kDS = 11;     // (codegen16/machine.hpp)

// _fastcall of Microsoft C 8: each argument, from the first, takes the first of its registers that is still free, a pointer's being BX before the
// others. 4 bytes that are no far pointer are in DX:AX. What gets none is on the stack.
class Fastcall {
public:
    // `most`: of 32 bits; a member function has only its first argument, `this`, in one.
    Fastcall(bool is_16, int most) : is_16_(is_16), most_(most) {}

    std::int8_t take(Type16 type, bool is_pointer) {
        if (!is_16_) {          // (of 32 bits: the first two that are no records)
            static constexpr std::int8_t kECX = 1, kEDX = 2;
            if (type == Type16::Void || taken_ == most_) return -1;
            return taken_++ == 0 ? kECX : kEDX;
        }
        static constexpr std::int8_t kAX = 0, kDX = 2, kBX = 3;
        if (size_of(type) == 4) {
            if (type == Type16::Far || used_[kAX] || used_[kDX]) return -1;
            used_[kAX] = used_[kDX] = true;
            return kAX;
        }
        for (const std::int8_t r : {is_pointer ? kBX : kAX, is_pointer ? kAX : kDX, is_pointer ? kDX : kBX}) {
            if (used_[static_cast<std::size_t>(r)]) continue;
            used_[static_cast<std::size_t>(r)] = true;
            return r;
        }
        return -1;
    }

private:
    bool is_16_;
    int most_;
    int taken_ = 0;
    std::array<bool, 4> used_{};
};

// How a function is called.
struct Calling {
    bool is_far = false;
    bool first_to_last = false;     // the order in which the arguments are pushed
    bool callee_pops = false;
    bool in_registers = false;
    int most_in_registers = 2;      // (of 32 bits)
};

bool changes(const Node* n) {
    if (n->op == Op::Assign || n->op == Op::Update || n->op == Op::Call || n->op == Op::Copy) return true;
    return std::ranges::any_of(std::array{n->a, n->b, n->c}, [](const Node* k) { return k != nullptr && changes(k); });
}
bool is_volatile(const Node* n) {
    if (n->is_volatile) return true;
    return std::ranges::any_of(std::array{n->a, n->b, n->c}, [](const Node* k) { return k != nullptr && is_volatile(k); });
}
// Whether it is the same after memory has been written: made of numbers, addresses and variables.
bool stays_the_same(const Node* n) {
    if (n->op == Op::Load) return n->a->op == Op::LocalAddress && !n->is_volatile;
    if (n->op == Op::Call) return false;
    return std::ranges::all_of(std::array{n->a, n->b, n->c}, [](const Node* k) { return k == nullptr || stays_the_same(k); });
}

bool starts_in_frame(const Node* n) {
    if (n->op == Op::LocalAddress) return true;
    // (made far and near again, it is the same address)
    if (n->op == Op::Cast && size_of(n->type) == 2 && size_of(n->a->type) >= 2) return starts_in_frame(n->a->op == Op::MakeFar ? n->a->b : n->a);
    return ((n->op == Op::Add || n->op == Op::Sub) && starts_in_frame(n->a)) || (n->op == Op::Add && starts_in_frame(n->b));
}

Op binary_of(BinaryOperator op) {
    switch (op) {
    case BinaryOperator::Multiply: return Op::Mul;
    case BinaryOperator::Divide: return Op::Div;
    case BinaryOperator::Remainder: return Op::Mod;
    case BinaryOperator::Add: return Op::Add;
    case BinaryOperator::Subtract: return Op::Sub;
    case BinaryOperator::ShiftLeft: return Op::Shl;
    case BinaryOperator::ShiftRight: return Op::Shr;
    case BinaryOperator::And: return Op::And;
    case BinaryOperator::Xor: return Op::Xor;
    case BinaryOperator::Or: return Op::Or;
    default: throw NotTaken("an operator of another kind");
    }
}

class Lowering {
public:
    Lowering(Unit& unit, const FunctionDeclaration& function) : unit_(unit), types_(unit.types), target_(unit.target), function_(function), f_(out_.function) {}

    Lowered run() {
        about_the_function();
        body();
        f_.labels = labels_ + 1;
        return std::move(out_);
    }

private:
    struct Loop {
        int break_label = 0;        // (0: nobody has asked for one)
        int continue_label = 0;
        bool is_switch = false;
        Loop* outer = nullptr;
    };

    // ---- types
    Type16 word() const { return target_.is_16() ? Type16::I16 : Type16::I32; }
    Type16 address_word() const { return target_.is_16() ? Type16::U16 : Type16::U32; }

    static const Based* based_of(const Type* pointer) {
        const auto* p = as<PointerType>(pointer);
        return p != nullptr ? p->to.qualifiers.based : nullptr;
    }
    Distance distance_of(QualifiedType to) const {
        const auto* f = as<FunctionType>(to.type);
        return f != nullptr ? target_.of_code(f->distance != Distance::Default ? f->distance : to.qualifiers.distance) : target_.of_data(to.qualifiers.distance);
    }
    Type16 pointer_type(QualifiedType to) const {
        if (!target_.is_16()) return Type16::U32;
        if (to.qualifiers.based != nullptr) return Type16::U16;
        const Distance d = distance_of(to);
        if (d == Distance::Huge) throw NotTaken("a huge pointer");
        return d == Distance::Far ? Type16::Far : Type16::U16;
    }
    Type16 type_of(const Type* t) const {
        if (t->is_void()) return Type16::Void;
        if (const auto* p = as<PointerType>(t)) return pointer_type(p->to);
        if (const auto* r = as<ReferenceType>(t)) return pointer_type(r->to);
        if (t->is_integer() || t->kind == TypeKind::Segment) {
            const bool is_unsigned = types_.is_unsigned(t);
            switch (types_.size_of(t)) {
            case 1: return is_unsigned ? Type16::U8 : Type16::I8;
            case 2: return is_unsigned ? Type16::U16 : Type16::I16;
            case 4: return is_unsigned ? Type16::U32 : Type16::I32;
            default: throw NotTaken("a number of 8 bytes");
            }
        }
        if (t->is_floating()) throw NotTaken("a floating number");
        if (t->is_class()) throw NotTaken("a record as a value");
        throw NotTaken("a type of its own");
    }
    int bytes_of(QualifiedType t) const { return static_cast<int>(types_.size_of(t)); }

    // ---- names
    SymbolId symbol(const Symbol& s, int order = 0) {
        for (std::size_t i = 0; i < out_.symbols.size(); ++i) {
            const Symbol& known = out_.symbols[i];
            const bool same_text = s.text != nullptr && known.text != nullptr && s.text->bytes == known.text->bytes;
            if (known.kind == s.kind && known.declaration == s.declaration && known.name == s.name && (known.text == s.text || same_text)) return static_cast<SymbolId>(i + 1);
        }
        out_.symbols.push_back(s);
        f_.declared.resize(out_.symbols.size());
        f_.declared.back() = order;
        return static_cast<SymbolId>(out_.symbols.size());
    }
    SymbolId symbol(const ValueDeclaration* d) { return symbol({Symbol::Kind::Declaration, d, nullptr, nullptr}, d->order); }
    SymbolId routine(std::string_view name) { return symbol({Symbol::Kind::Routine, nullptr, nullptr, unit_.arena.name(name)}); }

    int local(const VariableDeclaration* v) {
        const auto known = locals_.find(v);
        if (known != locals_.end()) return known->second;
        Local l;
        l.declared = v->order;
        l.size = bytes_of(v->type);
        l.is_volatile = v->type.qualifiers.is_volatile;
        const bool is_scalar = v->type->is_scalar() && l.size <= 4;
        l.is_record = !is_scalar;
        l.type = !is_scalar || l.size > 4 ? Type16::Void : l.size == 1 ? Type16::U8 : l.size == 2 ? Type16::U16 : Type16::Void;
        if (is_scalar && l.size <= 4 && !target_.is_16()) l.type = type_of(v->type.type);
        if (v->type->is_pointer() && l.size == 4 && target_.is_16()) l.type = Type16::Far;
        f_.locals.push_back(l);
        const int n = static_cast<int>(f_.locals.size()) - 1;
        locals_.emplace(v, n);
        return n;
    }

    // ---- the function
    Calling calling(const FunctionType& type, Name name) const {
        Calling c;
        c.is_far = target_.is_16() && target_.of_code(type.distance) == Distance::Far;
        switch (convention_of(unit_, type, name)) {
        case Convention::Pascal: c.first_to_last = c.callee_pops = true; break;
        case Convention::Stdcall: c.callee_pops = true; break;
        case Convention::Fastcall:
            c.callee_pops = c.in_registers = true;
            c.first_to_last = target_.is_16();
            break;
        case Convention::Thiscall:
            if (target_.is_16()) throw NotTaken("a member function with this in a register");
            c.callee_pops = c.in_registers = true;
            c.most_in_registers = 1;
            break;
        case Convention::Registers: throw NotTaken("arguments in registers of its own");
        default: break;
        }
        return c;
    }

    void about_the_function() {
        const FunctionType& type = *function_.function_type();
        const Attributes& a = function_.attributes;
        if (a.is_naked || a.is_interrupt || a.saves_registers) throw NotTaken("a function of its own kind");
        if (!function_.options.optimizes) throw NotTaken("code that is not optimized");
        const Calling c = calling(type, function_.name);
        far_ = c.is_far;
        const bool loads_ds = a.loads_ds || target_.loads_ds;
        if (c.in_registers && (loads_ds || a.is_export)) throw NotTaken("_fastcall of another kind");
        result_ = type_of(type.result.type);
        f_.result = result_;
        f_.keeps_frame = target_.windows_entry || function_.options.keeps_frame;
        f_.far_code = far_;
        f_.far_routines = target_.is_16() && target_.far_code();
        f_.load_ds = loads_ds;
        f_.floating_stack = loads_ds || target_.stack_is_elsewhere;
        if (loads_ds) f_.data_segment = symbol({Symbol::Kind::DataGroup, nullptr, nullptr, nullptr});
        if (function_.options.checks_stack && target_.is_16()) {        // (of 32 bits: only when the frame is larger than a page)
            f_.check_by_cx = c.in_registers;
            f_.stack_check = routine(c.in_registers ? (target_.far_code() ? "__aFrchkstk" : "__aNrchkstk") : target_.far_code() ? "__aFchkstk" : "__aNchkstk");
        }
        f_.windows_entry = target_.is_16() && far_ && !c.in_registers && target_.windows_entry;
        f_.processor = target_.is_16() ? std::min(target_.processor, 3) : 4;
        f_.favour_size = function_.options.favour_size;
        f_.shortest = f_.favour_size && target_.is_shortest;

        Fastcall registers(target_.is_16(), c.most_in_registers);
        for (const ParameterDeclaration* p : function_.parameters) {        // (numbered in their order whatever their place)
            if (function_.old_style && p->written->kind == TypeKind::Float) throw NotTaken("a floating number");
            const int n = local(p);
            if (c.in_registers) f_.locals[static_cast<std::size_t>(n)].passed = registers.take(p->type->is_class() ? Type16::Void : type_of(p->type.type), p->type->is_pointer());
        }
        int at = 0;
        const int unit = target_.int_size();
        const auto place = [&](const ParameterDeclaration* p) {
            Local& l = f_.locals[static_cast<std::size_t>(local(p))];
            l.parameter = true;
            if (l.passed >= 0) return;
            l.offset = at;
            at += (l.size + unit - 1) / unit * unit;
        };
        if (c.first_to_last) std::ranges::for_each(function_.parameters.rbegin(), function_.parameters.rend(), place);
        else std::ranges::for_each(function_.parameters, place);
        if (c.callee_pops) f_.pops = at;
    }

    // ---- nodes
    Node* make(Op op, Type16 type, Node* a = nullptr, Node* b = nullptr) {
        Node* const n = f_.make(op, type);
        n->a = a;
        n->b = b;
        return n;
    }
    Node* constant(Type16 type, std::uint64_t value) {
        auto v = static_cast<std::int32_t>(value);
        if (type == Type16::I8) v = static_cast<std::int8_t>(v);
        if (type == Type16::U8) v = static_cast<std::uint8_t>(v);
        if (type == Type16::I16) v = static_cast<std::int16_t>(v);
        if (type == Type16::U16) v = static_cast<std::uint16_t>(v);
        return f_.constant(type, v);
    }
    Node* segment_register(std::int32_t which) {
        Node* const n = f_.make(Op::SegmentRegister, Type16::U16);
        n->value = which;
        return n;
    }
    Node* cast(Node* n, Type16 type) {
        if (type == Type16::Void || n->type == type) return n;
        if (n->type == Type16::Void) throw NotTaken("the value of nothing");
        if (type == Type16::Far && size_of(n->type) < 4) {
            if (n->op == Op::Constant) return f_.constant(Type16::Far, n->type == Type16::U16 ? n->value & 0xFFFF : n->value);
            if (n->op == Op::CodeAddress) throw NotTaken("a near function's far address");
            return make(Op::MakeFar, Type16::Far, segment_register(starts_in_frame(n) ? kSS : kDS), cast(n, Type16::U16));
        }
        if (size_of(type) == 2 && n->op == Op::Cast && n->type == Type16::Far) n = n->a;     // (a number made a far address: its low half)
        // Made wider only to be cut again: what is cut is what was there before.
        while (n->op == Op::Cast && type != Type16::Far && size_of(type) <= size_of(n->type) && n->type != Type16::Far && n->a->type != Type16::Far && size_of(n->a->type) >= size_of(type) && size_of(n->a->type) <= size_of(n->type)) {
            n = n->a;
            if (n->type == type) return n;
        }
        // Wider in two steps: at once, when the first kept the value and the second does.
        if (n->op == Op::Cast && size_of(type) == 4 && type != Type16::Far && size_of(n->a->type) < size_of(n->type) && !codegen16::is_signed(n->a->type)) return cast(n->a, type);
        if (n->op == Op::Constant && type != Type16::Far && n->type != Type16::Far) return constant(type, static_cast<std::uint64_t>(static_cast<std::int64_t>(n->value)));
        return make(Op::Cast, type, n);
    }
    Node* load(Node* address, Type16 type, bool is_volatile) {
        if (type == Type16::Void) throw NotTaken("the value of nothing");
        Node* const n = make(Op::Load, type, address);
        n->is_volatile = is_volatile;
        return n;
    }
    Node* add_to_address(Node* address, Node* by) {
        if (by->op == Op::Constant && by->value == 0) return address;
        // A near address made far: the number belongs to the near one.
        if (address->op == Op::MakeFar && address->a->op == Op::SegmentRegister) {
            address->b = add_to_address(address->b, by);
            return address;
        }
        if (by->op == Op::Constant && (address->op == Op::GlobalAddress || address->op == Op::LocalAddress)) {
            address->value += by->value;
            return address;
        }
        Node* const n = make(Op::Add, address->type, address, cast(by, address_word()));
        n->of_address = true;
        return n;
    }
    // A number of elements as a number of bytes.
    Node* elements(const Expression* count, QualifiedType of) {
        Node* const n = cast(value(count), word());
        const int size = bytes_of(of);
        if (n->op == Op::Constant) return constant(word(), static_cast<std::uint64_t>(static_cast<std::int64_t>(n->value) * size));
        return size == 1 ? n : make(Op::Mul, word(), n, constant(word(), static_cast<std::uint64_t>(size)));
    }

    // ---- where something is
    Node* segment_of(const Based& b) {
        switch (b.kind) {
        case Based::Kind::Segment: {
            const std::string& name = *b.segment;
            if (name == "_CODE") return segment_register(kCS);
            if (name == "_STACK") return segment_register(kSS);
            if (name == "_DATA" || name == "_CONST") return segment_register(kDS);
            Node* const n = f_.make(Op::SegmentOf, Type16::U16);
            n->symbol = symbol({Symbol::Kind::Segment, nullptr, nullptr, b.segment});
            return n;
        }
        case Based::Kind::SegmentOf: return cast(value(b.expression), Type16::U16);
        default: throw NotTaken("a pointer based on another kind of thing");
        }
    }
    // What a pointer leads to, with the segment it is based on.
    Node* led_to(const Expression* pointer) {
        return near_if_so(place_led_to(pointer));
    }
    // Without the segment that the data segment's register or the frame's leads to anyway.
    static Node* near_if_so(Node* at) {
        if (at->op == Op::MakeFar && at->a->op == Op::SegmentRegister && (at->a->value == kDS ? !starts_in_frame(at->b) : at->a->value == kSS && starts_in_frame(at->b))) return at->b;
        return at;
    }
    Node* place_led_to(const Expression* pointer) {
        const Based* const based = based_of(pointer->type.type);
        if (based == nullptr) return value(pointer);
        if (!target_.is_16()) return make(Op::Add, Type16::U32, value(pointer), base_of(*based));
        if (const auto* u = as<UnaryExpression>(pointer); u != nullptr && u->op == UnaryOperator::AddressOf) return address(u->operand);
        if (const auto* c = as<CastExpression>(pointer)) {
            if (c->cast == CastKind::ArrayToPointer) return address(c->operand);
            if (c->cast == CastKind::Pointer && based_of(c->operand->type.type) == based) return led_to(c->operand);
            if (based->kind == Based::Kind::Self && c->cast == CastKind::LvalueToValue) {
                Node* const at = address(c->operand);       // (in the segment the pointer itself is in)
                Node* const segment = at->type != Type16::Far ? segment_register(starts_in_frame(at) ? kSS : kDS) : at->op == Op::MakeFar ? at->a : segment_part(at);
                return make(Op::MakeFar, Type16::Far, segment, value(pointer));
            }
        }
        if (const auto* b = as<BinaryExpression>(pointer); b != nullptr && (b->op == BinaryOperator::Add || b->op == BinaryOperator::Subtract)) {
            Node* by = elements(b->right, static_cast<const PointerType*>(pointer->type.type)->to);
            if (b->op == BinaryOperator::Subtract) by = by->op == Op::Constant ? constant(word(), static_cast<std::uint64_t>(-static_cast<std::int64_t>(by->value))) : make(Op::Negate, word(), by);
            return add_to_address(led_to(b->left), by);
        }
        if (based->kind == Based::Kind::Pointer) {
            Node* const base = value(based->expression);
            return add_to_address(base, value(pointer));
        }
        return make(Op::MakeFar, Type16::Far, segment_of(*based), value(pointer));
    }
    // 32 bits: a pointer that is based is a distance from another.
    Node* base_of(const Based& b) {
        if (b.kind != Based::Kind::Pointer) throw NotTaken("a pointer based on another kind of thing");
        return value(b.expression);
    }
    Node* made_based(const Expression* from, const Based* to) {
        const Based* const based = based_of(from->type.type);
        Node* const n = value(from);
        if (n->op == Op::Constant && n->value == 0) return n;       // (a null pointer is 0 in each)
        Node* const place = based != nullptr ? make(Op::Add, Type16::U32, n, base_of(*based)) : cast(n, Type16::U32);
        return to != nullptr ? make(Op::Sub, Type16::U32, place, base_of(*to)) : place;
    }
    Node* segment_part(Node* far) {
        if (far->op == Op::MakeFar) return far->a;
        return cast(make(Op::Shr, Type16::U32, make(Op::Cast, Type16::U32, far), constant(Type16::U16, 16)), Type16::U16);
    }

    Node* address(const Expression* e) {
        switch (e->kind) {
        case ExpressionKind::Reference: {
            const auto* d = static_cast<const ReferenceExpression*>(e)->declaration;
            if (const auto* f = as<FunctionDeclaration>(d)) return code_address(f);
            const auto* v = as<VariableDeclaration>(d);
            if (v == nullptr) throw NotTaken("a name of another kind");
            if (v->is_local && v->storage != Storage::Static) {
                Node* const n = f_.make(Op::LocalAddress, address_word());
                n->local = local(v);
                return n;
            }
            if (v->attributes.is_thread) throw NotTaken("a variable of its own kind");
            if (v->attributes.is_import && !v->is_defined) return imported(v);
            const Based* const based = v->type.qualifiers.based;
            if (based != nullptr && based->kind != Based::Kind::Segment) throw NotTaken("a based variable");
            const Name given = segment_given(*v);
            const bool in_code = target_.is_16() && given != nullptr && *given == "_CODE";
            const bool is_far = front::is_far(unit_, *v);
            Node* const n = f_.make(Op::GlobalAddress, is_far ? Type16::Far : address_word());
            n->symbol = symbol(v);
            return in_code ? make(Op::MakeFar, Type16::Far, segment_register(kCS), n) : n;
        }
        case ExpressionKind::Text: {
            Node* const n = f_.make(Op::GlobalAddress, address_word());
            n->symbol = symbol({Symbol::Kind::Text, nullptr, static_cast<const TextExpression*>(e), nullptr});
            return n;
        }
        case ExpressionKind::Unary: {
            const auto* u = static_cast<const UnaryExpression*>(e);
            if (u->op == UnaryOperator::Dereference) return e->type->is_class() ? place_led_to(u->operand) : led_to(u->operand);
            break;
        }
        case ExpressionKind::Member: {
            const auto* m = static_cast<const MemberExpression*>(e);
            const auto* field = as<FieldDeclaration>(m->member);
            if (field == nullptr) break;
            Node* const at = m->through_pointer ? led_to(m->object) : near_if_so(address(m->object));
            return add_to_address(at, constant(word(), field->offset));
        }
        case ExpressionKind::Cast: {
            const auto* c = static_cast<const CastExpression*>(e);
            if (c->cast == CastKind::LvalueToValue || c->cast == CastKind::Qualifiers) return address(c->operand);      // (a record as a value)
            break;
        }
        default: break;
        }
        throw NotTaken("a place of another kind");
    }
    // The address of what another module has: it is found in this module's table.
    Node* imported(const ValueDeclaration* d) {
        if (target_.is_16()) throw NotTaken("an imported variable");
        Node* const n = f_.make(Op::GlobalAddress, address_word());
        n->symbol = symbol({Symbol::Kind::Import, d, nullptr, nullptr}, d->order);
        return load(n, address_word(), false);
    }
    Node* code_address(const FunctionDeclaration* f) {
        if (f->attributes.is_import && !f->is_defined && !target_.is_16()) return imported(f);

        const bool is_far = target_.is_16() && target_.of_code(f->function_type()->distance) == Distance::Far;
        Node* const n = f_.make(Op::CodeAddress, is_far ? Type16::Far : address_word());
        n->symbol = symbol(f);
        return n;
    }

    // ---- bit fields
    static const FieldDeclaration* bit_field(const Expression* e) {
        const auto* m = as<MemberExpression>(e);
        const auto* f = m != nullptr ? as<FieldDeclaration>(m->member) : nullptr;
        return f != nullptr && f->is_bit_field ? f : nullptr;
    }
    Node* bits_read(const FieldDeclaration& f, const Expression* e) {
        const Type16 type = type_of(f.type.type);
        const Type16 whole = codegen16::is_signed(type) ? (size_of(type) == 1 ? Type16::U8 : size_of(type) == 2 ? Type16::U16 : Type16::U32) : type;
        Node* const n = load(address(e), whole, e->type.qualifiers.is_volatile);
        const int bits = size_of(type) * 8;
        const auto shifted = [&](Op op, Type16 as_type, Node* what, int by) { return by == 0 ? cast(what, as_type) : make(op, as_type, cast(what, as_type), constant(address_word(), static_cast<std::uint64_t>(by))); };
        if (codegen16::is_signed(type)) return shifted(Op::Shr, type, shifted(Op::Shl, type, n, bits - f.bit_offset - f.bit_width), bits - f.bit_width);
        Node* const low = shifted(Op::Shr, whole, n, f.bit_offset);
        return f.bit_width == bits ? low : make(Op::And, whole, low, constant(whole, (std::uint64_t{1} << f.bit_width) - 1));
    }
    Node* bits_written(const FieldDeclaration& f, const Expression* e, Node* v, bool is_used) {
        if (is_used) throw NotTaken("the value of a bit field that is given one");
        const Type16 type = type_of(f.type.type);
        const std::uint64_t mask = (std::uint64_t{1} << f.bit_width) - 1;
        Node* const at = address(e);
        if (changes(at)) throw NotTaken("a bit field in a place that changes");
        const bool is_volatile_field = e->type.qualifiers.is_volatile;
        // (all its bits set or cleared in one instruction: the generator of whole programs knows how)
        if (const Node* const given = cast(v, type); !target_.is_16() && given->op == Op::Constant) {
            const std::uint64_t bits = static_cast<std::uint64_t>(static_cast<std::int64_t>(given->value)) & mask;
            if (bits == 0 || bits == mask) throw NotTaken("a bit field set or cleared");
        }
        Node* const others = make(Op::And, type, load(at, type, is_volatile_field), constant(type, ~(mask << f.bit_offset)));
        Node* own = cast(v, type);
        own = own->op == Op::Constant ? constant(type, (static_cast<std::uint64_t>(static_cast<std::int64_t>(own->value)) & mask) << f.bit_offset) : make(Op::And, type, own, constant(type, mask));
        if (own->op != Op::Constant && f.bit_offset != 0) own = make(Op::Shl, type, own, constant(address_word(), f.bit_offset));
        Node* const n = make(Op::Assign, type, address(e), own->op == Op::Constant && own->value == 0 ? others : make(Op::Or, type, others, own));
        n->is_volatile = is_volatile_field;
        return n;
    }

    // ---- records
    static bool is_whole_variable(const Expression* e) {
        while (e->kind == ExpressionKind::Cast && static_cast<const CastExpression*>(e)->cast == CastKind::LvalueToValue) e = static_cast<const CastExpression*>(e)->operand;
        return e->kind == ExpressionKind::Reference;
    }
    Node* further(const Node* at, int by) {
        Node* const n = f_.make(at->op, at->type);
        *n = *at;
        n->value += by;
        return n;
    }
    Node* record_moved(Node* to, Node* from, int size, bool both_whole, bool is_volatile_record) {
        const auto assigned = [&](Type16 type, Node* at, Node* source) {
            Node* const n = make(Op::Assign, type, at, load(source, type, is_volatile_record));
            n->is_volatile = is_volatile_record;
            return n;
        };
        const auto type_of_size = [](int bytes) { return bytes >= 4 ? Type16::I32 : bytes >= 2 ? Type16::U16 : Type16::U8; };
        // One that is as wide as a number is moved as one.
        if (size == 1 || size == 2 || size == 4) return assigned(type_of_size(size), to, from);
        // Two near variables of 8 bytes and less are moved a piece at a time, when speed is wanted.
        const auto in_data = [&](const Node* n) { return n->type != Type16::Far && (n->op == Op::GlobalAddress || (n->op == Op::LocalAddress && !f_.floating_stack)); };
        if (!f_.favour_size && size <= 8 && both_whole && in_data(to) && in_data(from)) {
            Node* all = nullptr;
            for (int at = 0; at < size;) {
                const int piece = size - at >= 4 ? 4 : size - at >= 2 ? 2 : 1;
                Node* const one = assigned(type_of_size(piece), further(to, at), further(from, at));
                all = all == nullptr ? one : make(Op::Comma, one->type, all, one);
                at += piece;
            }
            return all;
        }
        Node* const n = make(Op::Copy, Type16::Void, to, from);
        n->value = size;
        return n;
    }
    Node* record_argument(const Expression* e) {
        const int size = bytes_of(e->type);
        Node* const from = address(e);
        const auto* c = as<CastExpression>(e);
        const bool is_volatile_record = c != nullptr && c->operand->type.qualifiers.is_volatile;
        if (size <= 2) return load(from, size == 1 ? Type16::U8 : Type16::U16, is_volatile_record);
        Node* const n = make(Op::Record, Type16::Void, from);
        n->value = size;
        n->is_volatile = is_volatile_record;
        return n;
    }

    // ---- expressions
    static bool works_on_low_bits(Op op) { return op == Op::Add || op == Op::Sub || op == Op::And || op == Op::Or || op == Op::Xor || op == Op::Shl; }

    // At the address: itself `binary` by, worked out as `wide`.
    Node* update(Type16 type, Type16 wide, bool is_volatile_place, Op binary, Node* at, Node* by, bool old_value) {
        const bool shifts = binary == Op::Shl || binary == Op::Shr;
        if (works_on_low_bits(binary) || (binary == Op::Shr && size_of(type) >= size_of(wide)) || binary == Op::Shr || (size_of(type) == 4 && type == wide)) {
            if (type == Type16::Far && binary != Op::Add && binary != Op::Sub) throw NotTaken("a change of a far pointer");
            Node* const n = make(Op::Update, type, at, cast(by, shifts || type == Type16::Far ? address_word() : type));
            n->binary = binary;
            n->old_value = old_value;
            n->is_volatile = is_volatile_place;
            return n;
        }
        if (old_value) throw NotTaken("a change in place");
        Node* first = nullptr;
        if (changes(at)) at = kept_in_variable(at, first);
        Node* const v = make(binary, wide, cast(load(at, type, is_volatile_place), wide), cast(by, shifts ? address_word() : wide));
        v->in_place = first == nullptr && !is_volatile_place;
        Node* const n = make(Op::Assign, type, at, cast(v, type));
        n->is_volatile = is_volatile_place;
        return first == nullptr ? n : make(Op::Comma, type, first, n);
    }

    Node* value(const Expression* e, bool is_used = true) {
        switch (e->kind) {
        case ExpressionKind::Integer: return constant(type_of(e->type.type), static_cast<const IntegerExpression*>(e)->value);
        case ExpressionKind::Floating: throw NotTaken("a floating number");
        case ExpressionKind::Cast: return cast_value(static_cast<const CastExpression*>(e), is_used);
        case ExpressionKind::Unary: return unary_value(static_cast<const UnaryExpression*>(e), is_used);
        case ExpressionKind::Binary: return binary_value(static_cast<const BinaryExpression*>(e), is_used);
        case ExpressionKind::Assign: return assign_value(static_cast<const AssignExpression*>(e), is_used);
        case ExpressionKind::Conditional: {
            const auto* c = static_cast<const ConditionalExpression*>(e);
            const Type16 type = type_of(e->type.type);
            Node* const n = make(Op::Choose, type, value(c->test), nullptr);
            n->b = cast(value(c->then, is_used), type);
            n->c = cast(value(c->otherwise, is_used), type);
            return n;
        }
        case ExpressionKind::Call: return call(static_cast<const CallExpression*>(e), is_used);
        case ExpressionKind::SegmentOffset: {
            const auto* s = static_cast<const SegmentOffsetExpression*>(e);
            Node* const segment = cast(value(s->segment), Type16::U16);
            return make(Op::MakeFar, Type16::Far, segment, cast(value(s->offset), Type16::U16));
        }
        case ExpressionKind::SegmentName: {
            Based b;
            b.kind = Based::Kind::Segment;
            b.segment = static_cast<const SegmentNameExpression*>(e)->segment;
            return segment_of(b);
        }
        default: throw NotTaken("an expression of another kind");
        }
    }

    Node* cast_value(const CastExpression* c, bool is_used) {
        const Type* const to = c->type.type;
        switch (c->cast) {
        case CastKind::LvalueToValue: {
            if (const FieldDeclaration* f = bit_field(c->operand)) return bits_read(*f, c->operand);
            const Type16 type = type_of(to);
            return load(address(c->operand), type, c->operand->type.qualifiers.is_volatile);
        }
        case CastKind::ArrayToPointer: return cast(address(c->operand), type_of(to));
        case CastKind::FunctionToPointer: return cast(address(c->operand), type_of(to));
        case CastKind::ToVoid:
            if (c->operand->type->is_class()) throw NotTaken("a record as a value");
            return value(c->operand, false);
        case CastKind::PointerToInteger:
            if (to->kind == TypeKind::Segment) return segment_part(cast(led_to(c->operand), Type16::Far));
            return cast(value(c->operand), type_of(to));
        case CastKind::IntegerToPointer:
            if (c->operand->type->kind == TypeKind::Segment && type_of(to) == Type16::Far) return make(Op::MakeFar, Type16::Far, value(c->operand), constant(Type16::U16, 0));
            if (type_of(to) == Type16::Far) {       // (a number made as wide first)
                Node* const n = value(c->operand);
                if (n->op != Op::Constant && size_of(n->type) < 4) return cast(cast(n, codegen16::is_signed(n->type) ? Type16::I32 : Type16::U32), Type16::Far);
                return cast(n, Type16::Far);
            }
            return cast(value(c->operand), type_of(to));
        case CastKind::PointerBased:
            if (!target_.is_16()) return made_based(c->operand, based_of(to));
            if (based_of(to) == nullptr) return cast(led_to(c->operand), type_of(to));
            return cast(value(c->operand), Type16::U16);
        case CastKind::Integer: case CastKind::Pointer: case CastKind::PointerDistance: case CastKind::NullPointer: case CastKind::Qualifiers: return cast(value(c->operand, is_used), type_of(to));
        case CastKind::IntegerToFloating: case CastKind::FloatingToInteger: case CastKind::Floating: throw NotTaken("a floating number");
        default: throw NotTaken("a conversion of another kind");
        }
    }

    Node* unary_value(const UnaryExpression* u, bool is_used) {
        const Type16 type = type_of(u->type.type);
        switch (u->op) {
        case UnaryOperator::Plus: return value(u->operand);
        case UnaryOperator::Minus: return make(Op::Negate, type, cast(value(u->operand), type));
        case UnaryOperator::Complement: return make(Op::Complement, type, cast(value(u->operand), type));
        case UnaryOperator::Not: return make(Op::Not, word(), value(u->operand));
        case UnaryOperator::AddressOf: return cast(address(u->operand), type);
        case UnaryOperator::Dereference: throw NotTaken("a place without its value");
        default: break;
        }
        // ++ and --
        const bool adds = u->op == UnaryOperator::PreIncrement || u->op == UnaryOperator::PostIncrement;
        const bool is_after = u->op == UnaryOperator::PostIncrement || u->op == UnaryOperator::PostDecrement;
        const auto* pointer = as<PointerType>(u->type.type);
        const int by = pointer != nullptr ? bytes_of(pointer->to) : 1;
        if (const FieldDeclaration* f = bit_field(u->operand)) {
            if (is_used) throw NotTaken("the value of a bit field that is given one");
            return bits_written(*f, u->operand, make(adds ? Op::Add : Op::Sub, type, bits_read(*f, u->operand), constant(type, 1)), false);
        }
        return update(type, type, u->operand->type.qualifiers.is_volatile, adds ? Op::Add : Op::Sub, address(u->operand), constant(word(), static_cast<std::uint64_t>(by)), is_after);
    }

    Node* binary_value(const BinaryExpression* b, bool is_used) {
        if (b->op == BinaryOperator::Comma) {
            Node* const first = value(b->left, false);
            if (b->type->is_class()) throw NotTaken("a record as a value");
            Node* const second = value(b->right, is_used);
            return make(Op::Comma, second->type, first, second);
        }
        if (b->op == BinaryOperator::LogicalAnd || b->op == BinaryOperator::LogicalOr) {
            Node* const left = value(b->left);
            return make(b->op == BinaryOperator::LogicalAnd ? Op::AndAnd : Op::OrOr, word(), left, value(b->right));
        }
        if (const auto relation = relation_of(b->op)) {
            Type16 type = type_of(b->left->type.type);
            Node* left = cast(value(b->left), type);
            Node* right = cast(value(b->right), type);
            // Two bytes of one kind are compared as bytes.
            if (left->op == Op::Cast && right->op == Op::Cast && size_of(left->a->type) == 1 && left->a->type == right->a->type) {
                left = left->a;
                right = right->a;
                type = left->type;
            }
            Node* const n = make(Op::Compare, word(), left, right);
            n->relation = *relation;
            if (type == Type16::Far && *relation != Relation::Equal && *relation != Relation::NotEqual) {     // (their offsets' order)
                const auto offset = [&](Node* p) { return p->op == Op::Load ? load(p->a, Type16::U16, p->is_volatile) : cast(p, Type16::U16); };
                n->a = offset(n->a);
                n->b = offset(n->b);
            }
            return n;
        }
        const Op op = binary_of(b->op);
        const Type16 type = type_of(b->type.type);
        if (const auto* p = as<PointerType>(b->type.type)) {                    // a pointer and a number of elements
            Node* const left = value(b->left);
            Node* const by = elements(b->right, p->to);
            if (left->op == Op::MakeFar || left->op == Op::GlobalAddress || left->op == Op::LocalAddress) {
                if (op == Op::Add) return cast(add_to_address(left, by), type);
                if (by->op == Op::Constant) return cast(add_to_address(left, constant(word(), static_cast<std::uint64_t>(-static_cast<std::int64_t>(by->value)))), type);
            }
            Node* const n = make(op, type, cast(left, type), cast(by, address_word()));
            n->of_address = true;
            return n;
        }
        if (const auto* p = as<PointerType>(b->left->type.type)) {              // how far two are apart
            const auto offset = [&](const Expression* e) { return cast(value(e), word()); };
            Node* const left = offset(b->left);
            Node* const bytes = make(Op::Sub, word(), left, offset(b->right));
            const int size = bytes_of(p->to);
            return cast(size == 1 ? bytes : make(Op::Div, word(), bytes, constant(word(), static_cast<std::uint64_t>(size))), type);
        }
        const bool shifts = op == Op::Shl || op == Op::Shr;
        Node* const left = cast(value(b->left), type);
        return make(op, type, left, cast(value(b->right), shifts ? address_word() : type));
    }

    Node* assign_value(const AssignExpression* a, bool is_used) {
        const bool is_volatile_place = a->to->type.qualifiers.is_volatile;
        if (a->type->is_class()) {
            if (is_used) throw NotTaken("a record as a value");
            Node* const to = address(a->to);
            const auto* c = as<CastExpression>(a->value);
            return record_moved(to, address(a->value), bytes_of(a->type), is_whole_variable(a->to) && is_whole_variable(a->value), is_volatile_place || (c != nullptr && c->operand->type.qualifiers.is_volatile));
        }
        const Type16 type = type_of(a->type.type);
        if (const FieldDeclaration* f = bit_field(a->to)) {
            Node* v = value(a->value);
            if (a->has_operator) {
                const Type16 wide = type_of(a->worked_out_as);
                const Op op = binary_of(a->op);
                v = make(op, wide, cast(bits_read(*f, a->to), wide), cast(v, op == Op::Shl || op == Op::Shr ? address_word() : wide));
            }
            return bits_written(*f, a->to, v, is_used);
        }
        Node* const at = address(a->to);
        if (a->has_operator) {
            const auto* p = as<PointerType>(a->type.type);
            Node* const by = p != nullptr ? elements(a->value, p->to) : value(a->value);
            return update(type, type_of(a->worked_out_as), is_volatile_place, binary_of(a->op), at, by, false);
        }
        Node* const n = make(Op::Assign, type, at, cast(value(a->value), type));
        n->is_volatile = is_volatile_place;
        return n;
    }

    // ---- the library's functions in place
    struct InPlace {
        std::string_view name;
        Library function;
        int addresses;              // the first arguments; what follows are words
        std::size_t arguments;
        int gives;                  // the bytes of its result, or 0: its first argument
    };
    const InPlace* library_function(const FunctionDeclaration& called, const std::vector<Node*>& arguments, Type16 result) const {
        static constexpr std::array kFunctions{
            InPlace{"strcpy", Library::Strcpy, 2, 2, 0}, InPlace{"strcat", Library::Strcat, 2, 2, 0}, InPlace{"strlen", Library::Strlen, 1, 1, 2}, InPlace{"strcmp", Library::Strcmp, 2, 2, 2},
            InPlace{"memcpy", Library::Memcpy, 2, 3, 0}, InPlace{"memset", Library::Memset, 1, 3, 0},  InPlace{"memcmp", Library::Memcmp, 2, 3, 2},
        };
        // (not one that is declared in another way than the library's)
        const FunctionType& type = *called.function_type();
        if (!target_.is_16() || called.storage == Storage::Static || !type.has_prototype || type.variadic) return nullptr;
        std::string_view name = *called.name;
        const bool is_far = name.starts_with("_f");
        if (is_far) name.remove_prefix(2);
        const auto f = std::ranges::find(kFunctions, name, &InPlace::name);
        if (f == kFunctions.end() || arguments.size() != f->arguments || type.parameters.size() != f->arguments) return nullptr;
        for (std::size_t i = 0; i < arguments.size(); ++i) {
            const bool is_pointer = type.parameters[i]->is_pointer();
            if (is_pointer != (static_cast<int>(i) < f->addresses)) return nullptr;
            const int size = size_of(arguments[i]->type);
            if (is_pointer ? size != size_of(arguments[0]->type) || (is_far && size != 4) : size != 2) return nullptr;
        }
        return size_of(result) == (f->gives != 0 ? f->gives : size_of(arguments[0]->type)) ? &*f : nullptr;
    }
    // A new variable with this value; `first` gets the step that puts it there.
    Node* kept_in_variable(Node* v, Node*& first) {
        Local l;
        l.size = size_of(v->type);
        l.type = v->type;
        f_.locals.push_back(l);
        const int n = static_cast<int>(f_.locals.size()) - 1;
        const auto at = [&] {
            Node* const a = f_.make(Op::LocalAddress, address_word());
            a->local = n;
            return a;
        };
        Node* const put = make(Op::Assign, v->type, at(), v);
        first = first == nullptr ? put : make(Op::Comma, put->type, first, put);
        return load(at(), v->type, false);
    }
    Node* call_in_place(const InPlace& f, std::vector<Node*> arguments, Type16 type, bool is_used) {
        Node* first = nullptr;      // what is done before
        for (std::size_t i = 0; i < arguments.size(); ++i) {
            Node*& a = arguments[i];
            if (changes(a) || is_volatile(a)) {
                if (a->op == Op::Comma && stays_the_same(a->b)) {
                    first = first == nullptr ? a->a : make(Op::Comma, a->a->type, first, a->a);
                    a = a->b;
                } else {
                    a = kept_in_variable(a, first);
                }
            } else if (i == 0 && f.gives == 0 && is_used && !stays_the_same(a)) {
                a = kept_in_variable(a, first);
            }
        }
        const Node* const count = f.arguments == 3 ? arguments[2] : nullptr;
        Node* n = nullptr;
        if (f.function == Library::Memcpy && count->op == Op::Constant && (count->value & 0xFFFF) < 0x8000) {      // as a record of that size
            const int size = count->value;
            if (size == 2 || size == 4) {
                const Type16 whole = size == 2 ? Type16::U16 : Type16::U32;
                n = make(Op::Assign, whole, arguments[0], load(arguments[1], whole, false));
            } else if (size != 0) {
                n = make(Op::Copy, Type16::Void, arguments[0], arguments[1]);
                n->value = size;
            }
        } else {
            if (f.function == Library::Memset) arguments[1] = cast(arguments[1], Type16::U8);
            n = f_.make(Op::Call, f.gives != 0 ? type : Type16::Void);
            n->library = f.function;
            n->arguments = arguments;
        }
        if (n == nullptr) n = first;
        else if (first != nullptr) n = make(Op::Comma, n->type, first, n);
        if (f.gives != 0) return n;
        if (n == nullptr) return cast(arguments[0], type);
        return is_used ? make(Op::Comma, type, n, cast(arguments[0], type)) : n;
    }

    // ---- calls
    Node* call(const CallExpression* c, bool is_used) {
        if (c->is_virtual) throw NotTaken("a virtual call");
        if (c->type->is_class()) throw NotTaken("a record as a result");
        const Type16 type = type_of(c->type.type);
        Node* const n = f_.make(Op::Call, type);
        bool has_records = false;
        for (const Expression* a : c->arguments) {
            if (a->type->is_class()) n->arguments.push_back(record_argument(a));
            else n->arguments.push_back(cast(value(a), type_of(a->type.type)));
            has_records = has_records || a->type->is_class();
        }
        const auto* reference = as<ReferenceExpression>(c->function);
        const auto* called = reference != nullptr ? as<FunctionDeclaration>(reference->declaration) : nullptr;
        if (called != nullptr && reference->in_place && !has_records)
            if (const InPlace* f = library_function(*called, n->arguments, type)) return call_in_place(*f, n->arguments, type, is_used);
        const Type* of = c->function->type.type;
        if (const auto* p = as<PointerType>(of)) of = p->to.type;
        const auto* function = as<FunctionType>(of);
        if (function == nullptr) throw NotTaken("a call of another form");
        const Calling how = calling(*function, called != nullptr ? called->name : nullptr);
        n->pascal = how.first_to_last;
        n->callee_pops = how.callee_pops;
        if (how.in_registers) {
            if (has_records) throw NotTaken("arguments in registers and a record");
            Fastcall registers(target_.is_16(), how.most_in_registers);
            for (std::size_t i = 0; i < n->arguments.size(); ++i) n->registers.push_back(registers.take(n->arguments[i]->type, c->arguments[i]->type->is_pointer()));
        }
        if (called != nullptr) {
            n->a = code_address(called);
            // (one that is defined further down is not known to be in this segment)
            n->same_segment = is_defined_before(called) && called->segment == function_.segment;
            return n;
        }
        n->a = value(c->function);
        // (of a far address only the near half is called)
        if (n->a->op == Op::Cast && size_of(n->a->type) == 2 && n->a->a->op == Op::Load && size_of(n->a->a->type) == 4) n->a = load(n->a->a->a, n->a->type, n->a->a->is_volatile);
        if (n->a->type == Type16::Far && !(n->a->op == Op::Load || (n->a->op == Op::Cast && n->a->a->op == Op::Load && size_of(n->a->a->type) == 4))) n->b = call_place();
        return n;
    }
    bool is_defined_before(const FunctionDeclaration* called) const {
        for (const ValueDeclaration* d : unit_.defined) {
            if (d == called) return true;
            if (d == &function_) return false;
        }
        return false;
    }
    // Four bytes of the frame a far address is put in, to call through.
    Node* call_place() {
        Local l;
        l.size = 4;
        l.type = Type16::Void;
        l.is_record = true;
        f_.locals.push_back(l);
        Node* const n = f_.make(Op::LocalAddress, address_word());
        n->local = static_cast<int>(f_.locals.size()) - 1;
        return n;
    }

    // ---- statements
    Step& step(Step::Kind kind) {
        Step& s = f_.body.emplace_back();
        s.kind = kind;
        return s;
    }
    void evaluate(Node* v) { step(Step::Kind::Evaluate).value = v; }
    int new_label() { return ++labels_; }
    void drop(int label) {
        if (label == 0) return;
        step(Step::Kind::Label).label = label;
        is_dead_ = false;
    }
    void jump(int label) {
        if (is_dead_) return;
        step(Step::Kind::Jump).label = label;
        is_dead_ = true;
    }
    // To `label` when the test is `when`. False: never, and nothing was made.
    bool branch(const Expression* test, int label, bool when) {
        if (const auto* i = as<IntegerExpression>(test)) {
            if ((i->value != 0) != when) return false;
            jump(label);
            return true;
        }
        if (const auto* u = as<UnaryExpression>(test); u != nullptr && u->op == UnaryOperator::Not) {
            test = u->operand;
            when = !when;
        }
        Node* const v = value(test);
        Step& s = step(Step::Kind::Branch);
        s.value = v;
        s.label = label;
        s.when = when;
        return true;
    }

    void body() {
        const CompoundStatement& all = *function_.body;
        for (const Statement* s : all.statements) {
            is_last_ = s == all.statements.back();
            statement(s);
        }
        drop(end_label_);
        step(Step::Kind::Return);
    }

    void loop_body(const Statement* s, Loop& loop) {
        loop.outer = std::exchange(loops_, &loop);
        inner(s);
        loops_ = loop.outer;
        drop(loop.continue_label);
    }
    void inner(const Statement* s) {
        is_last_ = false;
        statement(s);
    }

    void statement(const Statement* s) {
        const bool is_last = std::exchange(is_last_, false);
        switch (s->kind) {
        case StatementKind::Empty: break;
        case StatementKind::Expression: evaluate(value(static_cast<const ExpressionStatement*>(s)->expression, false)); break;
        case StatementKind::Declaration:
            for (const Declaration* d : static_cast<const DeclarationStatement*>(s)->declarations)
                if (const auto* v = as<VariableDeclaration>(d); v != nullptr && v->is_local && v->storage != Storage::Static && v->initializer != nullptr) initialize(v);
            break;
        case StatementKind::Compound:
            for (const Statement* one : static_cast<const CompoundStatement*>(s)->statements) inner(one);
            break;
        case StatementKind::If: {
            const auto* i = static_cast<const IfStatement*>(s);
            const int otherwise = new_label();
            branch(i->test, otherwise, false);
            inner(i->then);
            int end = 0;
            if (i->otherwise != nullptr && !is_dead_) jump(end = new_label());
            drop(otherwise);
            if (i->otherwise != nullptr) inner(i->otherwise);
            drop(end);
            break;
        }
        case StatementKind::While: case StatementKind::For: {
            const auto* w = as<WhileStatement>(s);
            const auto* f = as<ForStatement>(s);
            if (f != nullptr && f->first != nullptr) inner(f->first);
            Loop loop;
            const int top = new_label();
            drop(top);
            const Expression* const test = w != nullptr ? w->test : f->test;
            if (test != nullptr) {
                loop.break_label = new_label();
                if (!branch(test, loop.break_label, false)) loop.break_label = 0;
            }
            loop_body(w != nullptr ? w->body : f->body, loop);
            if (f != nullptr && f->step != nullptr) evaluate(value(f->step, false));
            jump(top);
            drop(loop.break_label);
            break;
        }
        case StatementKind::DoWhile: {
            const auto* w = static_cast<const WhileStatement*>(s);
            Loop loop;
            const int top = new_label();
            drop(top);
            loop_body(w->body, loop);
            branch(w->test, top, true);
            drop(loop.break_label);
            break;
        }
        case StatementKind::Break: case StatementKind::Continue: {
            const bool is_break = s->kind == StatementKind::Break;
            Loop* loop = loops_;
            while (loop != nullptr && !is_break && loop->is_switch) loop = loop->outer;
            if (loop == nullptr) throw NotTaken("a break of another kind");
            int& label = is_break ? loop->break_label : loop->continue_label;
            if (is_dead_) break;
            if (label == 0) label = new_label();
            jump(label);
            break;
        }
        case StatementKind::Switch: switch_statement(static_cast<const SwitchStatement*>(s)); break;
        case StatementKind::Case: case StatementKind::Default: {
            const auto* c = static_cast<const CaseStatement*>(s);
            const auto known = cases_.find(c);
            if (known == cases_.end()) throw NotTaken("a case of another kind");
            // (cases that stand together have one label)
            if (f_.body.back().kind == Step::Kind::Label && f_.body.back().label == known->second) is_dead_ = false;
            else drop(known->second);
            inner(c->body);
            break;
        }
        case StatementKind::Goto: jump(label_of(static_cast<const GotoStatement*>(s)->label)); break;
        case StatementKind::Label:
            drop(label_of(static_cast<const LabelStatement*>(s)->label));
            inner(static_cast<const LabelStatement*>(s)->body);
            break;
        case StatementKind::Return: {
            const auto* r = static_cast<const ReturnStatement*>(s);
            if (r->value != nullptr) {
                Node* const v = cast(value(r->value), result_);
                step(Step::Kind::Return).value = v;
            }
            if (is_last) break;
            if (end_label_ == 0) end_label_ = new_label();
            jump(end_label_);
            break;
        }
        case StatementKind::Assembly: throw NotTaken("_asm");
        default: throw NotTaken("a statement of another kind");
        }
    }

    int label_of(const LabelDeclaration* l) {
        int& n = named_labels_[l];
        if (n == 0) n = new_label();
        return n;
    }

    void switch_statement(const SwitchStatement* s) {
        Node* v = value(s->value);
        if (size_of(v->type) < target_.int_size()) v = cast(v, word());
        const bool is_unsigned = types_.is_unsigned(s->value->type.type);
        const std::size_t at = f_.body.size();
        step(Step::Kind::Switch).value = v;
        Loop loop;
        loop.is_switch = true;
        std::vector<codegen16::Case> cases;
        int otherwise = 0;
        const CaseStatement* before = nullptr;
        for (const CaseStatement* c : s->cases) {
            const int label = before != nullptr && before->body == c ? cases_.at(before) : new_label();
            cases_[c] = label;
            if (c->value == nullptr) otherwise = label;
            else cases.push_back({static_cast<std::uint32_t>(static_cast<const IntegerExpression*>(c->value)->value), label});
            before = c;
        }
        std::ranges::sort(cases, [&](const codegen16::Case& a, const codegen16::Case& b) { return is_unsigned ? a.value < b.value : static_cast<std::int32_t>(a.value) < static_cast<std::int32_t>(b.value); });
        loop.outer = std::exchange(loops_, &loop);
        inner(s->body);
        loops_ = loop.outer;
        if (otherwise == 0) {
            if (loop.break_label == 0) loop.break_label = new_label();
            otherwise = loop.break_label;
        }
        f_.body[at].label = otherwise;
        f_.body[at].cases = std::move(cases);
        drop(loop.break_label);
    }

    // ---- the first value of a variable in the frame
    void initialize(const VariableDeclaration* v) {
        const auto at = [&](int offset) {
            Node* const n = f_.make(Op::LocalAddress, address_word());
            n->local = local(v);
            n->value = offset;
            return n;
        };
        const Initializer& i = *v->initializer;
        if (v->type->is_scalar()) {
            const Type16 type = type_of(v->type.type);
            Node* const to = at(0);
            Node* const n = make(Op::Assign, type, to, cast(value(i.value), type));
            n->is_volatile = v->type.qualifiers.is_volatile;
            return evaluate(n);
        }
        if (v->type->is_class() && i.kind == Initializer::Kind::Value) return evaluate(record_moved(at(0), address(i.value), bytes_of(v->type), is_whole_variable(i.value), false));
        int done = 0;
        put(v->type, i, 0, done, at);
        zeroes(done, bytes_of(v->type), at);
    }
    template <class At>
    void zeroes(int from, int to, const At& at) {
        while (from < to) {
            const int piece = to - from >= 2 && from % 2 == 0 ? 2 : 1;
            const Type16 type = piece == 2 ? Type16::U16 : Type16::U8;
            evaluate(make(Op::Assign, type, at(from), constant(type, 0)));
            from += piece;
        }
    }
    // `done`: the bytes before it have their values.
    template <class At>
    void put(QualifiedType type, const Initializer& i, int offset, int& done, const At& at) {
        zeroes(done, offset, at);
        done = std::max(done, offset);
        if (i.kind == Initializer::Kind::List) {
            for (const Initializer::Element& e : i.elements) {
                if (e.member != nullptr && e.member->is_bit_field) throw NotTaken("the first value of a bit field");
                const QualifiedType element = e.member != nullptr ? e.member->type : static_cast<const ArrayType*>(type.type)->element;
                put(element, *e.value, offset + (e.member != nullptr ? static_cast<int>(e.member->offset) : static_cast<int>(e.index) * bytes_of(element)), done, at);
            }
            return;
        }
        if (const auto* t = as<TextExpression>(i.value); t != nullptr && type->kind == TypeKind::Array) {
            const int size = std::min(bytes_of(type), static_cast<int>(t->bytes.size()));
            Node* const from = address(t);
            if (size == 1 || size == 2 || size == 4) {
                const Type16 whole = size == 1 ? Type16::U8 : size == 2 ? Type16::U16 : Type16::U32;
                evaluate(make(Op::Assign, whole, at(offset), load(from, whole, false)));
            } else {
                Node* const n = make(Op::Copy, Type16::Void, at(offset), from);
                n->value = size;
                evaluate(n);
            }
            done = offset + size;
            return;
        }
        const Type16 as_type = type_of(type.type);
        evaluate(make(Op::Assign, as_type, at(offset), cast(value(i.value), as_type)));
        done = offset + size_of(as_type);
    }

    Unit& unit_;
    const TypeTable& types_;
    const Target& target_;
    const FunctionDeclaration& function_;
    Lowered out_;
    Function& f_;
    Type16 result_ = Type16::Void;
    bool far_ = false;
    std::map<const VariableDeclaration*, int> locals_;
    std::map<const LabelDeclaration*, int> named_labels_;
    std::map<const CaseStatement*, int> cases_;
    Loop* loops_ = nullptr;
    int labels_ = 0;
    int end_label_ = 0;
    bool is_dead_ = false;
    bool is_last_ = false;
};

}  // namespace

std::optional<Relation> relation_of(BinaryOperator op) {
    switch (op) {
    case BinaryOperator::Less: return Relation::Less;
    case BinaryOperator::LessEqual: return Relation::LessEqual;
    case BinaryOperator::Greater: return Relation::Greater;
    case BinaryOperator::GreaterEqual: return Relation::GreaterEqual;
    case BinaryOperator::Equal: return Relation::Equal;
    case BinaryOperator::NotEqual: return Relation::NotEqual;
    default: return std::nullopt;
    }
}

Lowered lower(Unit& unit, const FunctionDeclaration& function) { return Lowering(unit, function).run(); }

}  // namespace cb::build::front
