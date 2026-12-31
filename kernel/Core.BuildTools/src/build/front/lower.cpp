#include "build/front/lower.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "build/codegen16/build_tree.hpp"
#include "build/codegen16/wide_numbers.hpp"
#include "build/codegen32/left_over.hpp"
#include "build/front/assembler.hpp"
#include "build/front/call_rules.hpp"
#include "build/front/library_functions.hpp"
#include "build/front/placing.hpp"

namespace cb::build::front {
namespace {

using codegen16::Entry;
using codegen16::Function;
using codegen16::InlineCode;
using codegen16::Library;
using codegen16::Local;
using codegen16::Node;
using codegen16::Op;
using codegen16::Relation;
using codegen16::size_of;
using codegen16::Step;
using codegen16::SymbolId;
using codegen16::Wide;
using codegen16::WideNumbers;
using Type16 = codegen16::Type;

constexpr std::int32_t kCS = 9, kSS = 10, kDS = 11;     // (codegen16/machine.hpp)

// _fastcall of Microsoft C 8: each argument, from the first, takes the first of its registers that is still free, a pointer's being BX before the
// others. 4 bytes that are no far pointer are in DX:AX. What gets none is on the stack.
class Fastcall {
public:
    // `most`: of 32 bits; a member function has only its first argument, `this`, in one.
    // 16 bits, `without_bx`: a member function (FunctionType::last_on_stack).
    Fastcall(bool is_16, int most, bool without_bx) : is_16_(is_16), most_(most) { used_[kBX] = without_bx; }

    std::int8_t take(Type16 type, bool is_pointer) {
        if (!is_16_) {          // (of 32 bits: the first two that are no records)
            static constexpr std::int8_t kECX = 1, kEDX = 2;
            if (type == Type16::Void || taken_ == most_) return -1;
            return taken_++ == 0 ? kECX : kEDX;
        }
        if (codegen16::is_float(type)) return -1;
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
    static constexpr std::int8_t kAX = 0, kDX = 2, kBX = 3;
    bool is_16_;
    int most_;
    int taken_ = 0;
    std::array<bool, 4> used_{};
};

// The registers #pragma aux names, given out to the arguments from the first on.
class NamedRegisters {
public:
    explicit NamedRegisters(const std::vector<RegisterSet>& sets) : sets_(sets) {}

    // (one set may have room for several)
    std::optional<RegisterPlaces> take(int size, bool is_pointer) {
        for (; next_ < sets_.size(); ++next_)
            if (auto places = place_in_registers(sets_[next_], size, is_pointer, used_)) return places;
        return std::nullopt;
    }
    static std::optional<RegisterPlaces> placed(RegisterSet set, int size, bool is_pointer) {
        RegisterSet used;
        return place_in_registers(set, size, is_pointer, used);
    }
    // Whether the generator passes a value there itself: in one of AX, CX, DX and BX, or in DX:AX.
    static bool is_simple(const RegisterPlaces& p) { return !p.upper_half && (p.words.size() == 1 ? p.words[0] <= RegisterSet::kBX : p.words == std::vector{RegisterSet::kAX, RegisterSet::kDX}); }
    // ... or gives one back there, as every function does.
    static bool is_usual_result(const RegisterPlaces& p) { return is_simple(p) && p.words[0] == RegisterSet::kAX; }

private:
    const std::vector<RegisterSet>& sets_;
    std::size_t next_ = 0;
    RegisterSet used_;
};

// Thrown when a function turns out to have jumps between C and _asm: it is lowered once more, for the quick generator.
struct JumpsByAssembly {};

// How a function is called.
struct Calling {
    bool is_far = false;
    bool first_to_last = false;     // the order in which the arguments are pushed
    bool callee_pops = false;
    bool in_registers = false;
    int most_in_registers = 2;      // (of 32 bits)
    std::size_t last_on_stack = 0;  // so many of the last arguments are in no register
    const CallRules* rules = nullptr;       // 16 bits: #pragma aux says more
    bool has_named_registers() const { return rules != nullptr && rules->arguments; }
    bool has_registers() const { return in_registers || (has_named_registers() && !rules->arguments->empty()); }
};

// How a function gives back a record or a floating value. In registers (the 8087's own), in storage of the function's or the library's, whose
// address it gives, or in a place of the caller's, whose near address in the stack's segment is pushed last.
enum class Given : std::uint8_t { Plainly, InRegisters, InStorage, InPlace };

Given record_given(int size, const Calling& c) {
    if (c.callee_pops && !c.has_registers()) return Given::InPlace;
    if (size == 1 || size == 2 || size == 4) return Given::InRegisters;
    return c.callee_pops ? Given::InPlace : Given::InStorage;
}
Given float_given(Type16 type, const Calling& c) {
    if (c.callee_pops && !c.has_registers()) return Given::InPlace;
    return c.has_registers() || type == Type16::F80 ? Given::InRegisters : Given::InStorage;
}
Type16 type_of_size(int bytes) { return bytes >= 4 ? Type16::I32 : bytes >= 2 ? Type16::U16 : Type16::U8; }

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
    Lowering(Unit& unit, const FunctionDeclaration& function, bool may_be_quick, bool jumps_by_assembly)
        : unit_(unit), types_(unit.types), target_(unit.target), function_(function), may_be_quick_(may_be_quick), jumps_by_assembly_(jumps_by_assembly), f_(out_.function) {}

    Lowered run() {
        out_.joins_texts = target_.joins_texts;
        about_the_function();
        body();
        for (const auto& [label, number] : named_labels_)
            if (labels_of_assembly_.contains(label)) is_with_assembly();
        if (jumps_by_assembly_)                 // (no register is put away and taken back around an _asm)
            for (Local& l : f_.locals) l.wants_register = false;
        f_.labels = labels_ + 1;
        out_.locals = std::move(locals_);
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
        return d == Distance::Near32 ? Type16::U32 : d == Distance::Far || d == Distance::Huge ? Type16::Far : Type16::U16;
    }
    // A pointer whose offset is one of 32 bits.
    bool is_near32(const Type* t) const {
        const auto* p = as<PointerType>(t);
        return p != nullptr && target_.is_16() && p->to.qualifiers.based == nullptr && !p->to->is_function() && distance_of(p->to) == Distance::Near32;
    }
    // A pointer whose segment moves on when its offset runs over.
    bool is_huge(const Type* t) const {
        const auto* p = as<PointerType>(t);
        return p != nullptr && target_.is_16() && p->to.qualifiers.based == nullptr && !p->to->is_function() && distance_of(p->to) == Distance::Huge;
    }
    // Whether it is the address of a variable that is in one segment as a whole: numbers are added to its offset alone.
    bool is_in_one_segment(const Expression* e) const {
        if (const auto* c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::ArrayToPointer) e = c->operand;
        else if (const auto* u = as<UnaryExpression>(e); u != nullptr && u->op == UnaryOperator::AddressOf) e = u->operand;
        else return false;
        if (e->kind == ExpressionKind::Text) return true;
        const auto* r = as<ReferenceExpression>(e);
        if (r == nullptr) return false;
        const auto* a = as<ArrayType>(e->type.type);
        return (a == nullptr || a->count) && types_.size_of(e->type) <= 0x10000;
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
        if (t->is_floating()) {
            if (!target_.is_16()) throw NotTaken("a floating number");
            const auto size = types_.size_of(t);
            return size == 4 ? Type16::F32 : size == 8 ? Type16::F64 : Type16::F80;
        }
        if (t->is_class()) throw NotTaken("a record as a value");
        throw NotTaken("a type of its own");
    }
    int bytes_of(QualifiedType t) const { return static_cast<int>(types_.size_of(t)); }

    // ---- names
    SymbolId symbol(const Symbol& s, int order = 0) { return out_.symbol(s, order); }
    SymbolId symbol(const ValueDeclaration* d) { return symbol({Symbol::Kind::Declaration, d, nullptr, nullptr}, d->order); }
    SymbolId routine(std::string_view name) { return symbol({Symbol::Kind::Routine, nullptr, nullptr, unit_.arena.name(name)}); }

    int local(const VariableDeclaration* v) {
        const auto known = locals_.find(v);
        if (known != locals_.end()) return known->second;
        Local l;
        l.block = block_;
        l.declared = v->order;
        l.size = bytes_of(v->type);
        l.is_volatile = v->type.qualifiers.is_volatile || function_.options.returns_twice;
        l.wants_register = v->storage == Storage::Register;
        const bool is_scalar = v->type->is_scalar() && l.size <= 4 && !v->type->is_floating();
        l.is_record = !is_scalar;
        l.type = !is_scalar || l.size > 4 ? Type16::Void : l.size == 1 ? Type16::U8 : l.size == 2 ? Type16::U16 : Type16::Void;
        if (is_scalar && l.size <= 4 && !target_.is_16()) l.type = type_of(v->type.type);
        if (v->type->is_pointer() && target_.is_16() && type_of(v->type.type) == Type16::Far) l.type = Type16::Far;
        if (!target_.is_16() && is_scalar && l.size == 4 && v->name != nullptr)
            if (const auto left = codegen32::left_over_of(*v->name)) {
                l.left_in = left->reg;
                l.left_by_call = left->by_call;
            }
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
            c.last_on_stack = type.last_on_stack;
            break;
        case Convention::Thiscall:
            if (target_.is_16()) throw NotTaken("a member function with this in a register");
            c.callee_pops = c.in_registers = true;
            c.most_in_registers = 1;
            break;
        default: break;
        }
        const CallRules* const rules = rules_of(unit_, type, name);
        if (rules == nullptr || !rules->says_how()) return c;
        if (rules->callee_pops) c.callee_pops = *rules->callee_pops;
        if (!target_.is_16()) {
            const auto plain = as_plain(*rules);
            if (!plain) throw NotTaken("#pragma aux with rules of its own");
            if (rules->arguments) {
                c.in_registers = plain->in_registers != 0;
                c.most_in_registers = plain->in_registers;
            }
            return c;
        }
        c.rules = rules;
        if (rules->arguments) c.in_registers = false;
        return c;
    }

    void about_the_function() {
        const FunctionType& type = *function_.function_type();
        const Attributes& a = function_.attributes;
        if (!target_.is_16() && (a.is_naked || a.is_interrupt || a.saves_registers)) throw NotTaken("a function of its own kind");
        f_.quick = jumps_by_assembly_ || (may_be_quick_ && !function_.options.optimizes);
        if (f_.quick && !target_.is_16()) throw NotTaken("code that is not optimized");
        const Calling c = calling(type, function_.name);
        far_ = c.is_far;
        if (c.rules != nullptr && c.rules->has_code) throw NotTaken("a function that #pragma aux has code for");
        const bool in_registers = c.has_registers();
        // (AX holds an argument, so an exported one with registers does not get its DS from there)
        bool loads_ds = a.loads_ds || target_.loads_ds || a.is_interrupt || (in_registers && a.is_export && target_.is_16());
        if (loads_ds && !target_.is_16()) throw NotTaken("_loadds");
        f_.entry = a.is_naked ? Entry::Naked : a.is_interrupt ? Entry::Interrupt : a.saves_registers ? Entry::SavesRegisters : Entry::Usual;
        bool is_windows = target_.windows_entry;
        if (target_.is_16() && far_ && !in_registers && f_.entry == Entry::Usual) {
            using From = Function::DsFrom;
            using Exports = Target::ExportsDs;
            f_.marked = target_.marks_frames;
            if (target_.reduced_entry) {
                is_windows = true;
                f_.takes_ds = a.is_export;
            } else if (a.is_export || target_.all_exported) {
                switch (target_.exports_ds) {
                case Exports::Nothing: break;
                case Exports::Ax: f_.ds_from = From::Ds; break;
                case Exports::DataGroup: f_.ds_from = From::DataGroup; break;
                case Exports::Stack: f_.ds_from = From::Stack; break;
                case Exports::Application: f_.ds_from = loads_ds ? From::Ds : From::Stack; break;
                }
                if (f_.ds_from != From::Nothing) loads_ds = false;
            }
        }
        const bool own_segment = f_.ds_from == Function::DsFrom::Ds || f_.ds_from == Function::DsFrom::DataGroup;
        if ((type.result->is_class() && target_.is_16()) || is_wide(type.result.type)) {        // (a number of 8 bytes goes the way of a record of that size)
            if (is_wide(type.result.type) && c.rules != nullptr && c.rules->result) throw NotTaken("a number of 8 bytes as a result in registers");
            result_size_ = bytes_of(type.result);
            given_ = record_given(result_size_, c);
            result_ = given_ == Given::InRegisters ? type_of_size(result_size_) : address_given(given_);
        } else {
            result_ = type_of(type.result.type);
            if (codegen16::is_float(result_)) {
                float_result_ = result_;
                given_ = float_given(result_, c);
                if (given_ != Given::InRegisters) result_ = address_given(given_);
            }
        }
        f_.result = result_;
        f_.floats = target_.floats == Target::Floats::Emulated ? codegen16::FloatCode::Emulated : target_.floats == Target::Floats::Inline ? codegen16::FloatCode::Inline : codegen16::FloatCode::Calls;
        f_.keeps_frame = target_.windows_entry || function_.options.keeps_frame;
        f_.far_code = far_;
        // (a function that is not in _TEXT does not reach the near ones there)
        f_.far_routines = target_.is_16() && (target_.far_code() || (!target_.is_rebuild && (function_.segment != nullptr || target_.names_code_segment)));
        f_.load_ds = loads_ds;
        f_.floating_stack = loads_ds || own_segment || target_.stack_is_elsewhere;
        if (loads_ds || own_segment) f_.data_segment = symbol({Symbol::Kind::DataGroup, nullptr, nullptr, nullptr});
        if (function_.options.checks_stack && target_.is_16()) {        // (of 32 bits: only when the frame is larger than a page)
            f_.check_by_cx = in_registers;
            f_.stack_check = routine(in_registers ? (f_.far_routines ? "__aFrchkstk" : "__aNrchkstk") : f_.far_routines ? "__aFchkstk" : "__aNchkstk");
        }
        f_.windows_entry = target_.is_16() && far_ && !in_registers && is_windows;
        f_.processor = target_.is_16() ? std::min(target_.processor, jumps_by_assembly_ ? 2 : 3) : 4;     // (3: labels nobody but an _asm jumps to are left out)
        f_.favour_size = function_.options.favour_size;
        f_.shortest = f_.favour_size && target_.is_shortest;
        f_.reads_pointers_once = target_.reads_pointers_once && !target_.is_shortest && !target_.is_rebuild;

        Fastcall registers(target_.is_16(), c.most_in_registers, c.last_on_stack != 0);
        std::size_t left = function_.parameters.size();
        for (const ParameterDeclaration* p : function_.parameters) {        // (numbered in their order whatever their place)
            const bool is_on_stack = left-- <= c.last_on_stack;
            if (function_.old_style && p->written->kind == TypeKind::Float && !target_.is_16()) throw NotTaken("a floating number");
            const int n = local(p);
            if (c.in_registers) f_.locals[static_cast<std::size_t>(n)].passed = (p->type->is_class() && target_.is_16()) || is_wide(p->type.type) || is_on_stack ? -1 : registers.take(p->type->is_class() ? Type16::Void : type_of(p->type.type), p->type->is_pointer());
        }
        std::vector<const ParameterDeclaration*> on_stack(function_.parameters.begin(), function_.parameters.end());
        bool arrives_anywhere = false;
        if (c.rules != nullptr) {
            const RegisterSet changes = c.rules->all_changes();
            RegisterSet result;
            if (codegen16::is_float(result_) || result_ == Type16::Void) {
                // (on the 8087's stack, or none)
            } else if (!c.rules->result) {
                result.add(RegisterSet::whole(RegisterSet::kAX));
                if (size_of(result_) == 4) result.add(RegisterSet::whole(RegisterSet::kDX));
            } else {
                const auto places = NamedRegisters::placed(*c.rules->result, size_of(result_), result_ == Type16::Far);
                if (!places || places->upper_half) throw NotTaken("a result in no register for it");
                if (!NamedRegisters::is_usual_result(*places)) gives_in(f_, *places);
                for (const int r : places->words) result.add(RegisterSet::whole(r));
            }
            for (const int r : {RegisterSet::kAX, RegisterSet::kCX, RegisterSet::kDX, RegisterSet::kBX, RegisterSet::kES})
                if (!changes.touches(r) && !result.touches(r)) f_.keeps |= static_cast<std::uint16_t>(1U << r);
            if (c.rules->arguments) arrives_anywhere = arrive(*c.rules->arguments, on_stack);
        }
        // (they are put away before anything else is done: DS is loaded through AX, and the stack is checked by way of a register)
        if (arrives_anywhere || (in_registers && loads_ds) || f_.keeps != 0) f_.stack_check = 0;
        // (what an interrupt function writes in its parameters is what the registers have after it)
        for (Local& l : f_.locals)
            if ((in_registers && loads_ds && l.passed >= 0) || a.is_interrupt) l.is_volatile = true;
        int at = 0;
        if (given_ == Given::InPlace) {
            Local l;
            l.size = 2;
            l.type = Type16::U16;
            l.parameter = true;
            f_.locals.push_back(l);
            result_place_ = static_cast<int>(f_.locals.size()) - 1;
            at = 2;
        }
        const int unit = target_.int_size();
        const auto place = [&](const ParameterDeclaration* p) {
            Local& l = f_.locals[static_cast<std::size_t>(local(p))];
            l.parameter = true;
            if (l.passed >= 0) return;
            l.offset = at;
            at += (l.size + unit - 1) / unit * unit;
        };
        if (c.first_to_last) std::ranges::for_each(on_stack.rbegin(), on_stack.rend(), place);
        else std::ranges::for_each(on_stack, place);
        if (c.callee_pops) f_.pops = at;
    }
    Type16 address_given(Given how) const { return how == Given::InPlace || target_.far_data() ? Type16::Far : Type16::U16; }
    template <class T>
    static void gives_in(T& to, const RegisterPlaces& places) {
        to.gives_low = static_cast<std::int8_t>(places.words[0]);
        if (places.words.size() > 1) to.gives_high = static_cast<std::int8_t>(places.words[1]);
    }
    // The parameters #pragma aux puts into registers; `on_stack` keeps the others. True: the registers are not those the generator has its
    // parameters in, so that their words are put away first, and the parameters are made of them.
    bool arrive(const std::vector<RegisterSet>& sets, std::vector<const ParameterDeclaration*>& on_stack) {
        NamedRegisters registers(sets);
        std::vector<std::optional<RegisterPlaces>> places;
        bool all_simple = true;
        for (const ParameterDeclaration* p : on_stack) {
            places.push_back(p->type->is_class() || is_wide(p->type.type) ? std::nullopt : registers.take(bytes_of(p->type), p->type->is_pointer()));
            if (places.back() && p->type->is_floating()) all_simple = false;
        }
        all_simple = all_simple && std::ranges::all_of(places, [](const auto& p) { return !p || NamedRegisters::is_simple(*p); });
        std::vector<const ParameterDeclaration*> others;
        std::map<int, int> words;       // the local each register is put away in
        for (std::size_t i = 0; i < places.size(); ++i) {
            const ParameterDeclaration* const p = on_stack[i];
            const int to = local(p);
            if (!places[i] || all_simple) {
                others.push_back(p);
                if (places[i]) f_.locals[static_cast<std::size_t>(to)].passed = places[i]->words[0];
                continue;
            }
            const bool is_byte = bytes_of(p->type) == 1;
            for (std::size_t k = 0; k < places[i]->words.size(); ++k) {
                const int r = places[i]->words[k];
                const auto [known, is_new] = words.emplace(r, static_cast<int>(f_.locals.size()));
                if (is_new) {
                    Local l;
                    l.type = Type16::U16;
                    l.parameter = true;
                    l.is_volatile = true;
                    l.passed = r;
                    f_.locals.push_back(l);
                }
                Node* v = load(place_of(known->second, 0), Type16::U16, true);
                if (places[i]->upper_half) v = make(Op::Shr, Type16::U16, v, constant(Type16::U16, 8));
                const Type16 type = is_byte ? Type16::U8 : Type16::U16;
                evaluate(make(Op::Assign, type, place_of(to, static_cast<int>(k) * 2), cast(v, type)));
            }
        }
        on_stack = std::move(others);
        return !all_simple;
    }
    Node* place_of(int number, int by) {
        Node* const n = f_.make(Op::LocalAddress, address_word());
        n->local = number;
        n->value = by;
        return n;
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
        if (codegen16::is_float(type) || codegen16::is_float(n->type)) return make(Op::Cast, type, n);
        if (n->op == Op::Comma && type == Type16::Far) return trees_.after(n->a, cast(n->b, type));
        if (type == Type16::Far && size_of(n->type) < 4) {
            if (n->op == Op::Constant) return f_.constant(Type16::Far, n->type == Type16::U16 ? n->value & 0xFFFF : n->value);
            return make(Op::MakeFar, Type16::Far, segment_register(n->op == Op::CodeAddress ? kCS : starts_in_frame(n) ? kSS : kDS), cast(n, Type16::U16));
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
        Node* first = nullptr;
        address = trees_.without_comma(address, first);
        return trees_.after(first, read_at(address, type, is_volatile));
    }
    // What is behind a __near32 pointer is read and written by a piece of code: it takes the address off the stack, and the value from below it.
    bool is_near32(const Node* address) const { return target_.is_16() && address->type == Type16::U32; }
    Node* behind_near32(Type16 type, std::vector<Node*> arguments, std::vector<std::uint8_t> bytes) {
        if (target_.processor < 3) throw NotTaken("a __near32 pointer without a 80386");
        if (type == Type16::Void || size_of(type) > 4 || codegen16::is_float(type)) throw NotTaken("what a __near32 pointer leads to, of this type");
        Node* const n = f_.make(Op::Call, type);
        n->a = f_.make(Op::CodeAddress, Type16::U16);
        n->callee_pops = true;
        n->arguments = std::move(arguments);
        InlineCode code;
        code.bytes = std::move(bytes);
        n->code = std::make_shared<const InlineCode>(std::move(code));
        return n;
    }
    Node* read_at(Node* address, Type16 type, bool is_volatile) {
        if (!is_near32(address)) return trees_.load(address, type, is_volatile);
        std::vector<std::uint8_t> bytes{0x66, 0x5A};                                                     // pop edx
        if (size_of(type) == 1) bytes.insert(bytes.end(), {0x67, 0x8A, 0x02});                          // mov al,[edx]
        else bytes.insert(bytes.end(), {0x67, 0x8B, 0x02});                                             // mov ax,[edx]
        if (size_of(type) == 4) bytes.insert(bytes.end(), {0x67, 0x8B, 0x52, 0x02});                    // mov dx,[edx+2]
        return behind_near32(type, {address}, std::move(bytes));
    }
    // (the piece of code leaves the value where a function gives it)
    Node* put_at(Node* address, Type16 type, Node* value, bool is_volatile) {
        if (!is_near32(address)) return trees_.store(address, type, value, is_volatile);
        std::vector<std::uint8_t> bytes{0x66, 0x5A, 0x58};                                              // pop edx / pop ax
        if (size_of(type) == 1) bytes.insert(bytes.end(), {0x67, 0x88, 0x02});                          // mov [edx],al
        else bytes.insert(bytes.end(), {0x67, 0x89, 0x02});                                             // mov [edx],ax
        if (size_of(type) == 4) bytes.insert(bytes.end(), {0x59, 0x67, 0x89, 0x4A, 0x02, 0x8B, 0xD1});  // pop cx / mov [edx+2],cx / mov dx,cx
        return behind_near32(type, {address, cast(value, type)}, std::move(bytes));
    }
    Node* add_to_address(Node* address, Node* by) {
        if (address->op == Op::Comma) return trees_.after(address->a, add_to_address(address->b, by));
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
        Node* const n = make(Op::Add, address->type, address, cast(by, is_near32(address) ? Type16::U32 : address_word()));
        n->of_address = true;
        return n;
    }
    // A number of elements as a number of bytes.
    Node* elements(const Expression* count, QualifiedType of) {
        Node* const n = cast(narrow(count), word());
        const int size = bytes_of(of);
        if (n->op == Op::Constant) return constant(word(), static_cast<std::uint64_t>(static_cast<std::int64_t>(n->value) * size));
        return size == 1 ? n : make(Op::Mul, word(), n, constant(word(), static_cast<std::uint64_t>(size)));
    }

    // A huge pointer moved by a number of elements.
    Node* huge_elements(const Expression* count, QualifiedType of) {
        Node* const n = cast(narrow(count), Type16::I32);
        const int size = bytes_of(of);
        if (n->op == Op::Constant) return f_.constant(Type16::I32, n->value * size);
        return size == 1 ? n : make(Op::Mul, Type16::I32, n, f_.constant(Type16::I32, size));
    }
    // (64 KB further on, the segment is one more shifted left by a number the library's name has for its address)
    Node* moved_huge(Node* pointer, Node* by) {
        if (const auto step = trees_.small_step(*by)) return trees_.stepped_huge(cast(pointer, Type16::Far), *step, routine("__AHINCR"));
        return trees_.moved_huge(cast(pointer, Type16::Far), cast(by, Type16::I32), routine("__AHSHIFT"));
    }
    // The huge pointer at the address moved; its new value, or the old one.
    Node* huge_changed(Type16 type, bool is_volatile_place, Node* at, bool old_value, Node* by) {
        const auto step = trees_.small_step(*by);
        if (step && !is_volatile_place) return trees_.step_huge_at(at, type, *step, routine("__AHINCR"), old_value);
        return changed(type, is_volatile_place, at, old_value, [&](Node* now) { return moved_huge(now, by); });
    }
    // A floating number: 0 and 1 the 8087 has itself, any other is among the constants.
    Node* float_number(Type16 type, double v) { return float_number(type, Real(v)); }
    Node* float_number(Type16 type, const Real& exact) {
        const Real v = type == Type16::F32 ? Real(static_cast<double>(exact.to_float())) : type == Type16::F64 ? Real(exact.to_double()) : exact;
        const bool is_one = v == Real(1.0);
        if (f_.floats != codegen16::FloatCode::Calls && (is_one || (v.is_zero() && !v.is_negative()))) return f_.constant(type, is_one ? 1 : 0);
        Symbol s;
        s.kind = Symbol::Kind::Number;
        s.number = v;
        s.size = size_of(type);
        Node* const n = f_.make(Op::GlobalAddress, Type16::U16);
        n->symbol = symbol(s);
        return trees_.load(n, type);
    }
    // Whether it is not 0: a floating value has no operator for that.
    Node* test(Node* v) {
        if (!codegen16::is_float(v->type)) return v;
        Node* const n = make(Op::Compare, word(), v, float_number(v->type, 0));
        n->relation = Relation::NotEqual;
        return n;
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
    Node* near_if_so(Node* at) {
        if (entry_stack_ >= 0 && at->op == Op::MakeFar && at->a->op == Op::SegmentRegister && at->a->value == kSS)
            if (Node* const n = at_entry(at->b)) return n;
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
    // Where the return address is, as an address in the stack's segment: a parameter of no name whose place that is.
    Node* entry_stack() {
        if (entry_stack_ < 0) {
            Local l;
            l.type = Type16::Void;
            l.is_record = true;
            l.is_volatile = true;
            l.has_address = true;
            l.parameter = true;
            l.offset = far_ ? -4 : -2;
            f_.locals.push_back(l);
            entry_stack_ = static_cast<int>(f_.locals.size()) - 1;
        }
        return place_of(entry_stack_, 0);
    }
    // That address with numbers added to it, as one place in the frame; a null pointer: `n` is something else.
    Node* at_entry(const Node* n) {
        if (size_of(n->type) != 2) return nullptr;
        if (n->op == Op::LocalAddress) return n->local == entry_stack_ ? further(n, 0) : nullptr;
        if (n->op == Op::Cast) return at_entry(n->a->op == Op::MakeFar ? n->a->b : n->a);
        if (n->op != Op::Add && n->op != Op::Sub) return nullptr;
        const auto moved = [&](const Node* from, const Node* number) -> Node* {
            while (number->op == Op::Cast && size_of(number->type) == 2) number = number->a;
            Node* const at = number->op == Op::Constant ? at_entry(from) : nullptr;
            if (at != nullptr) at->value = static_cast<std::int16_t>(n->op == Op::Add ? at->value + number->value : at->value - number->value);
            return at;
        };
        if (Node* const at = moved(n->a, n->b)) return at;
        return n->op == Op::Add ? moved(n->b, n->a) : nullptr;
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
            // (among the code of another segment than this function's; of a common one the linker may keep another file's)
            const bool is_elsewhere = in_code && (v->attributes.is_common || (!target_.is_rebuild && v->code_segment != function_.segment && (v->code_segment != nullptr || !v->is_local)));
            const bool is_far = is_elsewhere || front::is_far(unit_, *v);
            Node* const n = f_.make(Op::GlobalAddress, is_far ? Type16::Far : address_word());
            n->symbol = symbol(v);
            return in_code && !is_elsewhere ? make(Op::MakeFar, Type16::Far, segment_register(kCS), n) : n;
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
            Node* const at = m->through_pointer ? led_to(m->object) : near_if_so(record_address(m->object));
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
    codegen16::BitField place_of_bits(const FieldDeclaration& f) const {
        const Type16 unit = type_of(f.type.type);
        return {unit, static_cast<int>(f.bit_offset), static_cast<int>(f.bit_width), codegen16::is_signed(unit)};
    }
    Node* bits_read(const FieldDeclaration& f, const Expression* e) {
        const Type16 type = type_of(f.type.type);
        if (target_.is_16()) {
            Node* first = nullptr;
            Node* const at = trees_.without_comma(address(e), first);
            if (is_near32(at)) throw NotTaken("a bit field behind a __near32 pointer");
            return trees_.after(first, trees_.field(at, place_of_bits(f), e->type.qualifiers.is_volatile));
        }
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

    // 16 bits: a bit field worked on; its value is the old or the new one.
    template <class Work>
    Node* bits_changed(const FieldDeclaration& f, const Expression* e, bool old_value, const Work& work) {
        const bool is_volatile_field = e->type.qualifiers.is_volatile;
        Node* first = nullptr;
        Node* const at = trees_.steady(trees_.without_comma(address(e), first), first);
        Node* now = trees_.field(trees_.clone(at), place_of_bits(f), is_volatile_field);
        if (old_value) now = trees_.kept(now, first);
        Node* const put = trees_.put_field(at, place_of_bits(f), work(now), is_volatile_field);
        if (!old_value) return trees_.after(first, put);
        return trees_.after(trees_.after(first, put), trees_.clone(now));
    }

    // ---- records
    static const Expression* without_value(const Expression* e) {
        for (;;) {
            const auto* c = as<CastExpression>(e);
            if (c == nullptr || (c->cast != CastKind::LvalueToValue && c->cast != CastKind::Qualifiers)) return e;
            e = c->operand;
        }
    }
    // Where a record that is used as a value is: one that is no place of its own too.
    Node* record_address(const Expression* e) {
        const Expression* const of = without_value(e);
        if (!target_.is_16() || !of->type->is_class()) return address(e);
        switch (of->kind) {
        case ExpressionKind::Call: return record_of_call(static_cast<const CallExpression*>(of));
        case ExpressionKind::Binary: {
            const auto* b = static_cast<const BinaryExpression*>(of);
            Node* const first = value(b->left, false);
            Node* const second = record_address(b->right);
            return make(Op::Comma, second->type, first, second);
        }
        case ExpressionKind::Assign: {      // (what it was given, where it is now)
            const auto* a = static_cast<const AssignExpression*>(of);
            Node* first = nullptr;
            Node* const to = trees_.steady(trees_.without_comma(record_address(a->to), first), first);
            first = trees_.after(first, record_put(trees_.clone(to), is_whole_variable(a->to), a->value, a->to->type.qualifiers.is_volatile));
            return make(Op::Comma, to->type, first, to);
        }
        case ExpressionKind::Conditional: {
            const auto* c = static_cast<const ConditionalExpression*>(of);
            Node* const which = test(value(c->test));
            Node* b = record_address(c->then);
            Node* o = record_address(c->otherwise);
            // (one of the two may be in the stack's segment, or both somewhere else)
            if (b->type == Type16::Far || o->type == Type16::Far || (f_.floating_stack && (starts_in_frame(b) || starts_in_frame(o)))) {
                b = cast(b, Type16::Far);
                o = cast(o, Type16::Far);
            }
            Node* const n = make(Op::Choose, b->type, which, b);
            n->c = o;
            return n;
        }
        default: return address(of);
        }
    }
    // An address that nothing has to be called for, or chosen.
    Node* record_place(Node* at, Node*& first) {
        if (!target_.is_16()) return at;
        at = trees_.without_comma(at, first);
        if (is_near32(at)) throw NotTaken("a record behind a __near32 pointer");
        return changes(at) || at->op == Op::Choose ? trees_.kept(at, first) : at;
    }
    Node* record_of_call(const CallExpression* c) {
        Answer answer;
        Node* n = call_made(c, true, &answer);
        if (answer.how == Given::InStorage) return n;
        if (answer.how == Given::InRegisters) {
            answer.place = trees_.record_variable(bytes_of(c->type));
            n = make(Op::Assign, n->type, answer.place, n);
        }
        return make(Op::Comma, Type16::U16, n, place_of(answer.place->local, 0));
    }
    // The record that is `from` put at `to`.
    Node* record_put(Node* to, bool to_whole, const Expression* from, bool is_volatile_place) {
        const int size = bytes_of(from->type);
        const Expression* const of = without_value(from);
        const bool is_volatile_record = is_volatile_place || of->type.qualifiers.is_volatile;
        Node* before = nullptr;
        Node* source = nullptr;
        if (const auto* c = as<CallExpression>(of); c != nullptr && to->op != Op::Comma && target_.is_16()) {
            Answer answer;
            Node* const n = call_made(c, true, &answer);
            if (answer.how == Given::InRegisters) return make(Op::Assign, n->type, to, n);
            source = n;
            if (answer.how == Given::InPlace) {
                before = n;
                source = place_of(answer.place->local, 0);
            }
        } else {
            source = record_address(from);
        }
        Node* first = nullptr;
        // (what is moved as a number needs each address once)
        const auto is_simple = [](const Node* n) { return n->op != Op::Comma && n->op != Op::Choose; };
        if (target_.is_16() && ((size != 1 && size != 2 && size != 4) || !is_simple(to) || !is_simple(source))) {
            to = record_place(to, first);
            source = record_place(source, first);
        }
        return trees_.after(before, trees_.after(first, record_moved(to, source, size, to_whole && is_whole_variable(from), is_volatile_record)));
    }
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
        // One that is as wide as a number is moved as one.
        if (size == 1 || size == 2 || size == 4) return assigned(type_of_size(size), to, from);
        // Two near variables of 8 bytes and less are moved a piece at a time, when speed is wanted.
        const auto in_data = [&](const Node* n) { return n->type != Type16::Far && (n->op == Op::GlobalAddress || (n->op == Op::LocalAddress && !f_.floating_stack)); };
        if (!f_.quick && !f_.favour_size && size <= 8 && both_whole && in_data(to) && in_data(from)) {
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
    Node* argument_object(const ArgumentObjectExpression* e) {
        if (!target_.is_16()) throw NotTaken("an object made among the arguments");
        Node* const to = address(e->where);
        Node* const make_it = value(e->make, false);
        Node* const n = make(Op::MakeArgument, Type16::Void, to, make_it);
        // (what the generator puts there is the offset)
        if (type_of(e->where->type.type) == Type16::Far) n->b = make(Op::Comma, make_it->type, put_at(further(to, 2), Type16::U16, segment_register(kSS), true), make_it);
        n->value = bytes_of(e->type);
        n->is_volatile = true;
        return n;
    }
    Node* record_argument(const Expression* e) {
        if (const auto* made = as<ArgumentObjectExpression>(e)) return argument_object(made);
        const int size = bytes_of(e->type);
        Node* first = nullptr;
        Node* const from = record_place(record_address(e), first);
        const auto* c = as<CastExpression>(e);
        const bool is_volatile_record = c != nullptr && c->operand->type.qualifiers.is_volatile;
        if (size <= 2) return trees_.after(first, load(from, size == 1 ? Type16::U8 : Type16::U16, is_volatile_record));
        // (what is to be done for it is done where it stands among the arguments: Microsoft C 8 works them out in the order it pushes them)
        Node* const n = make(Op::Record, Type16::Void, trees_.after(first, from));
        n->value = size;
        n->is_volatile = is_volatile_record;
        return n;
    }

    // ---- expressions
    static bool works_on_low_bits(Op op) { return op == Op::Add || op == Op::Sub || op == Op::And || op == Op::Or || op == Op::Xor || op == Op::Shl; }

    // What is at the address read, worked on and put back; its value is the old or the new one.
    template <class Work>
    Node* changed(Type16 type, bool is_volatile_place, Node* at, bool old_value, const Work& work) {
        Node* first = nullptr;
        at = trees_.steady(trees_.without_comma(at, first), first);
        Node* now = read_at(trees_.clone(at), type, is_volatile_place);
        if (old_value) now = trees_.kept(now, first);
        Node* const put = put_at(at, type, work(now), is_volatile_place);
        if (!old_value) return trees_.after(first, put);
        return trees_.after(trees_.after(first, put), trees_.clone(now));
    }
    // At the address: itself `binary` by, worked out as `wide`.
    Node* update(Type16 type, Type16 wide, bool is_volatile_place, Op binary, Node* at, Node* by, bool old_value) {
        const bool shifts = binary == Op::Shl || binary == Op::Shr;
        if (at->op == Op::Comma) return trees_.after(at->a, update(type, wide, is_volatile_place, binary, at->b, by, old_value));
        if (codegen16::is_float(type) || codegen16::is_float(wide) || is_near32(at))
            return changed(type, is_volatile_place, at, old_value, [&](Node* now) { return cast(make(binary, wide, cast(now, wide), cast(by, shifts ? address_word() : wide)), type); });
        if (works_on_low_bits(binary) || (binary == Op::Shr && size_of(type) >= size_of(wide)) || binary == Op::Shr || (size_of(type) == 4 && type == wide)) {
            if (type == Type16::Far && binary != Op::Add && binary != Op::Sub) throw NotTaken("a change of a far pointer");
            Node* const n = make(Op::Update, type, at, cast(by, shifts || type == Type16::Far ? address_word() : type));
            n->binary = binary;
            n->old_value = old_value;
            n->is_volatile = is_volatile_place;
            return n;
        }
        if (f_.quick) {
            Node* const n = make(Op::Update, type, at, cast(by, wide));
            n->binary = binary;
            n->old_value = old_value;
            return n;
        }
        if (old_value) {
            if (!target_.is_16()) throw NotTaken("a change in place");
            return changed(type, is_volatile_place, at, true, [&](Node* now) { return cast(make(binary, wide, cast(now, wide), cast(by, wide)), type); });
        }
        Node* first = nullptr;
        if (changes(at)) at = kept_in_variable(at, first);
        Node* const v = make(binary, wide, cast(load(at, type, is_volatile_place), wide), cast(by, shifts ? address_word() : wide));
        v->in_place = first == nullptr && !is_volatile_place;
        Node* const n = make(Op::Assign, type, at, cast(v, type));
        n->is_volatile = is_volatile_place;
        return first == nullptr ? n : make(Op::Comma, type, first, n);
    }

    // A place whose value nobody wants, `n;` or `"text";` or `*rows;`: only what is worked out to find it is left, but what is volatile is read.
    // Null: an operator, which has its own way.
    Node* unwanted_place(const Expression* e) {
        switch (e->kind) {
        case ExpressionKind::Text: return constant(Type16::U16, 0);
        case ExpressionKind::Reference: case ExpressionKind::Member: break;
        case ExpressionKind::Unary:
            if (static_cast<const UnaryExpression*>(e)->op == UnaryOperator::Dereference) break;
            return nullptr;
        default: return nullptr;
        }
        if (e->type.qualifiers.is_volatile && e->type->is_scalar()) {
            if (const FieldDeclaration* f = bit_field(e)) return bits_read(*f, e);
            return load(address(e), type_of(e->type.type), true);
        }
        return e->kind == ExpressionKind::Reference ? constant(Type16::U16, 0) : address(e);
    }
    // ---- 16 bits: numbers of 8 bytes. Microsoft C 8 has none; C made from machine code has, for what `mul` gives and `div` takes. They are
    // worked out in 4 bytes, where only the low half is asked for or the high one is known, else as two halves (codegen16/wide_numbers.hpp).
    bool is_wide(const Type* t) const { return target_.is_16() && t->is_integer() && types_.size_of(t) == 8; }
    bool is_wide(const Expression* e) const { return is_wide(e->type.type); }
    // How many of the low bits a number has at most, the others being 0; 64: it may be negative, or nothing is known.
    int bits_of(const Expression* e) const {
        if (!e->type->is_integer()) return 64;
        const int all = static_cast<int>(types_.size_of(e->type)) * 8;
        const bool is_unsigned = types_.is_unsigned(e->type.type);
        const auto at_most = [&](int bits) { return bits <= (is_unsigned ? all : all - 1) ? bits : is_unsigned ? all : 64; };
        const auto number = [](const Expression* n) -> std::optional<int> {
            const auto* i = as<IntegerExpression>(n);
            return i != nullptr && i->value < 64 ? std::optional(static_cast<int>(i->value)) : std::nullopt;
        };
        if (const auto* i = as<IntegerExpression>(e)) return at_most(static_cast<int>(std::bit_width(i->value)));
        if (const auto* c = as<CastExpression>(e); c != nullptr && c->cast == CastKind::Integer) return at_most(bits_of(c->operand));
        const auto* b = as<BinaryExpression>(e);
        if (b == nullptr) return at_most(64);
        switch (b->op) {
        case BinaryOperator::And: return at_most(std::min(bits_of(b->left), bits_of(b->right)));
        case BinaryOperator::Or: case BinaryOperator::Xor: return at_most(std::max(bits_of(b->left), bits_of(b->right)));
        case BinaryOperator::Add: return at_most(std::max(bits_of(b->left), bits_of(b->right)) + 1);
        case BinaryOperator::Multiply: return at_most(bits_of(b->left) + bits_of(b->right));
        case BinaryOperator::Divide: return at_most(bits_of(b->right) < 64 || is_unsigned ? bits_of(b->left) : 64);
        case BinaryOperator::Remainder: return at_most(bits_of(b->left) < 64 || is_unsigned ? std::min(bits_of(b->left), bits_of(b->right)) : 64);     // (its sign is that of what is divided)
        case BinaryOperator::ShiftLeft: {
            const auto n = number(b->right);
            return at_most(n ? bits_of(b->left) + *n : 64);
        }
        case BinaryOperator::ShiftRight: {
            const auto n = number(b->right);
            const int bits = bits_of(b->left);
            return at_most(!n || (bits == 64 && !is_unsigned) ? bits : std::max(bits - *n, 0));
        }
        default: return at_most(64);
        }
    }
    Node* low_number(std::uint64_t v) { return constant(Type16::U32, v & 0xFFFFFFFFU); }
    // By how much a number of 8 bytes is shifted; -1: by a variable.
    static int wide_count(const BinaryExpression* b) {
        const auto* n = as<IntegerExpression>(b->right);
        return n == nullptr ? -1 : static_cast<int>(n->value & 63);
    }
    Node* shifted_half(Op op, Type16 type, Node* half, int by) { return by == 0 ? half : cast(make(op, type, cast(half, type), constant(Type16::U16, static_cast<std::uint64_t>(by))), Type16::U32); }
    // Whether both halves are had from the same places without more work than for one: they may be worked out one after the other, unless that
    // changes something, or reads something volatile twice.
    bool has_plain_halves(const Expression* e) const {
        if (!is_wide(e)) return e->type->is_integer();
        if (e->kind == ExpressionKind::Integer) return true;
        if (const auto* c = as<CastExpression>(e)) {
            if (c->cast == CastKind::LvalueToValue) return bit_field(c->operand) == nullptr;
            return (c->cast == CastKind::Integer || c->cast == CastKind::Qualifiers) && has_plain_halves(c->operand);
        }
        const auto* b = as<BinaryExpression>(e);
        if (b == nullptr) return false;
        switch (b->op) {
        case BinaryOperator::And: case BinaryOperator::Or: case BinaryOperator::Xor: return has_plain_halves(b->left) && has_plain_halves(b->right);
        case BinaryOperator::ShiftLeft: case BinaryOperator::ShiftRight: return wide_count(b) >= 0 && has_plain_halves(b->left);
        default: return false;
        }
    }
    static bool may_be_worked_out_twice(const Node* a, const Node* b) {
        return a->op == Op::Constant || b->op == Op::Constant || !(changes(a) || changes(b) || is_volatile(a) || is_volatile(b));
    }
    // One half of a number that is worked out as a whole.
    Node* wide_half(const Expression* e, bool is_high) {
        Node* first = nullptr;
        const Wide w = wide_worked(e, first);
        return trees_.after(first, is_high ? w.high : w.low);
    }
    // The low half.
    Node* wide_low(const Expression* e) {
        if (!is_wide(e)) {
            const Type16 type = type_of(e->type.type);
            Node* const n = value(e);
            return cast(cast(n, codegen16::is_signed(type) ? Type16::I32 : Type16::U32), Type16::U32);
        }
        if (const auto* i = as<IntegerExpression>(e)) return low_number(i->value);
        if (const auto* c = as<CastExpression>(e)) {
            switch (c->cast) {
            case CastKind::LvalueToValue:
                if (bit_field(c->operand) != nullptr) throw NotTaken("a bit field of 8 bytes");
                return load(address(c->operand), Type16::U32, c->operand->type.qualifiers.is_volatile);
            case CastKind::Integer: case CastKind::Qualifiers: case CastKind::PointerToInteger: return wide_low(c->operand);
            default: break;
            }
        }
        if (const auto* u = as<UnaryExpression>(e)) {
            if (u->op == UnaryOperator::Minus) return make(Op::Negate, Type16::U32, wide_low(u->operand));
            if (u->op == UnaryOperator::Complement) return make(Op::Complement, Type16::U32, wide_low(u->operand));
        }
        if (const auto* c = as<ConditionalExpression>(e)) {
            Node* const n = make(Op::Choose, Type16::U32, truth(c->test), nullptr);
            n->b = wide_low(c->then);
            n->c = wide_low(c->otherwise);
            return n;
        }
        if (const auto* b = as<BinaryExpression>(e)) {
            switch (b->op) {
            case BinaryOperator::Comma: {
                Node* const first = value(b->left, false);
                return make(Op::Comma, Type16::U32, first, wide_low(b->right));
            }
            case BinaryOperator::Add: case BinaryOperator::Subtract: case BinaryOperator::Multiply: case BinaryOperator::And: case BinaryOperator::Or: case BinaryOperator::Xor: {
                // (a mask of all the low bits does nothing to them)
                if (const auto* mask = as<IntegerExpression>(b->right); b->op == BinaryOperator::And && mask != nullptr && (mask->value & 0xFFFFFFFFU) == 0xFFFFFFFFU) return wide_low(b->left);
                Node* const left = wide_low(b->left);
                return make(binary_of(b->op), Type16::U32, left, wide_low(b->right));
            }
            case BinaryOperator::Divide: case BinaryOperator::Remainder: {
                if (bits_of(b->left) > 32 || bits_of(b->right) > 32) break;
                Node* const left = wide_low(b->left);
                return make(binary_of(b->op), Type16::U32, left, wide_low(b->right));
            }
            case BinaryOperator::ShiftLeft: {
                const int by = wide_count(b);
                if (by < 0) break;
                Node* const low = wide_low(b->left);
                if (by < 32) return shifted_half(Op::Shl, Type16::U32, low, by);
                if (changes(low) || is_volatile(low)) break;
                return low_number(0);
            }
            case BinaryOperator::ShiftRight: {
                const int by = wide_count(b);
                if (by < 0 || (by != 0 && !has_plain_halves(b->left))) break;
                if (by >= 32) {
                    if (bits_of(b->left) <= 32) break;
                    return shifted_half(Op::Shr, types_.is_unsigned(b->type.type) ? Type16::U32 : Type16::I32, wide_high(b->left), by - 32);
                }
                Node* const low = shifted_half(Op::Shr, Type16::U32, wide_low(b->left), by);
                if (by == 0 || bits_of(b->left) <= 32) return low;
                Node* const high = shifted_half(Op::Shl, Type16::U32, wide_high(b->left), 32 - by);
                if (!may_be_worked_out_twice(low, high)) break;
                return make(Op::Or, Type16::U32, low, high);
            }
            default: break;
            }
        }
        return wide_half(e, false);
    }
    // The high half, of what has_plain_halves.
    Node* wide_high(const Expression* e) {
        if (bits_of(e) <= 32) return low_number(0);
        if (const auto* i = as<IntegerExpression>(e)) return low_number(i->value >> 32);
        if (!is_wide(e)) {      // (its sign)
            return shifted_half(Op::Shr, Type16::I32, cast(value(e), Type16::I32), 31);
        }
        if (const auto* c = as<CastExpression>(e)) {
            if (c->cast == CastKind::LvalueToValue) return load(add_to_address(address(c->operand), constant(word(), 4)), Type16::U32, c->operand->type.qualifiers.is_volatile);
            if (c->cast == CastKind::Integer || c->cast == CastKind::Qualifiers) return wide_high(c->operand);
        }
        if (const auto* b = as<BinaryExpression>(e)) {
            const bool is_unsigned = types_.is_unsigned(b->type.type);
            switch (b->op) {
            case BinaryOperator::And: case BinaryOperator::Or: case BinaryOperator::Xor: {
                Node* const left = wide_high(b->left);
                return make(binary_of(b->op), Type16::U32, left, wide_high(b->right));
            }
            case BinaryOperator::ShiftRight:
                if (const int by = wide_count(b); by < 32) return shifted_half(Op::Shr, is_unsigned ? Type16::U32 : Type16::I32, wide_high(b->left), by);
                else if (is_unsigned) return low_number(0);
                return shifted_half(Op::Shr, Type16::I32, wide_high(b->left), 31);
            case BinaryOperator::ShiftLeft: {
                const int by = wide_count(b);
                if (by >= 32) return shifted_half(Op::Shl, Type16::U32, wide_low(b->left), by - 32);
                Node* const high = shifted_half(Op::Shl, Type16::U32, wide_high(b->left), by);
                if (by == 0) return high;
                Node* const low = shifted_half(Op::Shr, Type16::U32, wide_low(b->left), 32 - by);
                if (!may_be_worked_out_twice(low, high)) break;
                return make(Op::Or, Type16::U32, high, low);
            }
            default: break;
            }
        }
        return wide_half(e, true);
    }
    // Both halves put at the address: worked out before either is there, for it may be read on the way.
    Node* wide_put(Node* at, const Expression* e, bool is_volatile_place) {
        Node* first = nullptr;
        at = trees_.steady(trees_.without_comma(at, first), first);
        if (has_plain_halves(e)) {
            Node* const high = wide_high(e);
            Node* const low = wide_low(e);
            if (may_be_worked_out_twice(low, high)) return wide_stored(at, {low, high}, is_volatile_place, first);
        }
        const Wide w = wide(e, first);
        return wide_stored(at, w, is_volatile_place, first);
    }
    Node* wide_stored(Node* at, Wide w, bool is_volatile_place, Node* first) {
        if (w.high->op != Op::Constant) w.low = trees_.kept(w.low, first);
        Node* const upper = put_at(add_to_address(trees_.clone(at), constant(word(), 4)), Type16::U32, w.high, is_volatile_place);
        Node* const lower = put_at(at, Type16::U32, w.low, is_volatile_place);
        return trees_.after(first, w.high->op == Op::Constant ? make(Op::Comma, Type16::U32, lower, upper) : make(Op::Comma, Type16::U32, upper, lower));
    }
    // The number as two halves, each of which may be asked for again; `first` gets what is to be done before. What is no number of 8 bytes is made one.
    Wide wide(const Expression* e, Node*& first) {
        if (!is_wide(e)) {
            Node* const n = value(e);
            if (codegen16::is_float(n->type)) return wides_.from_float(n, first);
            return wides_.widened(n, !types_.is_unsigned(e->type.type) && codegen16::is_signed(n->type), first);
        }
        if (bits_of(e) > 32) return wide_worked(e, first);
        Node* const low = wide_low(e);
        return {stays_the_same(low) ? low : trees_.kept(low, first), low_number(0)};
    }
    Wide wide_at(Node* at, bool is_volatile_place, Node*& first) {
        Node* const low = trees_.kept(load(trees_.clone(at), Type16::U32, is_volatile_place), first);
        return {low, trees_.kept(load(add_to_address(trees_.clone(at), constant(word(), 4)), Type16::U32, is_volatile_place), first)};
    }
    Wide wide_worked(const Expression* e, Node*& first) {
        const bool with_sign = !types_.is_unsigned(e->type.type);
        if (const auto* i = as<IntegerExpression>(e)) return wides_.constant(i->value);
        if (const auto* a = as<AssignExpression>(e)) return wide_assigned(a, first);
        if (const auto* c = as<CastExpression>(e)) {
            if (c->cast == CastKind::LvalueToValue) {
                if (bit_field(c->operand) != nullptr) throw NotTaken("a bit field of 8 bytes");
                return wide_at(trees_.steady(trees_.without_comma(address(c->operand), first), first), c->operand->type.qualifiers.is_volatile, first);
            }
            return wide(c->operand, first);
        }
        if (const auto* u = as<UnaryExpression>(e)) {
            switch (u->op) {
            case UnaryOperator::Plus: return wide(u->operand, first);
            case UnaryOperator::Minus: return wides_.negate(wide(u->operand, first), first);
            case UnaryOperator::Complement: return wides_.complement(wide(u->operand, first));
            case UnaryOperator::PreIncrement: case UnaryOperator::PostIncrement: case UnaryOperator::PreDecrement: case UnaryOperator::PostDecrement: {
                const bool adds = u->op == UnaryOperator::PreIncrement || u->op == UnaryOperator::PostIncrement;
                const bool is_volatile_place = u->operand->type.qualifiers.is_volatile;
                Node* const at = trees_.steady(trees_.without_comma(address(u->operand), first), first);
                const Wide now = wide_at(at, is_volatile_place, first);
                const Wide then = adds ? wides_.add(wides_.clone(now), wides_.constant(1), first) : wides_.subtract(wides_.clone(now), wides_.constant(1), first);
                first = wide_stored(at, wides_.clone(then), is_volatile_place, first);
                return u->op == UnaryOperator::PostIncrement || u->op == UnaryOperator::PostDecrement ? now : then;
            }
            default: throw NotTaken("a number of 8 bytes made in another way");
            }
        }
        if (const auto* c = as<ConditionalExpression>(e)) {
            Node* const test = truth(c->test);
            WideNumbers::Way then, otherwise;
            then.value = wide(c->then, then.first);
            otherwise.value = wide(c->otherwise, otherwise.first);
            return wides_.choose(test, then, otherwise, first);
        }
        if (const auto* b = as<BinaryExpression>(e)) {
            if (b->op == BinaryOperator::Comma) {
                first = trees_.after(first, value(b->left, false));
                return wide(b->right, first);
            }
            const Wide left = wide(b->left, first);
            if (b->op == BinaryOperator::ShiftLeft || b->op == BinaryOperator::ShiftRight) return wide_shifted(b->op, left, with_sign, b->right, first);
            return wide_made(b->op, left, wide(b->right, first), with_sign && (bits_of(b->left) == 64 || bits_of(b->right) == 64), first);
        }
        // (of a record that a function gives)
        if (e->kind == ExpressionKind::Member && bit_field(e) == nullptr) return wide_at(trees_.steady(trees_.without_comma(address(e), first), first), false, first);
        if (const auto* c = as<CallExpression>(e)) return wide_at(trees_.steady(trees_.without_comma(record_of_call(c), first), first), false, first);
        throw NotTaken("a number of 8 bytes made in another way");
    }
    Wide wide_shifted(BinaryOperator op, const Wide& a, bool with_sign, const Expression* by, Node*& first) {
        Node* const count = cast(narrow(by), Type16::U16);
        return wides_.shift(binary_of(op), a, with_sign, count, first);
    }
    Wide wide_made(BinaryOperator op, const Wide& a, const Wide& b, bool with_sign, Node*& first) {
        switch (op) {
        case BinaryOperator::Add: return wides_.add(a, b, first);
        case BinaryOperator::Subtract: return wides_.subtract(a, b, first);
        case BinaryOperator::And: case BinaryOperator::Or: case BinaryOperator::Xor: return wides_.bits(binary_of(op), a, b);
        case BinaryOperator::Multiply: return wides_.multiply(a, b, first);
        case BinaryOperator::Divide: case BinaryOperator::Remainder: return wides_.divide(a, b, with_sign, op == BinaryOperator::Remainder, first);
        default: throw NotTaken("an operator of another kind");
        }
    }
    // What an assignment to a number of 8 bytes gives.
    Wide wide_assigned(const AssignExpression* a, Node*& first) {
        if (bit_field(a->to) != nullptr) throw NotTaken("a bit field of 8 bytes");
        const bool is_volatile_place = a->to->type.qualifiers.is_volatile;
        Node* const at = trees_.steady(trees_.without_comma(address(a->to), first), first);
        const Wide made = a->has_operator ? wide_changed(a, at, first) : wide(a->value, first);
        const Wide w = wides_.kept(made, first);
        first = wide_stored(at, wides_.clone(w), is_volatile_place, first);
        return w;
    }
    // What is at the address, itself op= the value, as a number of 8 bytes.
    Wide wide_changed(const AssignExpression* a, Node* at, Node*& first) {
        const bool is_volatile_place = a->to->type.qualifiers.is_volatile, with_sign = !types_.is_unsigned(a->to->type.type);
        const Type* const as_type = a->worked_out_as;
        const auto now = [&]() -> Wide {
            if (is_wide(a->to)) return wide_at(at, is_volatile_place, first);
            const FieldDeclaration* const f = bit_field(a->to);
            Node* const n = f != nullptr ? trees_.field(trees_.clone(at), place_of_bits(*f), is_volatile_place) : load(trees_.clone(at), type_of(a->to->type.type), is_volatile_place);
            return codegen16::is_float(n->type) ? wides_.from_float(n, first) : wides_.widened(trees_.kept(n, first), with_sign, first);
        };
        if (as_type->is_floating()) {
            const Type16 type = type_of(as_type);
            Node* const by = trees_.kept(cast(value(a->value), type), first);
            Node* const old = wides_.to_float(now(), with_sign, type, first);
            return wides_.from_float(make(binary_of(a->op), type, old, by), first);
        }
        if (a->op == BinaryOperator::ShiftLeft || a->op == BinaryOperator::ShiftRight) {
            const Wide old = now();
            return wide_shifted(a->op, old, with_sign, a->value, first);
        }
        const Wide by = wide(a->value, first);
        const Wide old = now();
        return wide_made(a->op, old, by, !types_.is_unsigned(as_type), first);
    }
    // A number of 8 bytes as a floating one.
    Node* wide_as_float(const Expression* e, Type16 type) {
        Node* first = nullptr;
        const Wide w = wide(e, first);
        Node* const n = wides_.to_float(w, !types_.is_unsigned(e->type.type), type, first);
        return trees_.after(first, n);
    }
    // The value where 4 bytes and less are asked for: of a number of 8 bytes the low half.
    Node* narrow(const Expression* e) { return is_wide(e) ? wide_low(e) : value(e); }
    // Whether it is not 0.
    Node* truth(const Expression* e) {
        if (!is_wide(e) || bits_of(e) <= 32) return test(value(e));
        Node* first = nullptr;
        const Wide w = wide(e, first);
        return trees_.after(first, wides_.is_set(w));
    }
    Node* wide_compared(const BinaryExpression* b, Relation relation) {
        Node* first = nullptr;
        const Wide left = wide(b->left, first);
        const Wide right = wide(b->right, first);
        return trees_.after(first, wides_.compare(relation, left, right, !types_.is_unsigned(b->left->type.type)));
    }
    // The address of a new variable that has the number.
    Node* wide_in_variable(const Expression* e, Node*& first) {
        Node* const at = trees_.record_variable(8);
        first = trees_.after(first, wide_put(trees_.clone(at), e, false));
        return at;
    }
    // An argument of 8 bytes is pushed as a record of that size is.
    Node* wide_argument(const Expression* e) {
        Node* first = nullptr;
        Node* const at = wide_in_variable(e, first);
        Node* const n = make(Op::Record, Type16::Void, trees_.after(first, at));
        n->value = 8;
        return n;
    }

    Node* value(const Expression* e, bool is_used = true) {
        if (target_.is_16() && e->type->is_class()) {
            const auto* a = as<AssignExpression>(e);
            return a != nullptr && !is_used ? assign_value(a, false) : record_address(e);
        }
        if (is_wide(e)) {
            if (const auto* a = as<AssignExpression>(e); a != nullptr && !is_used && !a->has_operator && bit_field(a->to) == nullptr) return wide_put(address(a->to), a->value, a->to->type.qualifiers.is_volatile);
            if (!is_used) {
                Node* first = nullptr;
                wide_worked(e, first);
                return first != nullptr ? first : constant(Type16::U16, 0);
            }
            if (bits_of(e) > 32) throw NotTaken("a number of 8 bytes");
            return wide_low(e);
        }
        if (!is_used && (e->is_lvalue || e->type->is_function()))
            if (Node* const n = unwanted_place(e)) return n;
        switch (e->kind) {
        case ExpressionKind::Integer: return constant(type_of(e->type.type), static_cast<const IntegerExpression*>(e)->value);
        case ExpressionKind::Floating: return float_number(type_of(e->type.type), static_cast<const FloatingExpression*>(e)->value);
        case ExpressionKind::Cast: return cast_value(static_cast<const CastExpression*>(e), is_used);
        case ExpressionKind::Unary: return unary_value(static_cast<const UnaryExpression*>(e), is_used);
        case ExpressionKind::Binary: return binary_value(static_cast<const BinaryExpression*>(e), is_used);
        case ExpressionKind::Assign: return assign_value(static_cast<const AssignExpression*>(e), is_used);
        case ExpressionKind::Conditional: {
            const auto* c = static_cast<const ConditionalExpression*>(e);
            const Type16 type = type_of(e->type.type);
            Node* const n = make(Op::Choose, type, truth(c->test), nullptr);
            n->b = cast(value(c->then, is_used), type);
            n->c = cast(value(c->otherwise, is_used), type);
            return n;
        }
        case ExpressionKind::Call: return call(static_cast<const CallExpression*>(e), is_used);
        case ExpressionKind::Member:        // (of a record that is no place: `f().a`)
            if (const FieldDeclaration* f = bit_field(e)) return bits_read(*f, e);
            return load(address(e), type_of(e->type.type), false);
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
        default: break;
        }
        throw NotTaken("an expression of another kind");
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
            if (c->operand->type->is_class() && !target_.is_16()) throw NotTaken("a record as a value");
            return value(c->operand, false);
        case CastKind::PointerToInteger:
            if (is_wide(c)) return wide_low(c);
            if (to->kind == TypeKind::Segment) return segment_part(cast(led_to(c->operand), Type16::Far));
            return cast(value(c->operand), type_of(to));
        case CastKind::IntegerToPointer:
            if (c->operand->type->kind == TypeKind::Segment && type_of(to) == Type16::Far) return make(Op::MakeFar, Type16::Far, value(c->operand), constant(Type16::U16, 0));
            if (type_of(to) == Type16::Far) {       // (a number made as wide first)
                Node* const n = narrow(c->operand);
                if (n->op != Op::Constant && size_of(n->type) < 4) return cast(cast(n, codegen16::is_signed(n->type) ? Type16::I32 : Type16::U32), Type16::Far);
                return cast(n, Type16::Far);
            }
            return cast(narrow(c->operand), type_of(to));
        case CastKind::PointerBased:
            if (!target_.is_16()) return made_based(c->operand, based_of(to));
            if (based_of(to) == nullptr) return cast(led_to(c->operand), type_of(to));
            return cast(value(c->operand), Type16::U16);
        case CastKind::PointerDistance:
            if (is_near32(to)) return cast(cast(value(c->operand), Type16::U16), Type16::U32);      // (an offset in the data segment, as it is)
            if (is_near32(c->operand->type.type)) return cast(cast(value(c->operand), Type16::U16), type_of(to));
            return cast(value(c->operand, is_used), type_of(to));
        case CastKind::Integer:
            if (is_wide(c->operand)) return cast(wide_low(c->operand), type_of(to));
            return cast(value(c->operand, is_used), type_of(to));
        case CastKind::Pointer: case CastKind::NullPointer: case CastKind::Qualifiers: return cast(value(c->operand, is_used), type_of(to));
        case CastKind::IntegerToFloating: case CastKind::FloatingToInteger: case CastKind::Floating:
            if (is_wide(c->operand)) return wide_as_float(c->operand, type_of(to));
            return cast(value(c->operand), type_of(to));
        default: throw NotTaken("a conversion of another kind");
        }
    }

    Node* unary_value(const UnaryExpression* u, bool is_used) {
        const Type16 type = type_of(u->type.type);
        switch (u->op) {
        case UnaryOperator::Plus: return value(u->operand);
        case UnaryOperator::Minus: return make(Op::Negate, type, cast(value(u->operand), type));
        case UnaryOperator::Complement: return make(Op::Complement, type, cast(value(u->operand), type));
        case UnaryOperator::Not: return make(Op::Not, word(), truth(u->operand));
        case UnaryOperator::AddressOf: return cast(address(u->operand), type);
        case UnaryOperator::Dereference: throw NotTaken("a place without its value");
        default: break;
        }
        // ++ and --
        const bool adds = u->op == UnaryOperator::PreIncrement || u->op == UnaryOperator::PostIncrement;
        const bool is_after = u->op == UnaryOperator::PostIncrement || u->op == UnaryOperator::PostDecrement;
        const auto* pointer = as<PointerType>(u->type.type);
        const int by = pointer != nullptr ? bytes_of(pointer->to) : 1;
        if (const FieldDeclaration* f = bit_field(u->operand); f != nullptr && target_.is_16())
            return bits_changed(*f, u->operand, is_after && is_used, [&](Node* now) {
                const Type16 wide = size_of(now->type) == 2 && f->bit_width < 16 ? Type16::I16 : now->type;
                return make(adds ? Op::Add : Op::Sub, wide, cast(now, wide), constant(wide, 1));
            });
        if (const FieldDeclaration* f = bit_field(u->operand)) {
            if (is_used) throw NotTaken("the value of a bit field that is given one");
            return bits_written(*f, u->operand, make(adds ? Op::Add : Op::Sub, type, bits_read(*f, u->operand), constant(type, 1)), false);
        }
        const bool is_volatile_place = u->operand->type.qualifiers.is_volatile;
        if (is_huge(u->type.type)) {
            Node* const at = address(u->operand);
            return huge_changed(type, is_volatile_place, at, is_after && is_used, f_.constant(Type16::I32, adds ? by : -by));
        }
        if (codegen16::is_float(type)) return update(type, type, is_volatile_place, adds ? Op::Add : Op::Sub, address(u->operand), float_number(type, 1), is_after && is_used);
        return update(type, type, is_volatile_place, adds ? Op::Add : Op::Sub, address(u->operand), constant(word(), static_cast<std::uint64_t>(by)), is_after);
    }

    Node* binary_value(const BinaryExpression* b, bool is_used) {
        if (b->op == BinaryOperator::Comma) {
            Node* const first = value(b->left, false);
            if (b->type->is_class()) throw NotTaken("a record as a value");
            Node* const second = value(b->right, is_used);
            return make(Op::Comma, second->type, first, second);
        }
        if (b->op == BinaryOperator::LogicalAnd || b->op == BinaryOperator::LogicalOr) {
            Node* const left = truth(b->left);
            return make(b->op == BinaryOperator::LogicalAnd ? Op::AndAnd : Op::OrOr, word(), left, truth(b->right));
        }
        if (const auto relation = relation_of(b->op)) {
            if (is_wide(b->left) && (bits_of(b->left) > 32 || bits_of(b->right) > 32)) return wide_compared(b, *relation);
            Type16 type = is_wide(b->left) ? Type16::U32 : type_of(b->left->type.type);
            Node* left = cast(value(b->left), type);
            Node* right = cast(value(b->right), type);
            // Two bytes of one kind are compared as bytes, but not signed ones made unsigned: a byte below 0 is then above every other.
            if (left->op == Op::Cast && right->op == Op::Cast && size_of(left->a->type) == 1 && left->a->type == right->a->type &&
                (!codegen16::is_signed(left->a->type) || codegen16::is_signed(type) || *relation == Relation::Equal || *relation == Relation::NotEqual)) {
                left = left->a;
                right = right->a;
                type = left->type;
            }
            Node* const n = make(Op::Compare, word(), left, right);
            n->relation = *relation;
            if (type == Type16::Far && (is_huge(b->left->type.type) || is_huge(b->right->type.type))) {     // (the segments' order, then the offsets')
                n->a = cast(n->a, Type16::U32);
                n->b = cast(n->b, Type16::U32);
            } else if (type == Type16::Far && *relation != Relation::Equal && *relation != Relation::NotEqual) {     // (their offsets' order)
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
            if (is_huge(p) && !is_in_one_segment(b->left)) {
                Node* const far = huge_elements(b->right, p->to);
                return moved_huge(left, op == Op::Add ? far : far->op == Op::Constant ? f_.constant(Type16::I32, -far->value) : make(Op::Negate, Type16::I32, far));
            }
            if (is_near32(p)) return cast(make(op, type, cast(left, type), cast(huge_elements(b->right, p->to), type)), type);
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
            if (is_huge(b->left->type.type) || is_huge(b->right->type.type)) {     // (a routine of the library tells)
                Node* const n = f_.make(Op::Call, Type16::I32);
                n->a = f_.make(Op::CodeAddress, f_.far_routines ? Type16::Far : Type16::U16);
                n->a->symbol = routine(f_.far_routines ? "__aFahdiff" : "__aNahdiff");
                n->callee_pops = true;
                Node* const left = cast(value(b->left), Type16::Far);
                n->arguments = {left, cast(value(b->right), Type16::Far)};
                const int size = bytes_of(p->to);
                return cast(size == 1 ? n : make(Op::Div, Type16::I32, n, f_.constant(Type16::I32, size)), type);
            }
            const Type16 number = is_near32(p) ? Type16::I32 : word();
            const auto offset = [&](const Expression* e) { return cast(value(e), number); };
            Node* const left = offset(b->left);
            Node* const bytes = make(Op::Sub, number, left, offset(b->right));
            const int size = bytes_of(p->to);
            return cast(size == 1 ? bytes : make(Op::Div, number, bytes, constant(number, static_cast<std::uint64_t>(size))), type);
        }
        const bool shifts = op == Op::Shl || op == Op::Shr;
        Node* const left = cast(value(b->left), type);
        return make(op, type, left, cast(narrow(b->right), shifts ? address_word() : type));
    }

    Node* assign_value(const AssignExpression* a, bool is_used) {
        const bool is_volatile_place = a->to->type.qualifiers.is_volatile;
        if (a->type->is_class()) {
            if (is_used) throw NotTaken("a record as a value");
            return record_put(record_address(a->to), is_whole_variable(a->to), a->value, is_volatile_place);
        }
        const Type16 type = type_of(a->type.type);
        if (const FieldDeclaration* f = bit_field(a->to); f != nullptr && target_.is_16()) {
            if (!a->has_operator) {
                Node* first = nullptr;
                Node* const at = trees_.without_comma(address(a->to), first);
                if (is_near32(at)) throw NotTaken("a bit field behind a __near32 pointer");
                return trees_.after(first, trees_.put_field(at, place_of_bits(*f), value(a->value), is_volatile_place));
            }
            if (is_wide(a->worked_out_as)) {
                Node* first = nullptr;
                Node* const place = trees_.steady(trees_.without_comma(address(a->to), first), first);
                if (is_near32(place)) throw NotTaken("a bit field behind a __near32 pointer");
                const Wide w = wide_changed(a, place, first);
                return trees_.after(first, trees_.put_field(place, place_of_bits(*f), cast(w.low, type), is_volatile_place));
            }
            Node* const by = narrow(a->value);
            const Type16 wide = type_of(a->worked_out_as);
            const Op op = binary_of(a->op);
            return bits_changed(*f, a->to, false, [&](Node* now) { return make(op, wide, cast(now, wide), cast(by, op == Op::Shl || op == Op::Shr ? Type16::U16 : wide)); });
        }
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
            if (is_wide(a->worked_out_as)) {        // (a smaller number, itself op= one of 8 bytes)
                Node* first = nullptr;
                Node* const place = trees_.steady(trees_.without_comma(at, first), first);
                const Wide w = wide_changed(a, place, first);
                Node* const v = codegen16::is_float(type) ? wides_.to_float(w, !types_.is_unsigned(a->worked_out_as), type, first) : w.low;
                return trees_.after(first, put_at(place, type, cast(v, type), is_volatile_place));
            }
            const auto* p = as<PointerType>(a->type.type);
            if (is_huge(p)) {
                Node* by = huge_elements(a->value, p->to);
                if (a->op == BinaryOperator::Subtract) by = by->op == Op::Constant ? f_.constant(Type16::I32, -by->value) : make(Op::Negate, Type16::I32, by);
                return huge_changed(type, is_volatile_place, at, false, by);
            }
            Node* const by = p == nullptr ? narrow(a->value) : is_near32(p) ? huge_elements(a->value, p->to) : elements(a->value, p->to);
            return update(type, type_of(a->worked_out_as), is_volatile_place, binary_of(a->op), at, by, false);
        }
        Node* first = nullptr;
        Node* const to = trees_.without_comma(at, first);
        if (is_near32(to)) return trees_.after(first, put_at(to, type, cast(value(a->value), type), is_volatile_place));
        Node* const n = make(Op::Assign, type, to, cast(value(a->value), type));
        n->is_volatile = is_volatile_place;
        return trees_.after(first, n);
    }

    // ---- the library's functions in place
    struct InPlace {
        std::string_view name;
        Library function;
        int addresses;              // the first arguments; what follows are words
        std::size_t arguments;
        int gives;                  // the bytes of its result, or 0: its first argument
    };
    // Whether what is called can be the library's function, by the way it is declared.
    bool may_be_library(const FunctionDeclaration& called) const {
        const FunctionType& type = *called.function_type();
        return target_.is_16() && called.storage != Storage::Static && type.has_prototype && !type.variadic;
    }
    // abs, labs and the rotations are operators where they are done in place; null is a call.
    Node* operator_in_place(const FunctionDeclaration& called, const std::vector<Node*>& arguments, Type16 result) {
        struct Operator {
            std::string_view name;
            Op op;
            Type16 type;
            bool has_count;
            const char* near_routine;       // (what rotates 4 bytes)
            const char* far_routine;
        };
        static constexpr std::array kOperators{
            Operator{"abs", Op::Absolute, Type16::I16, false, nullptr, nullptr},   Operator{"labs", Op::Absolute, Type16::I32, false, nullptr, nullptr},
            Operator{"_rotl", Op::RotateLeft, Type16::U16, true, nullptr, nullptr}, Operator{"_rotr", Op::RotateRight, Type16::U16, true, nullptr, nullptr},
            Operator{"_lrotl", Op::RotateLeft, Type16::U32, true, "__aNllrot", "__aFllrot"}, Operator{"_lrotr", Op::RotateRight, Type16::U32, true, "__aNlrrot", "__aFlrrot"},
        };
        if (!may_be_library(called)) return nullptr;
        const auto o = std::ranges::find(kOperators, std::string_view(*called.name), &Operator::name);
        const auto fits = [](Type16 a, Type16 b) { return codegen16::size_of(a) == codegen16::size_of(b) && !codegen16::is_float(a) && a != Type16::Far; };
        if (o == kOperators.end() || arguments.size() != (o->has_count ? 2U : 1U) || !fits(result, o->type) || !fits(arguments[0]->type, o->type)) return nullptr;
        if (o->has_count && !fits(arguments[1]->type, Type16::I16)) return nullptr;
        Node* const n = make(o->op, o->type, cast(arguments[0], o->type), o->has_count ? cast(arguments[1], Type16::U16) : nullptr);
        if (o->near_routine != nullptr) n->symbol = routine(f_.far_routines ? o->far_routine : o->near_routine);
        return cast(n, result);
    }
    // The same of 32 bits. (What works on texts and memory is the other generator's.)
    Node* operator_in_place_32(const FunctionDeclaration& called, const std::vector<Node*>& arguments, Type16 result) {
        const auto f = target_.is_16() ? std::nullopt : library_function(called);
        if (!f) return nullptr;
        if (!is_operator(*f)) throw NotTaken("a function of the library in place");
        if (*f == LibraryFunction::Abs) return cast(make(Op::Absolute, Type16::I32, cast(arguments[0], Type16::I32)), result);
        return cast(make(*f == LibraryFunction::RotateLeft ? Op::RotateLeft : Op::RotateRight, Type16::U32, cast(arguments[0], Type16::U32), cast(arguments[1], Type16::U32)), result);
    }
    const InPlace* library_function_16(const FunctionDeclaration& called, const std::vector<Node*>& arguments, Type16 result) const {
        static constexpr std::array kFunctions{
            InPlace{"strcpy", Library::Strcpy, 2, 2, 0}, InPlace{"strcat", Library::Strcat, 2, 2, 0}, InPlace{"strlen", Library::Strlen, 1, 1, 2}, InPlace{"strcmp", Library::Strcmp, 2, 2, 2},
            InPlace{"memcpy", Library::Memcpy, 2, 3, 0}, InPlace{"memset", Library::Memset, 1, 3, 0},  InPlace{"memcmp", Library::Memcmp, 2, 3, 2},
        };
        // (not one that is declared in another way than the library's)
        const FunctionType& type = *called.function_type();
        if (!may_be_library(called)) return nullptr;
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
    struct Answer {
        Given how = Given::Plainly;
        Node* place = nullptr;      // InPlace
    };
    Node* call(const CallExpression* c, bool is_used) { return call_made(c, is_used, nullptr); }
    // `record`: how it gives the record that is its result.
    Node* call_made(const CallExpression* c, bool is_used, Answer* record) {
        if (c->is_virtual) throw NotTaken("a virtual call");
        if (record == nullptr && c->type->is_class()) throw NotTaken("a record as a result");
        const Type16 type = record != nullptr ? Type16::U16 : type_of(c->type.type);
        Node* const n = f_.make(Op::Call, type);
        bool has_records = false;
        for (const Expression* a : c->arguments) {
            const bool is_record = a->type->is_class() || is_wide(a);
            if (is_wide(a)) n->arguments.push_back(wide_argument(a));
            else if (is_record) n->arguments.push_back(record_argument(a));
            else n->arguments.push_back(cast(value(a), type_of(a->type.type)));
            has_records = has_records || is_record;
        }
        const auto* reference = as<ReferenceExpression>(c->function);
        const auto* called = reference != nullptr ? as<FunctionDeclaration>(reference->declaration) : nullptr;
        // (without optimization only /Oi asks for them)
        if (called != nullptr && reference->in_place && !has_records && record == nullptr && (!f_.quick || target_.intrinsics)) {
            if (codegen16::is_float(type))
                if (Node* const m = mathematics(*called, n->arguments)) return m;
            Node* made = target_.is_16() ? operator_in_place(*called, n->arguments, type) : operator_in_place_32(*called, n->arguments, type);
            if (made == nullptr)
                if (const InPlace* f = library_function_16(*called, n->arguments, type)) made = call_in_place(*f, n->arguments, type, is_used);
            if (made != nullptr && f_.quick) throw NotTaken("a function of the library in place without optimization");
            if (made != nullptr) return made;
        }
        const Type* of = c->function->type.type;
        if (const auto* p = as<PointerType>(of)) of = p->to.type;
        const auto* function = as<FunctionType>(of);
        if (function == nullptr) throw NotTaken("a call of another form");
        const Calling how = calling(*function, called != nullptr ? called->name : nullptr);
        if (is_wide(c) && how.rules != nullptr && how.rules->result) throw NotTaken("a number of 8 bytes as a result in registers");
        n->pascal = how.first_to_last;
        n->callee_pops = how.callee_pops;
        n->pops_unknown = !target_.is_16() && target_.is_rebuild && target_.is_shortest && is_convention_unknown(*c, *function);
        if (how.in_registers) {
            if (has_records && !target_.is_16()) throw NotTaken("arguments in registers and a record");
            Fastcall registers(target_.is_16(), how.most_in_registers, how.last_on_stack != 0);
            for (std::size_t i = 0; i < n->arguments.size(); ++i) n->registers.push_back(n->arguments[i]->op == Op::Record || c->arguments[i]->type->is_class() || i + how.last_on_stack >= n->arguments.size() ? static_cast<std::int8_t>(-1) : registers.take(n->arguments[i]->type, c->arguments[i]->type->is_pointer()));
        }
        n->pushes_flags = function->is_interrupt || (called != nullptr && called->attributes.is_interrupt);
        const bool is_float_result = codegen16::is_float(type);
        Answer answer;
        if (record != nullptr || is_float_result) {
            const int size = bytes_of(c->type);
            answer.how = record != nullptr ? record_given(size, how) : float_given(type, how);
            n->type = answer.how != Given::InRegisters ? address_given(answer.how) : record != nullptr ? type_of_size(size) : type;
            if (answer.how == Given::InPlace) {     // (pushed last)
                answer.place = trees_.record_variable(size);
                if (how.in_registers) n->registers.insert(how.first_to_last ? n->registers.end() : n->registers.begin(), -1);
                if (how.rules == nullptr) n->arguments.insert(how.first_to_last ? n->arguments.end() : n->arguments.begin(), answer.place);
            }
            if (record != nullptr) *record = answer;
        }
        const Type16 given = n->type;
        Node* made = n;
        if (how.rules != nullptr) made = call_by_rules(n, *how.rules, c, called, answer.place);
        else if (called != nullptr) to_function(n, called);
        else to_address(n, c);
        if (!is_float_result || !is_used || given == type) return made;
        return answer.how == Given::InPlace ? trees_.after(made, trees_.load(place_of(answer.place->local, 0), type)) : trees_.load(made, type);
    }
    // A function of the mathematics that takes and gives its values on the 8087's stack; a null pointer: it is none.
    Node* mathematics(const FunctionDeclaration& called, const std::vector<Node*>& arguments) {
        static constexpr std::array<std::string_view, 17> kNames{"fabs", "log", "cos", "sin", "tan", "sqrt", "acos", "asin", "atan", "cosh", "exp", "log10", "sinh", "tanh", "pow", "atan2", "fmod"};
        constexpr std::ptrdiff_t kFirstOfTwo = 14;
        const auto known = std::ranges::find(kNames, *called.name);
        if (known == kNames.end() || called.storage == Storage::Static || !target_.is_16()) return nullptr;
        if (arguments.size() != (known - kNames.begin() < kFirstOfTwo ? 1U : 2U) || std::ranges::any_of(arguments, [](const Node* a) { return a->type != Type16::F64; })) return nullptr;
        if (type_of(called.function_type()->result.type) != Type16::F64) return nullptr;
        if (*known == "fabs") return make(Op::Absolute, Type16::F64, arguments[0]);
        Node* const n = f_.make(Op::Call, Type16::F64);
        n->on_float_stack = true;
        n->a = f_.make(Op::CodeAddress, f_.far_routines ? Type16::Far : Type16::U16);
        n->a->symbol = routine(std::string(f_.far_routines ? "__aFCI" : "__aNCI") + std::string(*known));
        n->arguments = arguments;
        return n;
    }
    void to_function(Node* n, const FunctionDeclaration* called) {
        n->a = code_address(called);
        if (*called->name == "_alloca") f_.moves_stack = true;
        // (also one defined further down; not one the linker may place anywhere)
        n->same_segment = is_defined_here(called) && called->segment == function_.segment && !target_.functions_apart && !called->attributes.is_common;
    }
    void to_address(Node* n, const CallExpression* c) {
        n->a = value(c->function);
        // (of a far address only the near half is called)
        if (n->a->op == Op::Cast && size_of(n->a->type) == 2 && n->a->a->op == Op::Load && size_of(n->a->a->type) == 4) n->a = load(n->a->a->a, n->a->type, n->a->a->is_volatile);
        if (n->a->type == Type16::Far && !(n->a->op == Op::Load || (n->a->op == Op::Cast && n->a->a->op == Op::Load && size_of(n->a->a->type) == 4))) n->b = call_place();
    }

    // ---- #pragma aux and _asm
    // (`place`: where the caller wants the result, whose address is pushed last; else null)
    Node* call_by_rules(Node* n, const CallRules& rules, const CallExpression* c, const FunctionDeclaration* called, Node* place) {
        const Type16 type = n->type;
        if (rules.has_code && n->arguments.empty())
            if (Node* const known = known_code(rules)) return cast(known, type);
        Node* first = nullptr;
        if (rules.arguments) {
            std::vector<bool> pointers;
            for (const Expression* a : c->arguments) pointers.push_back(a->type->is_pointer());
            put_in_registers(*n, *rules.arguments, pointers, rules.has_code, first);
        }
        if (place != nullptr) {
            std::size_t at = 0;
            if (n->pascal)
                for (at = n->arguments.size(); at > 0 && at <= n->registers.size() && n->registers[at - 1] >= 0;) --at;
            if (!n->registers.empty()) n->registers.insert(n->registers.begin() + static_cast<std::ptrdiff_t>(at), std::int8_t{-1});
            n->arguments.insert(n->arguments.begin() + static_cast<std::ptrdiff_t>(at), place);
        }
        const RegisterSet changes = rules.all_changes();
        for (const int r : {RegisterSet::kBP, RegisterSet::kSI, RegisterSet::kDI, RegisterSet::kDS})
            if (changes.touches(r)) n->loses |= static_cast<std::uint16_t>(1U << r);
        if (changes.touches(RegisterSet::kSP) && !rules.has_code) f_.loses_sp = true;
        bool in_upper_half = false;
        if (rules.result && type != Type16::Void && !codegen16::is_float(type)) {
            const auto places = NamedRegisters::placed(*rules.result, size_of(type), type == Type16::Far);
            if (!places) throw NotTaken("a result in no register for it");
            in_upper_half = places->upper_half;
            if (!NamedRegisters::is_usual_result(*places)) gives_in(*n, *places);
            for (const int r : places->words)
                if (r == RegisterSet::kSI || r == RegisterSet::kDI || r == RegisterSet::kDS) n->loses |= static_cast<std::uint16_t>(1U << r);
        }
        if (in_upper_half) n->type = Type16::U16;
        if (rules.has_code) {
            n->a = f_.make(Op::CodeAddress, Type16::U16);
            n->code = in_place(code_of(rules));
        } else if (called != nullptr) {
            to_function(n, called);
        } else {
            to_address(n, c);
        }
        Node* const made = in_upper_half ? cast(make(Op::Shr, Type16::U16, n, constant(Type16::U16, 8)), type) : n;
        return first == nullptr ? made : make(Op::Comma, made->type, first, made);
    }
    void put_in_registers(Node& call, const std::vector<RegisterSet>& sets, const std::vector<bool>& pointers, bool by_stack, Node*& first) {
        NamedRegisters registers(sets);
        std::vector<std::optional<RegisterPlaces>> places;
        for (std::size_t i = 0; i < call.arguments.size(); ++i) {
            const Node* const a = call.arguments[i];
            places.push_back(a->op == Op::Record ? std::nullopt : registers.take(size_of(a->type), pointers[i]));
            if (places.back() && codegen16::is_float(a->type)) by_stack = true;
        }
        if (!by_stack && std::ranges::all_of(places, [](const auto& p) { return !p || NamedRegisters::is_simple(*p); })) {
            for (const auto& p : places) call.registers.push_back(p ? static_cast<std::int8_t>(p->words[0]) : std::int8_t{-1});
            return;
        }
        std::vector<Node*> on_stack;
        std::map<int, Node*> words;
        const auto put = [&](int r, Node* v) {
            Node*& w = words[r];
            w = w == nullptr ? v : make(Op::Or, Type16::U16, w, v);
        };
        for (std::size_t i = 0; i < places.size(); ++i) {
            Node* const a = call.arguments[i];
            if (!places[i]) {
                on_stack.push_back(a);
            } else if (size_of(a->type) == 1) {
                Node* const v = cast(cast(a, Type16::U8), Type16::U16);
                put(places[i]->words[0], places[i]->upper_half ? make(Op::Shl, Type16::U16, v, constant(Type16::U16, 8)) : v);
            } else if (places[i]->words.size() == 1) {
                put(places[i]->words[0], cast(a, Type16::U16));
            } else {        // (its words are read from a variable)
                const Node* const kept = kept_in_variable(a, first);
                for (std::size_t k = 0; k < places[i]->words.size(); ++k) put(places[i]->words[k], load(place_of(kept->a->local, static_cast<int>(k) * 2), Type16::U16, false));
            }
        }
        call.registers.assign(on_stack.size(), -1);
        call.arguments = std::move(on_stack);
        for (const auto& [r, v] : words) {
            call.arguments.push_back(v);
            call.registers.push_back(static_cast<std::int8_t>(r));
        }
        call.by_stack = true;
    }

    AssembledCode code_of(const CallRules& rules) {
        if (rules.lines.empty()) {
            AssembledCode out;
            out.bytes = rules.bytes;
            return out;
        }
        std::vector<const AssemblyLine*> lines;
        for (const AssemblyLine& l : rules.lines) lines.push_back(&l);
        return assemble(unit_, lines, true);
    }
    // What the generator has a word of its own for: a selector, or where the stack was when the function began (`lea ax,[bp+2]`).
    Node* known_code(const CallRules& rules) {
        const AssembledCode made = code_of(rules);
        const std::vector<std::uint8_t>& b = made.bytes;
        if (made.patches.size() == 1 && made.patches[0].kind == AssembledCode::Patch::Kind::Segment && b.size() == 3 && b[0] == 0xB8) {
            Node* const n = f_.make(Op::SegmentOf, Type16::U16);
            n->symbol = symbol(made.patches[0].declaration);
            return n;
        }
        if (!made.patches.empty()) return nullptr;
        if (b.size() == 3 && b[0] == 0x8D && b[1] == 0x46 && b[2] == 2) return entry_stack();
        if (b.size() != 2 || b[0] != 0x8C) return nullptr;
        return b[1] == 0xC8 ? segment_register(kCS) : b[1] == 0xD0 ? segment_register(kSS) : b[1] == 0xD8 ? segment_register(kDS) : nullptr;
    }
    std::shared_ptr<const InlineCode> in_place(const AssembledCode& made) {
        InlineCode out;
        out.bytes = made.bytes;
        for (const AssembledCode::Patch& p : made.patches) {
            using Kind = AssembledCode::Patch::Kind;
            const auto at = static_cast<std::uint32_t>(p.at);
            codegen16::Fixup f;
            f.at = at;
            f.plus = p.plus;
            switch (p.kind) {
            case Kind::Address: f.kind = codegen16::Fixup::Kind::Offset; break;
            case Kind::Segment: f.kind = codegen16::Fixup::Kind::Segment; break;
            case Kind::FarPointer: f.kind = codegen16::Fixup::Kind::FarPointer; break;
            case Kind::Relative: f.kind = codegen16::Fixup::Kind::NearCall; break;
            case Kind::Emulator:
                f.kind = codegen16::Fixup::Kind::Emulator;
                if (f_.floats == codegen16::FloatCode::Emulated) out.fixups.push_back(f);
                continue;
            case Kind::Local: {
                const int number = local(static_cast<const VariableDeclaration*>(p.declaration));
                f_.locals[static_cast<std::size_t>(number)].is_volatile = true;
                f_.keeps_frame = true;
                out.in_frame.push_back({at, number, p.plus});
                continue;
            }
            case Kind::Label:
                is_with_assembly();
                out.jumps.push_back({at, label_of(p.label), p.plus, p.size == 1});
                continue;
            case Kind::Import: throw NotTaken("an imported name in _asm");
            }
            f.symbol = symbol(p.declaration);
            out.fixups.push_back(f);
        }
        for (const AssembledCode::Label& l : made.labels) {
            if (jumps_by_assembly_) out.labels.push_back({static_cast<std::uint32_t>(l.at), label_of(l.label)});
            else labels_of_assembly_.insert(l.label);
        }
        return std::make_shared<const InlineCode>(std::move(out));
    }
    // There are jumps between C and _asm. That is for the generator that makes one statement after the other.
    void is_with_assembly() const {
        if (!jumps_by_assembly_) throw JumpsByAssembly();
    }
    void assembly(const std::vector<const AssemblyStatement*>& statements) {
        if (!target_.is_16()) throw NotTaken("_asm");
        std::vector<const AssemblyLine*> lines;
        for (const AssemblyStatement* s : statements)
            for (const AssemblyLine& l : s->lines) lines.push_back(&l);
        const AssembledCode made = assemble(unit_, lines, false);
        f_.keeps_frame = true;
        if (jumps_by_assembly_ && !made.labels.empty()) is_dead_ = false;
        if (made.bytes.empty() && made.labels.empty()) return;
        Node* const n = f_.make(Op::Call, Type16::Void);
        n->a = f_.make(Op::CodeAddress, Type16::U16);
        n->code = in_place(made);
        n->loses = static_cast<std::uint16_t>(made.writes & (1U << RegisterSet::kSI | 1U << RegisterSet::kDI));
        evaluate(n);
    }
    void compound(const std::vector<Statement*>& all, bool ends) {
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (all[i]->kind == StatementKind::Assembly) {      // (_asm after _asm is one)
                std::vector<const AssemblyStatement*> together;
                for (; i < all.size() && all[i]->kind == StatementKind::Assembly; ++i) together.push_back(static_cast<const AssemblyStatement*>(all[i]));
                --i;
                assembly(together);
                continue;
            }
            is_last_ = ends && i + 1 == all.size();
            statement(all[i]);
        }
    }
    bool is_defined_here(const FunctionDeclaration* called) const { return std::ranges::find(unit_.defined, static_cast<const ValueDeclaration*>(called)) != unit_.defined.end(); }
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
        s.line = line_;
        s.block = block_;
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
        Node* const v = truth(test);
        Step& s = step(Step::Kind::Branch);
        s.value = v;
        s.label = label;
        s.when = when;
        return true;
    }

    static const VariableDeclaration* in_frame(const Declaration* d) {
        const auto* v = as<VariableDeclaration>(d);
        return v != nullptr && v->is_local && v->storage != Storage::Static && v->storage != Storage::Extern ? v : nullptr;
    }
    static bool has_variables(const Scope& scope) { return std::ranges::any_of(scope.all(), [](const Declaration* d) { return in_frame(d) != nullptr; }); }
    // Without optimization every variable has its place, whether it is used or not.
    void declare(const Scope& scope) {
        for (const Declaration* d : scope.all())
            if (const VariableDeclaration* v = in_frame(d)) local(v);
    }

    void body() {
        if (f_.quick && function_.body->scope != nullptr) declare(*function_.body->scope);
        out_.blocks.push_back(function_.body->scope);
        f_.line = out_.lines.of(function_.body->at);
        f_.end_line = out_.lines.of(function_.end);
        compound(function_.body->statements, true);
        line_ = f_.end_line;
        drop(end_label_);
        step(Step::Kind::Return);
    }

    void loop_body(const Statement* s, Loop& loop) {
        loop.outer = std::exchange(loops_, &loop);
        inner(s);
        loops_ = loop.outer;
        at_the_end_of(s);
        drop(loop.continue_label);
    }
    void inner(const Statement* s) {
        is_last_ = false;
        statement(s);
    }

    // (a loop's test and what it does each time, and a switch's comparisons, have the line where what is inside ends)
    void at_the_end_of(const Statement* s) {
        if (const auto* c = as<CompoundStatement>(s)) line_ = out_.lines.of(c->end);
    }
    static bool is_only_around_others(StatementKind k) { return k == StatementKind::Compound || k == StatementKind::Label || k == StatementKind::Case || k == StatementKind::Default; }

    void statement(const Statement* s) {
        const bool is_last = std::exchange(is_last_, false);
        if (!is_only_around_others(s->kind)) line_ = out_.lines.of(s);
        switch (s->kind) {
        case StatementKind::Empty: break;
        case StatementKind::Expression: evaluate(value(static_cast<const ExpressionStatement*>(s)->expression, false)); break;
        case StatementKind::Declaration:
            for (const Declaration* d : static_cast<const DeclarationStatement*>(s)->declarations)
                if (const auto* v = as<VariableDeclaration>(d); v != nullptr && v->is_local && v->storage != Storage::Static && v->initializer != nullptr) {
                    if (v->end.line != 0) line_ = out_.lines.of(v->end);
                    initialize(v);
                }
            break;
        case StatementKind::Compound: {
            const auto* c = static_cast<const CompoundStatement*>(s);
            const int around = block_;
            if (f_.quick && c->scope != nullptr && has_variables(*c->scope)) {
                f_.blocks.push_back(block_);
                out_.blocks.push_back(c->scope);
                block_ = static_cast<int>(f_.blocks.size()) - 1;
                declare(*c->scope);
            }
            compound(c->statements, false);
            block_ = around;
            break;
        }
        case StatementKind::If: {
            const auto* i = static_cast<const IfStatement*>(s);
            const int otherwise = new_label();
            branch(i->test, otherwise, false);
            inner(i->then);
            int end = 0;
            if (f_.quick) is_dead_ = false;     // (the jump over the other part is there after a return too)
            if (i->otherwise != nullptr && i->at_else.line != 0) line_ = out_.lines.of(i->at_else);
            if (i->otherwise != nullptr && !is_dead_) jump(end = new_label());
            drop(otherwise);
            if (i->otherwise != nullptr) inner(i->otherwise);
            drop(end);
            break;
        }
        case StatementKind::While: case StatementKind::For: {
            const auto* w = as<WhileStatement>(s);
            const auto* f = as<ForStatement>(s);
            if (f != nullptr && f->first != nullptr) {
                // (it has the line of the whole head)
                if (const auto* e = as<ExpressionStatement>(f->first)) evaluate(value(e->expression, false));
                else inner(f->first);
                is_last_ = false;
                line_ = out_.lines.of(s);
            }
            Loop loop;
            const int top = new_label();
            drop(top);
            const Expression* const test = w != nullptr ? w->test : f->test;
            if (test != nullptr) {
                loop.break_label = new_label();
                if (!branch(test, loop.break_label, false)) loop.break_label = 0;
            }
            loop_body(w != nullptr ? w->body : f->body, loop);
            if (f != nullptr && !f_.quick) line_ = out_.lines.of(f);          // (with optimization they have the loop's own)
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
            line_ = out_.lines.of(w);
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
            if (r->value != nullptr) give_back(r->value);
            if (is_last) break;
            if (end_label_ == 0) end_label_ = new_label();
            jump(end_label_);
            break;
        }
        case StatementKind::Assembly: assembly({static_cast<const AssemblyStatement*>(s)}); break;
        default: throw NotTaken("a statement of another kind");
        }
    }

    void give_back(const Expression* e) {
        const auto returned = [&](Node* v) { step(Step::Kind::Return).value = v; };
        if (given_ == Given::Plainly) return returned(cast(value(e), result_));
        // Where a record or a floating value goes that is not given back in registers.
        const auto to = [&]() -> Node* {
            if (given_ == Given::InPlace) return make(Op::MakeFar, Type16::Far, segment_register(kSS), load(place_of(result_place_, 0), Type16::U16, false));
            Node* const n = f_.make(Op::GlobalAddress, Type16::U16);
            if (float_result_ != Type16::Void) {
                n->symbol = routine("__fac");
            } else {
                Symbol s;
                s.kind = Symbol::Kind::Storage;
                s.size = result_size_;
                n->symbol = symbol(s);
            }
            return n;
        };
        if (float_result_ != Type16::Void) {
            Node* const v = cast(value(e), float_result_);
            if (given_ == Given::InRegisters) return returned(v);
            evaluate(trees_.store(cast(to(), result_), float_result_, v));
            return returned(cast(to(), result_));
        }
        Node* first = nullptr;
        Node* const from = is_wide(e) ? wide_in_variable(e, first) : record_place(record_address(e), first);
        if (given_ == Given::InRegisters) return returned(trees_.after(first, load(from, result_, false)));
        Node* copy = nullptr;
        if (result_size_ == 1 || result_size_ == 2 || result_size_ == 4) {
            const Type16 type = type_of_size(result_size_);
            copy = make(Op::Assign, type, cast(to(), result_), load(from, type, false));
        } else {
            copy = make(Op::Copy, Type16::Void, record_place(to(), first), from);
            copy->value = result_size_;
        }
        evaluate(trees_.after(first, copy));
        returned(cast(to(), result_));
    }

    int label_of(const LabelDeclaration* l) {
        int& n = named_labels_[l];
        if (n == 0) n = new_label();
        return n;
    }

    void switch_statement(const SwitchStatement* s) {
        const bool is_of_8_bytes = is_wide(s->value);
        Node* v = is_of_8_bytes ? constant(Type16::U32, 0) : value(s->value);
        if (size_of(v->type) < target_.int_size()) v = cast(v, word());
        const bool is_unsigned = types_.is_unsigned(s->value->type.type);
        const bool is_long = is_of_8_bytes || (target_.is_16() && size_of(v->type) == 4 && !f_.quick);
        const std::size_t at = f_.body.size();
        if (!is_long) step(Step::Kind::Switch).value = v;
        Loop loop;
        loop.is_switch = true;
        std::vector<codegen16::Case> cases;
        std::vector<WideCase> wide_cases;
        int otherwise = 0;
        const CaseStatement* before = nullptr;
        for (const CaseStatement* c : s->cases) {
            const int label = before != nullptr && before->body == c ? cases_.at(before) : new_label();
            cases_[c] = label;
            if (c->value == nullptr) otherwise = label;
            else if (const std::uint64_t n = static_cast<const IntegerExpression*>(c->value)->value; is_of_8_bytes) wide_cases.push_back({n, label});
            else cases.push_back({static_cast<std::uint32_t>(n), label});
            before = c;
        }
        std::ranges::sort(cases, [&](const codegen16::Case& a, const codegen16::Case& b) { return is_unsigned ? a.value < b.value : static_cast<std::int32_t>(a.value) < static_cast<std::int32_t>(b.value); });
        if (is_long) {
            if (otherwise == 0) otherwise = loop.break_label = new_label();
            if (is_of_8_bytes) wide_switch(s->value, wide_cases, otherwise);
            else long_switch(v, cases, is_unsigned, otherwise);
        }
        loop.outer = std::exchange(loops_, &loop);
        inner(s->body);
        loops_ = loop.outer;
        at_the_end_of(s->body);
        if (is_long) return drop(loop.break_label);
        if (f_.quick && loop.break_label == 0) loop.break_label = new_label();
        if (otherwise == 0) {
            if (loop.break_label == 0) loop.break_label = new_label();
            otherwise = loop.break_label;
        }
        f_.body[at].label = otherwise;
        if (!f_.quick) f_.body[at].line = line_;        // (the quick generator has the comparisons at the end)
        f_.body[at].cases = std::move(cases);
        if (f_.quick) f_.body[at].end = loop.break_label;
        drop(loop.break_label);
    }
    // A switch on 4 bytes: a comparison for each case, in halves while there are many.
    void long_switch(Node* v, const std::vector<codegen16::Case>& cases, bool is_unsigned, int otherwise) {
        Node* first = nullptr;
        v = trees_.steady(v, first);
        if (first != nullptr) evaluate(first);
        const Type16 type = is_unsigned ? Type16::U32 : Type16::I32;
        compare_cases(cases, otherwise, [&](Relation relation, const codegen16::Case& c) {
            Node* const n = make(Op::Compare, Type16::I16, cast(trees_.clone(v), type), f_.constant(type, static_cast<std::int32_t>(c.value)));
            n->relation = relation;
            return n;
        });
    }
    // ... and one on 8 bytes.
    struct WideCase {
        std::uint64_t value = 0;
        int label = 0;
    };
    void wide_switch(const Expression* e, std::vector<WideCase>& cases, int otherwise) {
        const bool is_unsigned = types_.is_unsigned(e->type.type);
        std::ranges::sort(cases, [&](const WideCase& a, const WideCase& b) { return is_unsigned ? a.value < b.value : static_cast<std::int64_t>(a.value) < static_cast<std::int64_t>(b.value); });
        Node* first = nullptr;
        const Wide w = wides_.kept(wide(e, first), first);
        if (first != nullptr) evaluate(first);
        compare_cases(cases, otherwise, [&](Relation relation, const WideCase& c) { return wides_.compare(relation, wides_.clone(w), wides_.constant(c.value), !is_unsigned); });
    }
    // The comparisons with the cases, which are sorted. `compared` makes one.
    template <class C, class F>
    void compare_cases(const std::vector<C>& cases, int otherwise, const F& compared) {
        const auto ask = [&](Relation relation, const C& c, int label) {
            Node* const n = compared(relation, c);
            Step& s = step(Step::Kind::Branch);
            s.value = n;
            s.label = label;
        };
        constexpr std::size_t kInARow = 4;
        const auto search = [&](const auto& self, std::size_t from, std::size_t to) -> void {
            if (to - from <= kInARow) {
                for (; from < to; ++from) ask(Relation::Equal, cases[from], cases[from].label);
                step(Step::Kind::Jump).label = otherwise;
                return;
            }
            const std::size_t half = from + (to - from) / 2;
            const int upper = new_label();
            ask(Relation::GreaterEqual, cases[half], upper);
            self(self, from, half);
            step(Step::Kind::Label).label = upper;
            self(self, half, to);
        };
        search(search, 0, cases.size());
        is_dead_ = true;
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
        if (is_wide(v->type.type)) return evaluate(wide_put(at(0), i.value, v->type.qualifiers.is_volatile));
        if (v->type->is_scalar()) {
            const Type16 type = type_of(v->type.type);
            local(v);
            Node* const to = at(0);
            Node* const n = make(Op::Assign, type, to, cast(value(i.value), type));
            n->is_volatile = v->type.qualifiers.is_volatile;
            return evaluate(n);
        }
        if (v->type->is_class() && i.kind == Initializer::Kind::Value) return evaluate(record_put(at(0), true, i.value, false));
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
                if (e.member != nullptr && e.member->is_bit_field) {
                    if (!target_.is_16()) throw NotTaken("the first value of a bit field");
                    const int where = offset + static_cast<int>(e.member->offset), size = bytes_of(e.member->type);
                    zeroes(done, where + size, at);
                    done = std::max(done, where + size);
                    evaluate(trees_.put_field(at(where), place_of_bits(*e.member), value(e.value->value), false));
                    continue;
                }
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
        if (type->is_class()) {
            evaluate(record_put(at(offset), false, i.value, false));
            done = offset + bytes_of(type);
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
    const bool may_be_quick_;
    const bool jumps_by_assembly_;
    int line_ = 0;                                  // of the statement that is being made
    std::set<const LabelDeclaration*> labels_of_assembly_;
    Lowered out_;
    Function& f_;
    codegen16::TreeBuilder trees_{f_};
    WideNumbers wides_{f_, trees_, target_.processor >= 3, [this](double v) { return float_number(Type16::F80, v); }};
    Type16 result_ = Type16::Void;
    Given given_ = Given::Plainly;                  // how a record or a floating value is given back ...
    int result_size_ = 0;                           // ... a record's size
    Type16 float_result_ = Type16::Void;            // ... or the floating value's type
    int result_place_ = -1;                         // the parameter that says where to
    int block_ = 0;
    bool far_ = false;
    std::map<const VariableDeclaration*, int> locals_;
    std::map<const LabelDeclaration*, int> named_labels_;
    std::map<const CaseStatement*, int> cases_;
    Loop* loops_ = nullptr;
    int labels_ = 0;
    int end_label_ = 0;
    int entry_stack_ = -1;      // the local of entry_stack()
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

// (what the compiler made itself may have no end)
Position place_of(const Statement* s) {
    const auto either = [&](const Position& end) { return end.line != 0 ? end : s->at; };
    if (const auto* i = as<IfStatement>(s)) return either(i->head_end);
    if (const auto* f = as<ForStatement>(s)) return either(f->head_end);
    if (const auto* w = as<SwitchStatement>(s)) return either(w->head_end);
    if (const auto* w = as<WhileStatement>(s); w != nullptr && s->kind == StatementKind::While) return either(w->head_end);
    return either(s->end);
}

int LineNumbers::of(const Position& at) {
    if (!at.is_known()) return 0;
    const auto [place, is_new] = known_.try_emplace({at.file, at.line, block_}, static_cast<int>(places_.size()) + 1);
    if (is_new) {
        places_.push_back(at);
        blocks_.push_back(block_);
    }
    return place->second;
}

SymbolId Lowered::symbol(const Symbol& s, int order) {
    for (std::size_t i = 0; i < symbols.size(); ++i) {
        const Symbol& known = symbols[i];
        const bool same_text = joins_texts && s.text != nullptr && known.text != nullptr && s.text->bytes == known.text->bytes;
        if (known.kind == s.kind && known.declaration == s.declaration && known.name == s.name && (known.text == s.text || same_text) && known.size == s.size &&
            known.number.is_same_as(s.number))
            return static_cast<SymbolId>(i + 1);
    }
    symbols.push_back(s);
    function.declared.resize(symbols.size());
    function.declared.back() = order;
    return static_cast<SymbolId>(symbols.size());
}

Lowered lower(Unit& unit, const FunctionDeclaration& function, bool may_be_quick) {
    try {
        return Lowering(unit, function, may_be_quick, false).run();
    } catch (const JumpsByAssembly&) {
        return Lowering(unit, function, true, true).run();
    }
}

}  // namespace cb::build::front
