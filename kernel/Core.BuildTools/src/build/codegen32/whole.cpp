#include "build/codegen32/whole.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "build/codegen32/frame.hpp"
#include "build/codegen32/shorten.hpp"
#include "build/codegen32/switches.hpp"
#include "build/codegen32/whole_known.hpp"
#include "build/codegen32/whole_loops.hpp"
#include "build/codegen32/whole_strings.hpp"

namespace cb::build::codegen32::whole {

namespace {

// The bytes below EBP that __try has: scope, table, handler, the frame before, the exception's pointers, ESP
struct PlacesOfScopes {
    std::int32_t scope, previous, pointers, stack;
};
constexpr PlacesOfScopes kNew = {-4, -16, -20, -24}, kOld = {-12, -24, -4, -28};      // (the old one, of _except_handler2, has EBP too)
constexpr std::int32_t kState = -4, kPreviousOfCpp = -12, kStackOfCpp = -16;       // C++'s: state, handler, the frame before, and with a try ESP
constexpr int kPage = 4096;
constexpr std::uint32_t kFewStrings = 4;      // movs or stos: up to so many stand one after the other

bool commutes(Op op) { return op == Op::Add || op == Op::Mul || op == Op::And || op == Op::Or || op == Op::Xor; }
bool shifts(Op op) { return op == Op::Shl || op == Op::Shr; }
bool is_binary(Op op) { return op >= Op::Add && op <= Op::Shr; }
int log_of(std::int64_t v) { return std::countr_zero(static_cast<std::uint64_t>(v)); }
bool is_power(std::int64_t v) { return v > 0 && std::has_single_bit(static_cast<std::uint64_t>(v)); }
Mop simple(Op op) {
    switch (op) {
    case Op::Add: return Mop::Add;
    case Op::Sub: return Mop::Sub;
    case Op::And: return Mop::And;
    case Op::Or: return Mop::Or;
    case Op::Xor: return Mop::Xor;
    default: throw std::logic_error("no simple operator");
    }
}
bool is_simple(Op op) { return op == Op::Add || op == Op::Sub || op == Op::And || op == Op::Or || op == Op::Xor; }

struct Pair {
    Reg low = kNoReg, high = kNoReg;
};

// What is kept on the coprocessor's stack is wanted in a way that only a place in memory has.
struct HasNoPlace : std::logic_error {
    using std::logic_error::logic_error;
};

class Generator {
public:
    explicit Generator(Function& f) : f_(f) {}
    // Once more, of a function that the first time has made ready: every float in its place.
    Generator(Function& f, const HasNoPlace&) : f_(f), is_ready_(true) {}

    Result run(std::string* steps) {
        is_shortened_ = why_not_shortened() == nullptr;
        if (is_shortened_ && !is_ready_) {
            put_known_numbers(f_);
            plain_statements(f_);
            use_strings(f_);
            turn_loops(f_);
            step_addresses(f_);
            loops_ = floats_to_keep(f_);
        }
        labels_ = f_.labels;
        exit_ = labels_++;
        handler_ = labels_++;
        places();
        const int body = labels_++;
        label(body);
        std::vector<std::pair<int, int>> lines;      // a label, the line it stands for
        const bool has_lines = !f_.gives_registers || f_.traced;
        for (std::size_t at = 0; at < f_.body.size(); ++at) {
            const Step& s = f_.body[at];
            if (s.line != 0 && has_lines) {
                lines.emplace_back(labels_++, s.line);
                label(lines.back().first);
            }
            const std::size_t before = code_.size();
            for (const KeptFloats& k : loops_)
                if (k.begin == at) begin_keeping(k);
            statement(s);
            if (keeping_ != nullptr && keeping_->end == at) end_keeping(s.kind != Step::Kind::Jump);
            tell_line(code_, before, s.line);
        }
        if (f_.cpp_frame) handler_of_cpp();
        const std::size_t behind_handler = code_.size();
        label(exit_);
        if (f_.end_line != 0 && has_lines) lines.emplace_back(exit_, f_.end_line);
        if (f_.gives_registers && !f_.traced)
            if (std::optional<std::vector<Ins>> code = shortened(steps, behind_handler)) {
                tell_end_line(*code, f_.end_line);
                Result out;
                if (is_kept_) out = with_places(around(std::move(*code), behind_handler), steps);
                else out.code = encode(*code, labels_, !f_.favour_size);
                for (const int r : rooms_of_locals_) out.code.homes.push_back(homes_[static_cast<std::size_t>(r)]);
                out.code.no_frame = no_frame_;
                for (const MachineCode::Line& l : out.code.lines) out.lines.push_back({l.at, l.line});
                out.body = out.code.body;
                out.end = std::max(out.code.body, out.code.end);
                return out;
            }
        for (Ins& i : code_)
            for (Operand* o : {&i.a, &i.b, &i.c}) o->local = -1;
        const bool sets_stack = std::ranges::any_of(code_, &Ins::pops_unknown);
        framed_ = sets_stack || keeps_stack_ || !f_.optimize || f_.cpp_frame || f_.framed || !f_.scopes.empty() || moves_stack_ || has_code_ || arrives_in_ebp();
        saved_ = saved();
        if (sets_stack) set_stack_in(code_, 4 + size_ + 4 * static_cast<int>(saved_.size()));
        std::vector<Ins> code = f_.naked ? std::vector<Ins>{} : entry();
        code.insert(code.end(), std::make_move_iterator(code_.begin()), std::make_move_iterator(code_.end()));
        if (!f_.naked) {
            code_.clear();
            leave();
            tell_line(code_, 0, f_.end_line);
            code.insert(code.end(), std::make_move_iterator(code_.begin()), std::make_move_iterator(code_.end()));
        }
        if (f_.optimize) without_needless_jumps(code);
        if (f_.shortest) jump_to_last_calls(code, &Ins::pushed);
        if (!framed_) from_esp(code);
        std::vector<std::uint32_t> at;
        Result out = with_places(std::move(code), steps, &at);
        for (const auto& [l, line] : lines) out.lines.push_back({at[static_cast<std::size_t>(l)], line});
        if (!has_lines)
            for (const MachineCode::Line& l : out.code.lines) out.lines.push_back({l.at, l.line});
        out.body = at[static_cast<std::size_t>(body)];
        out.end = at[static_cast<std::size_t>(exit_)];
        out.code.body = out.body;
        if (!framed_ && !f_.naked) {
            // (from the return address: the caller's EBP is not between it and the locals)
            for (const int o : offsets_) out.code.homes.push_back({MachineCode::Home::Kind::Frame, o > 0 ? o - 4 : o});
            MachineCode::NoFrame stack{.room = size_, .saved = static_cast<int>(saved_.size())};
            for (const FramedCode::Place& p : rooms_)
                if (p.parameter) stack.parameters = std::max(stack.parameters, p.at - 8 + ((p.size + 3) & ~3));
            out.code.no_frame = stack;
        }
        return out;
    }

    bool is_better_in_loops() {
        if (why_not_shortened() != nullptr) return false;
        if (has_strings(f_)) return true;
        turn_loops(f_);
        return step_addresses(f_);
    }

private:
    bool has_exceptions() const { return f_.cpp_frame || !f_.scopes.empty(); }

    // The code's bytes, and where the library finds what it is told of.
    Result with_places(std::vector<Ins> code, std::string* steps, std::vector<std::uint32_t>* places = nullptr) {
        if (steps != nullptr) *steps += "-- whole\n" + text_of(code);
        std::vector<int> behind;        // of each __finally: a label behind its body
        for (const int handler : handlers_) {
            behind.push_back(labels_++);
            auto i = std::ranges::find_if(code, [&](const Ins& x) { return x.op == Mop::Label && x.label == handler; });
            while (i != code.end() && i->op != Mop::ReturnPart && !(i->op == Mop::JumpAway && i + 1 != code.end() && (i + 1)->op == Mop::Nothing)) ++i;
            if (i == code.end()) continue;
            Ins here;
            here.op = Mop::Label;
            here.label = behind.back();
            code.insert(i + 1, std::move(here));
        }
        std::vector<std::uint32_t> at;
        Result out;
        out.code = encode(code, labels_, !f_.favour_size, &at);
        if (framed_) out.places = offsets_;
        for (std::size_t i = 0; i < f_.scopes.size(); ++i) {
            const Scope& s = f_.scopes[i];
            const auto place = [&](const std::vector<int>& labels) { return at[static_cast<std::size_t>(labels[i])]; };
            out.scopes.push_back({s.parent, s.is_finally ? 0 : place(filters_), place(handlers_), s.is_finally ? at[static_cast<std::size_t>(behind[i])] : place(handlers_), s.is_finally});
        }
        for (const int l : cleanups_) out.cleanups.push_back(l < 0 ? 0 : at[static_cast<std::size_t>(l)]);
        for (const int l : catches_) out.catches.push_back(l < 0 ? 0 : at[static_cast<std::size_t>(l)]);
        if (places != nullptr) *places = std::move(at);
        return out;
    }
    // The body that shorten.hpp made of a function with exceptions, with its way in and out and what the exceptions' dispatcher calls.
    std::vector<Ins> around(std::vector<Ins> body, std::size_t behind_handler) {
        std::vector<Ins> handler;
        if (f_.cpp_frame) handler.assign(code_.begin() + static_cast<std::ptrdiff_t>(handler_at_), code_.begin() + static_cast<std::ptrdiff_t>(behind_handler));
        framed_ = true;
        used_ = 0;
        for (const Ins& i : body)
            for (const Reg r : effects_of(i).writes) used_ |= bit(r);
        saved_ = saved();
        std::vector<Ins> code = entry(false);
        for (Ins& i : code) i.told.way = Ins::Told::Way::In;
        for (Ins& i : body)
            if (i.op == Mop::Return) {
                code_.clear();
                leave();
                tell_line(code_, 0, i.told.line);
                for (Ins& o : code_) o.told.way = Ins::Told::Way::Out;
                std::ranges::move(code_, std::back_inserter(code));
            } else code.push_back(std::move(i));
        std::ranges::move(handler, std::back_inserter(code));
        jump_to_last_calls(code, &Ins::pops);
        return code;
    }
    // Why the function's code cannot go by way of shorten.hpp, as far as that is known before there is any; null: nothing is against it.
    const char* why_not_shortened() const {
        return !f_.gives_registers || !f_.optimize || f_.traced ? "not asked for" : has_exceptions() && (f_.old_handler || f_.passing != nullptr) ? "__try"
               : f_.naked ? "naked" : !arrives_simply() ? "a convention of its own" : nullptr;
    }

    std::optional<std::vector<Ins>> shortened(std::string* steps, std::size_t behind_handler) {
        const char* const known = why_not_shortened();
        const char* const stays = known != nullptr ? known : has_hidden_jump_ ? "a jump inside of assembly" : (has_code_ || moves_stack_) && f_.passing != nullptr ? "a convention of its own" : nullptr;
        if (stays != nullptr) {
            if (steps != nullptr) *steps += std::string("-- not shortened: ") + stays + "\n";
            return std::nullopt;
        }
        FramedCode made = framed(behind_handler, has_exceptions() || has_code_ || moves_stack_);
        std::optional<std::vector<Ins>> code = shorten(made, steps);
        if (!code && made.is_large && f_.passing == nullptr) {
            made = framed(behind_handler, false);
            made.check_stack = f_.routine("_chkstk");
            code = shorten(made, steps);
        }
        if (!code) return code;
        labels_ = made.labels;
        homes_ = std::move(made.homes);
        no_frame_ = made.no_frame;
        is_kept_ = made.keeps_frame;
        if (is_kept_) {
            size_ = made.size;
            for (std::size_t i = 0; i < f_.locals.size(); ++i) offsets_[i] = made.places[static_cast<std::size_t>(rooms_of_locals_[i])].at;
        }
        return code;
    }
    // The code as shorten.hpp takes it.
    FramedCode framed(std::size_t behind_handler, bool keeps_frame) {
        FramedCode made;
        made.code = code_;
        made.places = rooms_;
        made.keeps_frame = keeps_frame;
        mark_volatile(made);
        RegSet kept = 0;        // (EBX, ESI and EDI are the same in all of its assembly, when that writes them)
        for (const Ins& i : made.code)
            if (i.is_assembly) kept |= i.changes & (bit(EBX) | bit(ESI) | bit(EDI));
        for (Ins& i : made.code)
            if (i.is_assembly) i.takes |= kept;
        if (has_exceptions()) {
            if (f_.cpp_frame) made.code.erase(made.code.begin() + static_cast<std::ptrdiff_t>(handler_at_), made.code.begin() + static_cast<std::ptrdiff_t>(behind_handler));
            const bool copies = std::ranges::any_of(made.code, [](const Ins& i) { return i.op == Mop::Raw && (i.changes & (bit(ESI) | bit(EDI))) != 0; });
            for (Ins& i : made.code)
                if (i.op == Mop::CallLabel) call_of_part(i, copies);
            made.loads_may_fault = !f_.scopes.empty();
            made.places.push_back({.at = -first_size(), .size = first_size(), .is_fixed = true});
            made.ways_in = goes_on_;
            for (const std::vector<int>* labels : {&filters_, &handlers_, &cleanups_, &catches_})
                std::ranges::copy_if(*labels, std::back_inserter(made.ways_in), [](int l) { return l >= 0; });
            made.is_handler = is_handler_;
            if (f_.cpp_catches)
                for (std::size_t i = 0; i < f_.locals.size(); ++i)
                    if (!f_.locals[i].parameter) made.places[static_cast<std::size_t>(rooms_of_locals_[i])].may_be_caught = true;
        }
        for (std::size_t i = 0; i < f_.locals.size(); ++i)
            if (const Local& l = f_.locals[i]; l.parameter && (l.passed >= 0 || !l.parts.empty()))
                made.places[static_cast<std::size_t>(rooms_of_locals_[i])].passed = l.parts.empty() ? static_cast<Reg>(l.passed) : l.parts[0].reg;
        for (std::size_t i = 0; i < f_.locals.size(); ++i)
            if (f_.locals[i].left_over.reg >= 0) made.places[static_cast<std::size_t>(rooms_of_locals_[i])].left_over = f_.locals[i].left_over;
        made.labels = labels_;
        const bool pointer = f_.result == Type::Record && by_pointer();
        if (pointer) made.result = bit(EAX);
        else if (is_long(f_.result) || (f_.result == Type::Record && f_.result_size == 8)) made.result = bit(EAX) | bit(EDX);
        else if (f_.result != Type::Void && !is_float(f_.result)) made.result = bit(EAX);
        made.favour_size = f_.favour_size;
        made.shortest = f_.shortest;
        made.asks_frame = f_.framed || std::ranges::any_of(made.code, &Ins::pops_unknown);
        made.pops = f_.pops + (f_.pops_pointer && pointer ? 4 : 0);
        return made;
    }
    // What stays in memory, and each access that has to be made as it is.
    void mark_volatile(FramedCode& made) const {
        made.size = has_exceptions() ? first_size() : 0;
        std::vector<bool> stays(f_.locals.size(), f_.returns_twice);
        bool has_volatile = f_.returns_twice;
        for (const Node& n : f_.pool) {
            if (!n.is_volatile) continue;
            has_volatile = true;
            if (n.a != nullptr && n.a->op == Op::LocalAddress && n.a->local >= 0) stays[static_cast<std::size_t>(n.a->local)] = true;
        }
        for (std::size_t i = 0; i < f_.locals.size(); ++i) {
            FramedCode::Place& p = made.places[static_cast<std::size_t>(rooms_of_locals_[i])];
            const bool is_named = is_named_in_code(i);
            p.is_volatile = stays[i] || is_named;
            if (!is_named || p.parameter) continue;
            p.is_fixed = true;      // (its bytes say where it is)
            made.size = std::max(made.size, -p.at);
        }
        if (!has_volatile) return;
        // (what is no place of the frame may be volatile, all of it: the code does not say which)
        for (Ins& i : made.code)
            for (Operand* o : {&i.a, &i.b, &i.c}) {
                if (!o->is_memory()) continue;
                const auto room = o->base != EBP ? made.places.end() : std::ranges::find_if(made.places, [&](const FramedCode::Place& p) { return o->value >= p.at && o->value < p.at + p.size; });
                o->is_volatile = room == made.places.end() || room->is_volatile;
            }
    }
    bool is_named_in_code(std::size_t local) const { return local < named_in_code_.size() && named_in_code_[local]; }
    // As bytes: what a part does to the frame and to the registers is what any of them does.
    static void call_of_part(Ins& i, bool copies) {
        const int to = i.label;
        i = {.op = Mop::Raw, .changes = static_cast<RegSet>(kLostInCall | (copies ? bit(ESI) | bit(EDI) : 0)), .bytes = {0xE8, 0, 0, 0, 0}, .part = i.part};
        Ins::Patch p;
        p.at = 1;
        p.relative = true;
        p.label = to;
        i.patches.push_back(p);
    }

    // Whether its own convention, if it has one, is no more than arguments that are each in one register.
    bool arrives_simply() const {
        if (f_.passing == nullptr) return true;
        const bool one_each = std::ranges::all_of(f_.locals, [](const Local& l) { return l.parts.empty() || (l.parts.size() == 1 && !l.parts[0].high && l.parts[0].reg != kNoReg && l.parts[0].reg != EBP); });
        return one_each && f_.passing->record == kNoReg && (f_.passing->keeps & kLostInCall) == 0 && in_usual_place(f_.passing->result, f_.result, result_bytes(f_.result, f_.result_size));
    }
    // What a call by a convention of its own is given and loses.
    void tell_registers(const Passing& p) {
        Ins& i = code_.back();
        for (const Parts& a : p.arguments)
            for (const Part& part : a)
                if (part.reg != kNoReg) i.takes |= bit(part.reg);
        if (p.record != kNoReg) i.takes |= bit(p.record);
        i.changes = static_cast<RegSet>(~p.keeps & (bit(EBX) | bit(ESI) | bit(EDI)));
        for (const Part& part : p.result)
            if (part.reg != kNoReg) i.changes |= bit(part.reg);
    }

    // --- instructions ---
    Ins& emit(Mop op, Operand a = {}, Operand b = {}, int size = 4) {
        Ins i;
        i.op = op;
        i.a = a;
        i.b = b;
        i.size = size;
        i.part = part_;
        for (const Operand& o : {a, b})
            if (o.is_register() && o.reg < kFirstVirtual) used_ |= bit(o.reg);
        code_.push_back(std::move(i));
        return code_.back();
    }
    // Bytes as they are; with an operand, the last of them is an instruction's that takes one, `extension` in its place of a register.
    void raw(std::vector<std::uint8_t> bytes, Operand a = {}, int extension = 0) {
        Ins& i = emit(Mop::Raw, a);
        i.bytes = std::move(bytes);
        i.extension = extension;
    }
    // The same of the coprocessor.
    void floating(std::vector<std::uint8_t> bytes, Operand a = {}, int extension = 0) {
        const bool four = bytes[0] == 0xD8 || bytes[0] == 0xD9 || bytes[0] == 0xDB;
        Ins& i = emit(Mop::Float, a, {}, four ? 4 : 8);
        i.bytes = std::move(bytes);
        i.extension = extension;
    }
    // Its last comparison: the flags are of `mask` and what it said. EAX is lost.
    void flags_of_float(int mask) {
        floating({0xDF, 0xE0, 0xF6, 0xC4, static_cast<std::uint8_t>(mask)});      // fnstsw ax; test ah,mask
        code_.back().changes = bit(EAX);
    }
    void label(int n) { emit(Mop::Label).label = n; }
    void jump(int n) { emit(Mop::Jump).label = n; }
    void jump_if(Condition c, int n) {
        Ins& i = emit(Mop::JumpIf);
        i.condition = c;
        i.label = n;
    }
    // `taken`: the bytes of arguments that it takes off the stack.
    void call(SymbolId s, int taken = 0) {
        Ins& i = emit(Mop::Call);
        i.symbol = s;
        i.pushed = taken;
    }
    void call(const char* routine, int taken = 0) {
        call(f_.routine(routine), taken);
        // (those for products and quotients of 8 bytes are given both on the stack)
        const std::string_view name = routine;
        const bool on_stack = name == "_allmul" || name.ends_with("div") || name.ends_with("rem");
        if (!on_stack) code_.back().takes = kLostInCall;
    }
    static Operand memory(Reg base, std::int32_t value, SymbolId symbol = 0) {
        Operand o;
        o.kind = Operand::Kind::Memory;
        o.base = base;
        o.value = value;
        o.symbol = symbol;
        return o;
    }
    static Operand frame(std::int32_t value) { return memory(EBP, value); }
    static Operand address(SymbolId symbol, std::int32_t value) {
        Operand o = codegen32::number(value);
        o.symbol = symbol;
        return o;
    }
    static Operand above(Operand o, std::int32_t bytes) {
        o.value += bytes;
        return o;
    }

    // --- registers: those with a low byte; ESI and EDI are for copying ---
    int free_registers() const { return 4 - std::popcount(static_cast<unsigned>(live_ & kWithBytes)); }
    Reg take(Reg r) {
        if (live_ & bit(r)) throw std::logic_error("a register taken twice");
        live_ |= bit(r);
        used_ |= bit(r);
        return r;
    }
    Reg take() {
        for (const Reg r : {EAX, ECX, EDX, EBX})
            if (!(live_ & bit(r))) return take(r);
        throw std::logic_error("no register is free");
    }
    void release(Reg r) { live_ = static_cast<RegSet>(live_ & ~bit(r)); }
    void release(Pair p) { release(p.low); release(p.high); }
    void release(const Operand& o) {
        for (const Reg r : {o.base, o.index})
            if (r != kNoReg && r != EBP && r != ESP) release(r);
    }
    void nothing_is_live() const { if (live_ != 0) throw std::logic_error("a register is lost"); }
    // The value of `r` in `to`, which is free or is `r`.
    Reg move_to(Reg to, Reg r) {
        if (to == r) return to;
        release(r);
        take(to);
        emit(Mop::Mov, in(to), in(r));
        return to;
    }

    // --- the frame ---
    void places() {
        if (f_.cpp_frame && (!f_.scopes.empty() || f_.naked)) throw std::logic_error("a frame of C++ beside one of __try");
        if (f_.old_handler) at_ = kOld;
        size_ = first_size();
        const bool pointer = f_.result == Type::Record && by_pointer();
        const bool pushed = pointer && !pointer_in_register();
        if (pointer) result_place_ = pushed ? frame(8) : frame(room(4));
        if (pushed) rooms_.push_back({.at = 8, .size = 4, .parameter = true});
        named_in_code_.assign(f_.locals.size(), false);
        for (const Node& n : f_.pool)
            if (n.op == Op::InPlace)
                for (const InPlaceCode::Patch& p : n.code->patches)
                    if (p.local >= 0) named_in_code_[static_cast<std::size_t>(p.local)] = true;
        offsets_.resize(f_.locals.size());
        rooms_of_locals_.resize(f_.locals.size());
        // (those that code names are together: their places are settled before the others')
        for (const bool named : {true, false})
            for (std::size_t i = 0; i < f_.locals.size(); ++i) {
                if (named_in_code_[i] != named) continue;
                const Local& l = f_.locals[i];
                const bool on_stack = l.parameter && l.passed < 0 && l.parts.empty();
                offsets_[i] = on_stack ? 8 + (pushed ? 4 : 0) + l.offset : room(l.size);
                if (on_stack) rooms_.push_back({.at = offsets_[i], .size = std::max((l.size + 3) & ~3, 4), .parameter = true});
                rooms_of_locals_[i] = static_cast<int>(rooms_.size()) - 1;
            }
        if (f_.passing != nullptr && !in_usual_place(f_.passing->result, f_.result, result_bytes(f_.result, f_.result_size))) result_waits_ = room(8);
        for (std::size_t i = 0; i < f_.scopes.size(); ++i) {
            filters_.push_back(labels_++);
            handlers_.push_back(labels_++);
            codes_.push_back(0);
        }
    }
    int first_size() const { return f_.cpp_frame ? (f_.cpp_catches ? -kStackOfCpp : -kPreviousOfCpp) : f_.scopes.empty() ? 0 : -at_.stack; }
    bool by_pointer() const { return f_.result_by_pointer || !in_registers(f_.result_size); }
    bool pointer_in_register() const { return f_.passing != nullptr && f_.passing->record != kNoReg; }
    bool arrives_in_ebp() const {
        return std::ranges::any_of(f_.locals, [](const Local& l) { return l.parts.size() == 1 && l.parts[0].reg == EBP; });
    }
    int room(int size) {
        const int bytes = std::max((size + 3) & ~3, 4);
        size_ += bytes;
        rooms_.push_back({.at = -size_, .size = bytes});
        return -size_;
    }
    // A place for a value that waits; they are free again at the end of the statement.
    // `of_float`: the coprocessor reads or writes it, so that it can be in no register.
    int temporary(int size, bool of_float = false) {
        size = (size + 3) & ~3;
        for (Waiting& w : waiting_)
            if (!w.taken && w.size == size && (!is_shortened_ || (of_float && w.of_float))) {      // (else each gets a register for itself)
                w.taken = true;
                return w.offset;
            }
        waiting_.push_back({size, room(size), true, of_float});
        return waiting_.back().offset;
    }
    Node* address_kept_at(int offset) {
        Node* n = f_.make(Op::Load, Type::U32, f_.make(Op::LocalAddress, Type::U32));
        n->a->value = offset;       // (without a local: from EBP)
        return n;
    }

    // `arriving`: what comes in registers is put where it stays.
    std::vector<Ins> entry(bool arriving = true) {
        std::vector<Ins> body = std::move(code_);
        code_.clear();
        if (framed_) emit(Mop::MakeFrame);
        int size = size_;
        if (!f_.scopes.empty() && !f_.old_handler) {
            emit(Mop::Push, codegen32::number(-1));
            emit(Mop::Push, address(f_.scope_table, 0));
            emit(Mop::Push, address(f_.routine("_except_handler3"), 0));
            push_handler_before();
            size -= 16;
        }
        if (f_.cpp_frame) {
            emit(Mop::Push, codegen32::number(-1));
            address_inside({0x68}, handler_);
            push_handler_before();
            size += kPreviousOfCpp;
            if (f_.cpp_catches && !f_.optimize) {
                emit(Mop::Sub, in(ESP), codegen32::number(4));
                size -= 4;
            }
        }
        if (size >= kPage && f_.passing != nullptr) {      // (EAX may be an argument, or one of those kept)
            for (; size >= kPage; size -= kPage) {
                emit(Mop::Sub, in(ESP), codegen32::number(kPage));
                raw({0x85, 0x04, 0x24});
            }
            if (size != 0) emit(Mop::Sub, in(ESP), codegen32::number(size));
        } else if (size >= kPage) {
            emit(Mop::Mov, in(EAX), codegen32::number(size));
            call("_chkstk", -size);
        } else if (size != 0) emit(Mop::Sub, in(ESP), codegen32::number(size));
        for (const Reg r : saved_) emit(Mop::Push, in(r));
        if (f_.passing != nullptr) take_arguments();
        if (!f_.scopes.empty()) emit(Mop::Mov, frame(at_.stack), in(ESP));
        if (!f_.scopes.empty() && f_.old_handler) {
            emit(Mop::Mov, frame(at_.previous + 16), in(EBP));
            emit(Mop::Mov, frame(at_.scope), codegen32::number(-1));
            emit(Mop::Mov, frame(at_.previous + 8), address(f_.scope_table, 0));
            emit(Mop::Mov, frame(at_.previous + 4), address(f_.routine("_except_handler2"), 0));
            raw({0x64});
            emit(Mop::Mov, in(EAX), memory(kNoReg, 0, f_.routine("_except_list")));
            emit(Mop::Mov, frame(at_.previous), in(EAX));
            emit(Mop::Lea, in(EAX), frame(at_.previous));
            raw({0x64});
            raw({0x89}, memory(kNoReg, 0, f_.routine("_except_list")), static_cast<int>(EAX));
        }
        if (f_.cpp_catches) emit(Mop::Mov, frame(kStackOfCpp), in(ESP));
        for (std::size_t i = 0; i < f_.locals.size() && arriving; ++i)
            if (const Local& l = f_.locals[i]; l.parameter && l.passed >= 0) emit(Mop::Mov, frame(offsets_[i]), in(static_cast<Reg>(l.passed)), l.size == 3 ? 4 : std::min(l.size, 4));
        return std::exchange(code_, std::move(body));
    }
    void push_handler_before() {
        const Operand before = memory(kNoReg, 0, f_.routine("_except_list"));
        raw({0x64});
        if (f_.passing != nullptr) emit(Mop::Push, before);
        else {
            emit(Mop::Mov, in(EAX), before);
            emit(Mop::Push, in(EAX));
        }
        raw({0x64});
        raw({0x89}, before, static_cast<int>(ESP));
    }
    // What arrives in registers, into the frame.
    void take_arguments() {
        for (std::size_t i = 0; i < f_.locals.size(); ++i) {
            const Local& l = f_.locals[i];
            if (l.parts.empty()) continue;
            if (l.parts[0].reg == kNoReg) floating({static_cast<std::uint8_t>(l.size == 4 ? 0xD9 : 0xDD)}, frame(offsets_[i]), 3);
            else if (l.parts[0].reg == EBP) {      // (what MakeFrame pushed)
                emit(Mop::Push, frame(0));
                raw({0x8F}, frame(offsets_[i]));
            } else store_parts(l.parts, offsets_[i]);
        }
        if (f_.result == Type::Record && by_pointer() && pointer_in_register()) emit(Mop::Mov, result_place_, in(f_.passing->record));
    }
    // The registers of `parts` at a place of the frame, one after the other; and back.
    static int byte_register(const Part& p) { return static_cast<int>(p.reg) + (p.high ? 4 : 0); }
    void store_parts(const Parts& parts, int at) {
        for (const Part& p : parts) {
            if (p.high) raw({0x88}, frame(at), byte_register(p));
            else emit(Mop::Mov, frame(at), in(p.reg), p.size);
            at += p.size;
        }
    }
    void load_part(const Part& p, const Operand& from, int size, bool with_sign) {
        used_ |= bit(p.reg);
        if (p.high) raw({0x8A}, from, byte_register(p));
        else if (size < 4) emit(with_sign ? Mop::MovSign : Mop::MovZero, in(p.reg), from, size);
        else emit(Mop::Mov, in(p.reg), from);
    }
    void load_parts(const Parts& parts, int at) {
        for (const bool high : {false, true}) {
            int from = at;
            for (const Part& p : parts) {
                if (p.high == high) load_part(p, frame(from), p.size, false);
                from += p.size;
            }
        }
    }
    static bool in_usual_place(const Parts& parts, Type type, int size) {
        if (parts.empty() || type == Type::Void || parts[0].reg == kNoReg) return true;
        if (is_float(type)) return false;
        return parts[0] == Part{EAX} && (parts.size() == 1 || (size == 8 && parts[1] == Part{EDX}));
    }
    std::vector<Reg> saved() const {
        std::vector<Reg> r;
        const RegSet keeps = f_.passing != nullptr ? f_.passing->keeps : RegSet{0};
        for (const Reg x : {EAX, ECX, EDX})
            if (keeps & bit(x)) r.push_back(x);
        const auto gives = [this](Reg x) { return f_.passing != nullptr && std::ranges::any_of(f_.passing->result, [x](const Part& p) { return p.reg == x; }); };
        for (const Reg x : {EBX, ESI, EDI})
            if (gives(x)) continue;
            else if (!f_.optimize || !f_.scopes.empty() || f_.cpp_frame || saves_all_ || (used_ & bit(x))) r.push_back(x);
        return r;
    }
    // `bytes`, then the address of `l` in this function.
    void address_inside(std::vector<std::uint8_t> bytes, int l) {
        const std::size_t at = bytes.size();
        bytes.resize(at + 4);
        raw(std::move(bytes));
        Ins::Patch p;
        p.at = at;
        p.symbol = f_.self;
        p.label = l;
        code_.back().patches.push_back(p);
    }
    // What the exception's dispatcher calls: it gives the function's table to the library.
    void handler_of_cpp() {
        if (code_.empty() || (code_.back().op != Mop::Jump && code_.back().op != Mop::ReturnPart)) jump(exit_);
        handler_at_ = code_.size();
        label(handler_);
        emit(Mop::Mov, in(EAX), address(f_.cpp_table, 0));
        raw({0xE9, 0, 0, 0, 0});
        Ins::Patch p;
        p.at = 1;
        p.relative = true;
        p.symbol = f_.routine("__CxxFrameHandler");
        code_.back().patches.push_back(p);
    }
    int numbered(std::vector<int>& labels, std::int64_t n) {
        const auto i = static_cast<std::size_t>(n);
        if (labels.size() <= i) labels.resize(i + 1, -1);
        if (labels[i] < 0) labels[i] = labels_++;
        return labels[i];
    }
    static int result_bytes(Type type, int of_record) { return type == Type::Record ? of_record : type == Type::Void ? 0 : size_of(type); }
    void leave() {
        if (!f_.scopes.empty() || f_.cpp_frame) {
            emit(Mop::Mov, in(ECX), frame(f_.cpp_frame ? kPreviousOfCpp : at_.previous));
            raw({0x64});
            raw({0x89}, memory(kNoReg, 0, f_.routine("_except_list")), static_cast<int>(ECX));
        }
        if (f_.passing != nullptr && !in_usual_place(f_.passing->result, f_.result, result_bytes(f_.result, f_.result_size))) {
            const Parts& to = f_.passing->result;
            if (is_float(f_.result)) {
                floating({static_cast<std::uint8_t>(f_.result == Type::F32 ? 0xD9 : 0xDD)}, frame(result_waits_), 3);
                load_parts(to, result_waits_);
            } else if (to.size() == 1 && !to[0].high) emit(Mop::Mov, in(to[0].reg), in(EAX));
            else {
                emit(Mop::Mov, frame(result_waits_), in(EAX));
                if (result_bytes(f_.result, f_.result_size) == 8) emit(Mop::Mov, frame(result_waits_ + 4), in(EDX));
                load_parts(to, result_waits_);
            }
        }
        const std::vector<Reg>& r = saved_;
        if (moves_stack_ && !r.empty()) emit(Mop::Lea, in(ESP), frame(-size_ - 4 * static_cast<int>(r.size())));
        for (std::size_t i = r.size(); i-- > 0;) emit(Mop::Pop, in(r[i]));
        if (framed_) raw({0xC9});
        else if (size_ != 0) emit(Mop::Add, in(ESP), codegen32::number(size_));
        const bool pointer = f_.result == Type::Record && by_pointer();
        emit(Mop::Return).pops = f_.pops + (f_.pops_pointer && pointer && !pointer_in_register() ? 4 : 0);
    }
    // Without EBP: the places of the frame from ESP, which each push moves.
    static void from_esp(std::vector<Ins>& code) {
        int below = 0;      // the bytes from ESP to the return address
        for (Ins& i : code) {
            for (Operand* o : {&i.a, &i.b, &i.c})
                if (o->is_memory() && o->base == EBP) {
                    o->base = ESP;
                    o->value += below - (o->value > 0 ? 4 : 0);      // (there is no EBP saved between the locals and the parameters)
                }
            const bool of_stack = i.a.is_register() && i.a.reg == ESP && i.b.is_number();
            switch (i.op) {
            case Mop::Push: below += 4; break;
            case Mop::Pop: below -= 4; break;
            case Mop::Sub: if (of_stack) below += i.b.value; break;
            case Mop::Add: if (of_stack) below -= i.b.value; break;
            case Mop::Call: case Mop::CallThrough: below -= std::exchange(i.pushed, 0); break;
            default: break;
            }
        }
    }
    // (where nothing but its own calls moves ESP, from `depth` at the beginning)
    static void set_stack_in(std::vector<Ins>& code, int depth) {
        std::vector<std::pair<std::size_t, int>> lost;
        for (std::size_t at = 0; at < code.size(); ++at) {
            const Ins& i = code[at];
            const bool of_stack = i.a.is_register() && i.a.reg == ESP && i.b.is_number();
            if (i.op == Mop::Push) depth += 4;
            else if (i.op == Mop::Pop) depth -= 4;
            else if (of_stack && (i.op == Mop::Add || i.op == Mop::Sub)) depth += i.op == Mop::Sub ? i.b.value : -i.b.value;
            else if (i.op == Mop::Call || i.op == Mop::CallThrough) depth -= i.pushed;
            if (i.pops_unknown) lost.emplace_back(at, depth);
        }
        set_stack(code, lost);
    }
    static void without_needless_jumps(std::vector<Ins>& code) {
        std::vector<Ins> now;
        for (std::size_t i = 0; i < code.size(); ++i) {
            if (code[i].op == Mop::Jump && !code[i].written) {
                std::size_t n = i + 1;
                while (n < code.size() && code[n].op == Mop::Label && code[n].label != code[i].label) ++n;
                if (n < code.size() && code[n].op == Mop::Label) continue;
            }
            now.push_back(std::move(code[i]));
        }
        code = std::move(now);
    }

    // --- what a tree needs ---
    static const Node* bare(const Node* n) {      // without conversions that change nothing
        while (n->op == Op::Cast && n->a->type != Type::Record && !is_float(n->type) && !is_float(n->a->type) && size_of(n->type) == size_of(n->a->type)) n = n->a;
        return n;
    }
    static bool is_direct(const Node* a) { return a->op == Op::LocalAddress || a->op == Op::GlobalAddress || (a->op == Op::Add && a->b->op == Op::Constant && is_direct(a->a)); }
    static bool is_place(const Node* n) { return n->op == Op::Load && n->a->op != Op::BitField && is_direct(n->a); }
    static bool is_address(const Node* n) { return n->op == Op::GlobalAddress || (n->op == Op::Add && n->b->op == Op::Constant && is_address(n->a)); }
    // An operand of an instruction as it stands: a number, the address of a name, or a variable.
    static bool is_leaf(const Node* n) {
        n = bare(n);
        return n->op == Op::Constant || is_address(n) || (is_place(n) && n->type != Type::Record);
    }
    static bool is_float_leaf(const Node* n) { return n->op == Op::Number || (is_place(n) && is_float(n->type)); }
    static bool is_truth(const Node* n) { return n->op == Op::Compare || n->op == Op::AndAnd || n->op == Op::OrOr || n->op == Op::Not; }
    static bool in_place(const Node* n) {      // a change done by one instruction
        if (n->is_volatile || n->a->op == Op::BitField || is_float(n->type) || is_long(n->type) || is_float(n->wide) || is_long(n->wide) || is_float(n->b->type)) return false;
        return is_simple(n->binary) || (shifts(n->binary) && n->b->op == Op::Constant);
    }

    // Whether it calls, or needs registers of its own: nothing waits in a register or on the processor's stack of floats while it is worked out.
    static bool loses(const Node* n) {
        if (n == nullptr) return false;
        switch (n->op) {
        case Op::Call: case Op::InPlace: case Op::Math: case Op::Alloca: case Op::RunCleanup: case Op::Fill: case Op::Move:
        case Op::Absolute: case Op::Length: case Op::CompareStrings: case Op::CompareBytes: return true;
        case Op::Div: case Op::Mod: if (!is_float(n->type)) return true; break;
        case Op::Mul: if (is_long(n->type)) return true; break;
        case Op::Shl: case Op::Shr: case Op::RotateLeft: case Op::RotateRight: if (is_long(n->type) || n->b->op != Op::Constant) return true; break;
        case Op::Update: if (!in_place(n)) return true; break;
        case Op::Assign: if (n->type == Type::Record || n->a->op == Op::BitField) return true; break;
        case Op::Compare: if (is_float(n->a->type)) return true; break;
        case Op::Cast: if (is_float(n->a->type) != is_float(n->type) && n->type != Type::Void) return true; break;
        case Op::Not: case Op::AndAnd: case Op::OrOr: case Op::Choose:
            if (is_float(n->a->type) || (n->op != Op::Choose && n->b != nullptr && is_float(n->b->type))) return true;
            break;
        default: break;
        }
        return loses(n->a) || loses(n->b) || loses(n->c);
    }
    static int registers_of(Type t) { return is_long(t) ? 2 : is_float(t) || t == Type::Void ? 0 : 1; }
    // How many registers it needs at once, when nothing has to be put aside.
    static int needs(const Node* n) {
        if (n == nullptr) return 0;
        const int own = registers_of(n->type);
        if (n->op == Op::ThreadAddress) return 2;
        if (is_binary(n->op) || n->op == Op::Compare) {
            const int held = registers_of(n->a->type);
            const int second = is_leaf(n->b) || is_float_leaf(n->b) ? 0 : needs(n->b);
            return std::min(4, std::max({own, needs(n->a), held + second}));
        }
        if (n->op == Op::Assign || n->op == Op::Update) {
            const int address = is_direct(n->a) ? 0 : needs(n->a);
            const int kept = n->op == Op::Update && n->old_value ? 1 : 0;
            return std::min(4, std::max({own, needs(n->b), registers_of(n->b->type) + address + kept}));
        }
        if (n->op == Op::Load && is_direct(n->a)) return own;
        return std::min(4, std::max({own, needs(n->a), needs(n->b), needs(n->c)}));
    }
    // Whether b can be worked out while `held` registers wait.
    bool can_wait(const Node* b, int held) const { return !loses(b) && needs(b) <= free_registers() - held; }

    // --- places ---
    std::int32_t offset_of(const Node* n) const { return static_cast<std::int32_t>(n->value) + (n->local < 0 ? 0 : offsets_[static_cast<std::size_t>(n->local)]); }
    Operand direct(const Node* a) const {
        if (keeping_ != nullptr && a->op == Op::LocalAddress && std::ranges::find(keeping_->locals, a->local) != keeping_->locals.end()) throw HasNoPlace("the place of a value that is on the stack");
        if (a->op == Op::Add) return above(direct(a->a), static_cast<std::int32_t>(a->b->value));
        if (a->op == Op::LocalAddress) {
            Operand o = frame(offset_of(a));
            if (a->local >= 0) o.local = rooms_of_locals_[static_cast<std::size_t>(a->local)];
            return o;
        }
        return memory(kNoReg, static_cast<std::int32_t>(a->value), a->symbol);
    }
    // A leaf as an operand; `high`: the upper half of 8 bytes.
    Operand leaf(const Node* n, bool high = false) const {
        n = bare(n);
        if (n->op == Op::Constant) return codegen32::number(static_cast<std::int32_t>(high ? n->value >> 32 : n->value));
        if (n->op == Op::Load) return above(direct(n->a), high ? 4 : 0);
        const Operand o = direct(n);
        return address(o.symbol, o.value);
    }
    // What is at an address, its registers taken.
    Operand place(const Node* a) {
        if (is_direct(a)) return direct(a);
        if (a->op == Op::ThreadAddress) {
            const Reg r = take();
            raw({0x64});
            emit(Mop::Mov, in(r), memory(kNoReg, 0, f_.routine("_tls_array")));
            const Reg i = take();
            emit(Mop::Mov, in(i), memory(kNoReg, 0, f_.routine("_tls_index")));
            Operand o = memory(r, 0);
            o.index = i;
            o.scale = 4;
            emit(Mop::Mov, in(r), o);
            release(i);
            return memory(r, static_cast<std::int32_t>(a->value), a->symbol);
        }
        if (f_.gives_registers && a->op == Op::Add)
            if (const std::optional<Operand> o = sum_of_two(a)) return *o;
        if (a->op == Op::Add && a->b->op == Op::Constant) return above(place(a->a), static_cast<std::int32_t>(a->b->value));
        if (a->op == Op::Add) {
            const Node* by = bare(a->b);
            const int scale = by->op == Op::Mul && by->b->op == Op::Constant && (by->b->value == 2 || by->b->value == 4 || by->b->value == 8) ? static_cast<int>(by->b->value) : 1;
            if (is_direct(a->a)) {
                Operand o = direct(a->a);
                o.index = ints(scale == 1 ? by : by->a);
                o.scale = scale;
                return o;
            }
        }
        return memory(ints(a), 0);
    }
    // An address of two registers and a number, one of them times 2, 4 or 8.
    static void parts_of_sum(const Node* n, std::vector<const Node*>& parts, std::uint32_t& number_of) {
        n = bare(n);
        if (n->op == Op::Constant) number_of += static_cast<std::uint32_t>(n->value);
        else if (n->op == Op::Add && size_of(n->type) == 4) {
            parts_of_sum(n->a, parts, number_of);
            parts_of_sum(n->b, parts, number_of);
        } else if (n->op == Op::Sub && size_of(n->type) == 4 && bare(n->b)->op == Op::Constant) {
            parts_of_sum(n->a, parts, number_of);
            number_of -= static_cast<std::uint32_t>(bare(n->b)->value);
        } else parts.push_back(n);
    }
    static int scale_of(const Node* n) {
        if (n->b == nullptr || size_of(n->type) != 4 || bare(n->b)->op != Op::Constant) return 1;
        const std::int64_t by = bare(n->b)->value;
        if (n->op == Op::Mul && (by == 2 || by == 4 || by == 8)) return static_cast<int>(by);
        return n->op == Op::Shl && by >= 1 && by <= 3 ? 1 << by : 1;
    }
    std::optional<Operand> sum_of_two(const Node* a) {
        std::vector<const Node*> parts;
        std::uint32_t number_of = 0;
        parts_of_sum(a, parts, number_of);
        if (parts.size() != 2 || std::ranges::any_of(parts, [](const Node* n) { return is_direct(n) || n->op == Op::ThreadAddress || size_of(n->type) != 4; })) return std::nullopt;
        if (scale_of(parts[0]) > scale_of(parts[1])) std::swap(parts[0], parts[1]);
        const int scale = scale_of(parts[1]);
        const Node* by = scale == 1 ? parts[1] : parts[1]->a;
        // (a register has to be left for what is loaded or changed there)
        if (loses(parts[0]) || loses(by) || free_registers() < 3 || needs(parts[0]) > free_registers() || needs(by) >= free_registers()) return std::nullopt;
        Operand o = memory(ints(parts[0]), static_cast<std::int32_t>(number_of));
        o.index = ints(by);
        o.scale = scale;
        return o;
    }
    // The address with its value put aside when nothing may wait beside it, or less than `held` registers more.
    const Node* settled(const Node* a, int held) {
        if (is_direct(a) || (!loses(a) && needs(a) + held <= free_registers())) return a;
        const Reg r = ints(a);
        const int t = temporary(4);
        emit(Mop::Mov, frame(t), in(r));
        release(r);
        return address_kept_at(t);
    }

    // --- whole numbers of 4 bytes and less ---
    Reg loaded(const Operand& o, int size = 4) {
        const Reg r = take();
        if (o.is_number() && o.value == 0) emit(Mop::Xor, in(r), in(r));
        else emit(Mop::Mov, in(r), o, size);
        return r;
    }
    Reg ints(const Node* n) {
        const int size = size_of(n->type);
        switch (n->op) {
        case Op::Constant: return loaded(codegen32::number(static_cast<std::int32_t>(n->value)));
        case Op::GlobalAddress: return loaded(address(n->symbol, static_cast<std::int32_t>(n->value)));
        case Op::LocalAddress: {
            const Reg r = take();
            emit(Mop::Lea, in(r), direct(n));
            return r;
        }
        case Op::ThreadAddress: {
            const Operand o = place(n);
            emit(Mop::Lea, in(o.base), o);
            return o.base;
        }
        case Op::Load: {
            if (n->a->op == Op::BitField) return bits(n->a);
            const Operand o = place(n->a);
            release(o);
            return loaded(o, size);
        }
        case Op::Assign: return value_of(assign(n, true));
        case Op::Update: return value_of(update(n, true));
        case Op::Negate: case Op::Complement: {
            const Reg r = ints(n->a);
            emit(n->op == Op::Negate ? Mop::Neg : Mop::Not, in(r));
            return r;
        }
        case Op::Add: case Op::Sub: case Op::And: case Op::Or: case Op::Xor: case Op::Mul: return arithmetic(n->op, n->a, n->b, size);
        case Op::Shl: case Op::Shr: case Op::RotateLeft: case Op::RotateRight: return shift(n, size);
        case Op::Absolute: return without_sign(n);
        case Op::Length: return length(n);
        case Op::CompareStrings: return compare_strings(n);
        case Op::CompareBytes: return compare_bytes(n, n->in_fours);
        case Op::Div: case Op::Mod: return divide(n);
        case Op::Compare: case Op::AndAnd: case Op::OrOr: case Op::Not: return truth(n);
        case Op::Choose: {
            const int other = labels_++, end = labels_++;
            branch(n->a, other, false);
            const Reg r = ints(n->b);
            release(r);
            jump(end);
            label(other);
            const Reg s = ints(n->c);
            move_to(r, s);
            label(end);
            return r;
        }
        case Op::Comma: effects(n->a); return ints(n->b);
        case Op::Cast: return converted(n);
        case Op::Call: case Op::InPlace: calls(n); return take(EAX);
        case Op::Alloca: return alloca_of(n);
        case Op::ExceptionCode: return loaded(frame(code_of(static_cast<int>(n->value))));
        case Op::ExceptionInfo: return loaded(frame(at_.pointers));
        default: throw std::logic_error("a whole number of another kind");
        }
    }
    int code_of(int scope) {
        int& at = codes_.at(static_cast<std::size_t>(scope));
        if (at == 0) at = room(4);
        return at;
    }

    Reg arithmetic(Op op, const Node* a, const Node* b, int size) {
        if (commutes(op) && ((bare(a)->op == Op::Constant && bare(b)->op != Op::Constant) || (is_leaf(a) && !is_leaf(b)))) std::swap(a, b);
        const Node* number_of = bare(b);
        if (op == Op::Mul && number_of->op == Op::Constant) {
            const Reg r = ints(a);
            const auto by = static_cast<std::int32_t>(number_of->value);
            if (is_power(by)) {
                if (by != 1) emit(Mop::Shl, in(r), codegen32::number(log_of(by)));
            } else emit(Mop::Imul, in(r), in(r)).c = codegen32::number(by);
            return r;
        }
        const auto apply = [&](Reg r, const Operand& o, int bytes) {
            if (o.is_number() && (op == Op::Add || op == Op::Sub) && (o.value == 1 || o.value == -1)) emit((op == Op::Add) == (o.value == 1) ? Mop::Inc : Mop::Dec, in(r));
            else emit(op == Op::Mul ? Mop::Imul : simple(op), in(r), o, bytes);
            return r;
        };
        // (a product has no form for bytes)
        if (is_leaf(b) && (size == 4 || !leaf(b).is_memory() || (op != Op::Mul || size == 2))) {
            const Operand o = leaf(b);
            return apply(ints(a), o, o.is_memory() ? size : 4);
        }
        if (is_leaf(a) && loses(b)) {
            const Reg y = ints(b), x = loaded(leaf(a), size);
            apply(x, in(y), 4);
            release(y);
            return x;
        }
        const Reg x = ints(a);
        if (can_wait(b, 0)) {
            const Reg y = ints(b);
            apply(x, in(y), 4);
            release(y);
            return x;
        }
        const int t = temporary(4);
        emit(Mop::Mov, frame(t), in(x));
        release(x);
        const Reg y = ints(b);
        if (commutes(op)) return apply(y, frame(t), 4);
        const Reg z = loaded(frame(t));
        apply(z, in(y), 4);
        release(y);
        return z;
    }

    // The count of a shift in CL; what is shifted is in `r`, which is not ECX.
    void put_count(const Node* count, int t) {
        take(ECX);
        if (t != 0) emit(Mop::Mov, in(ECX), frame(t));
        else emit(Mop::Mov, in(ECX), leaf(count), leaf(count).is_memory() ? size_of(count->type) : 4);
    }
    int count_aside(const Node* count) {
        if (is_leaf(count)) return 0;
        const Reg r = ints(count);
        const int t = temporary(4);
        emit(Mop::Mov, frame(t), in(r));
        release(r);
        return t;
    }
    Reg shift(const Node* n, int size) {
        const Mop op = n->op == Op::RotateLeft ? Mop::Rol : n->op == Op::RotateRight ? Mop::Ror : n->op == Op::Shl ? Mop::Shl : is_signed(n->type) ? Mop::Sar : Mop::Shr;
        const int bytes = op == Mop::Shl ? 4 : size;
        if (const Node* count = f_.gives_registers ? bare(n->b) : n->b; count->op == Op::Constant) {
            const Reg r = ints(n->a);
            if (const int by = static_cast<int>(count->value & 31); by != 0) emit(op, in(r), codegen32::number(by), bytes);
            return r;
        }
        const int t = count_aside(n->b);
        Reg r = ints(n->a);
        if (r == ECX) r = move_to(EAX, r);
        put_count(n->b, t);
        emit(op, in(r), in(ECX), bytes);
        release(ECX);
        return r;
    }

    Reg divide(const Node* n) {
        const Type type = n->type;
        const bool with_sign = is_signed(type);
        const Node* b = bare(n->b);
        if (size_of(type) != 4) {      // (as an int)
            const Type wide = Type::I32;
            Node* q = f_.make(n->op, wide, f_.make(Op::Cast, wide, n->a), f_.make(Op::Cast, wide, n->b));
            return divide(q);
        }
        if (!with_sign && b->op == Op::Constant && is_power(static_cast<std::uint32_t>(b->value))) {
            const auto by = static_cast<std::uint32_t>(b->value);
            const Reg r = ints(n->a);
            if (n->op == Op::Mod) emit(Mop::And, in(r), codegen32::number(static_cast<std::int32_t>(by - 1)));
            else if (by != 1) emit(Mop::Shr, in(r), codegen32::number(log_of(by)));
            return r;
        }
        Operand by;
        const bool fixed = is_leaf(n->b) && !leaf(n->b).is_immediate();
        if (fixed) by = leaf(n->b);
        else if (!is_leaf(n->b)) by = frame(count_aside(n->b));
        move_to(EAX, ints(n->a));
        take(EDX);
        if (by.kind == Operand::Kind::None) by = in(loaded(leaf(n->b)));
        if (with_sign) emit(Mop::Cdq);
        else emit(Mop::Xor, in(EDX), in(EDX));
        emit(with_sign ? Mop::Idiv : Mop::Div, by);
        if (by.is_register()) release(by.reg);
        release(n->op == Op::Div ? EDX : EAX);
        return n->op == Op::Div ? EAX : EDX;
    }

    Reg bits(const Node* field) {
        const int size = size_of(field->type);
        const Operand o = place(field->a);
        release(o);
        const Reg r = loaded(o, size);
        const int all = size * 8, over = all - field->start - field->width;
        if (is_signed(field->type)) {
            if (over != 0) emit(Mop::Shl, in(r), codegen32::number(over), size);
            if (all != field->width) emit(Mop::Sar, in(r), codegen32::number(all - field->width), size);
        } else {
            if (field->start != 0) emit(Mop::Shr, in(r), codegen32::number(field->start), size);
            if (over != 0) emit(Mop::And, in(r), codegen32::number(mask(field->width)), size);
        }
        return r;
    }
    static std::int32_t mask(int width) { return width >= 32 ? -1 : static_cast<std::int32_t>((1U << width) - 1); }

    Reg truth(const Node* n) {
        const int no = labels_++, end = labels_++;
        branch(n, no, false);
        const Reg r = take();
        emit(Mop::Mov, in(r), codegen32::number(1));
        jump(end);
        label(no);
        emit(Mop::Xor, in(r), in(r));
        label(end);
        return r;
    }

    Reg alloca_of(const Node* n) {
        // (a handler returns by the address on the stack; Microsoft's compiler makes code for it that goes astray)
        if (apart_) throw std::logic_error("_alloca in a catch handler");
        move_to(EAX, ints(n->a));
        emit(Mop::Add, in(EAX), codegen32::number(3));
        emit(Mop::And, in(EAX), codegen32::number(-4));
        call("_alloca_probe");
        moves_stack_ = true;
        // (where the function goes on after a handler; Visual C++ 4.0 leaves it out for C++, and the memory is lost there)
        if (!f_.scopes.empty()) emit(Mop::Mov, frame(at_.stack), in(ESP));
        else if (f_.cpp_frame && f_.cpp_catches) emit(Mop::Mov, frame(kStackOfCpp), in(ESP));
        emit(Mop::Mov, in(EAX), in(ESP));
        return EAX;
    }

    Reg converted(const Node* n) {
        const Node* a = n->a;
        if (a->type == Type::Record) return record(a);
        if (is_float(a->type)) {
            floats(a);
            nothing_is_live();
            call("_ftol");
            --depth_;
            return take(EAX);
        }
        if (is_long(a->type)) {
            if (is_leaf(a)) return loaded(leaf(a));
            const Pair p = pairs(a);
            release(p.high);
            return p.low;
        }
        const int from = size_of(a->type), to = size_of(n->type);
        if (from >= to) return ints(a);
        if (is_truth(a)) return ints(a);
        const Mop wider = is_signed(a->type) ? Mop::MovSign : Mop::MovZero;
        if (a->op == Op::Load && a->a->op != Op::BitField) {
            const Operand o = place(a->a);
            release(o);
            const Reg r = take();
            emit(wider, in(r), o, from);
            return r;
        }
        const Reg r = ints(a);
        emit(wider, in(r), in(r), from);
        return r;
    }

    // --- 8 bytes ---
    Pair take_pair() {
        if (f_.optimize)
            for (const auto [low, high] : {Pair{EAX, EDX}, Pair{ECX, EBX}})
                if (!(live_ & (bit(low) | bit(high)))) return {take(low), take(high)};
        const Reg low = take();
        return {low, take()};
    }
    Pair result_pair() { return {take(EAX), take(EDX)}; }
    Pair move_to_result(Pair p) {
        if (p.low == EAX && p.high == EDX) return p;
        release(p);
        if (p.high == EAX || p.low == EDX) {
            emit(Mop::Push, in(p.high));
            emit(Mop::Push, in(p.low));
            emit(Mop::Pop, in(EAX));
            emit(Mop::Pop, in(EDX));
        } else {
            if (p.low != EAX) emit(Mop::Mov, in(EAX), in(p.low));
            if (p.high != EDX) emit(Mop::Mov, in(EDX), in(p.high));
        }
        return result_pair();
    }
    int aside(Pair p) {
        const int t = temporary(8);
        emit(Mop::Mov, frame(t), in(p.low));
        emit(Mop::Mov, frame(t + 4), in(p.high));
        release(p);
        return t;
    }
    Pair loaded_pair(const Operand& o) {
        if (const Reg own = o.index != kNoReg ? o.index : o.base; own != kNoReg && own != EBP) {      // (its own register takes the low half, last)
            const Reg high = take();
            emit(Mop::Mov, in(high), above(o, 4));
            emit(Mop::Mov, in(own), o);
            if (o.index != kNoReg && o.base != kNoReg && o.base != EBP) release(o.base);
            return {own, high};
        }
        const Pair p = take_pair();
        emit(Mop::Mov, in(p.low), o);
        emit(Mop::Mov, in(p.high), above(o, 4));
        return p;
    }
    Pair pairs(const Node* n) {
        switch (n->op) {
        case Op::Constant: {
            const Reg low = loaded(leaf(n));
            return {low, loaded(leaf(n, true))};
        }
        case Op::Load: return loaded_pair(place(n->a));
        case Op::Assign: return assign(n, true);
        case Op::Update: return update(n, true);
        case Op::Negate: case Op::Complement: {
            const Pair p = pairs(n->a);
            emit(n->op == Op::Negate ? Mop::Neg : Mop::Not, in(p.low));
            if (n->op == Op::Negate) emit(Mop::Adc, in(p.high), codegen32::number(0));
            emit(n->op == Op::Negate ? Mop::Neg : Mop::Not, in(p.high));
            return p;
        }
        case Op::Add: case Op::Sub: case Op::And: case Op::Or: case Op::Xor: return arithmetic_of_pairs(n);
        case Op::Mul: case Op::Div: case Op::Mod:
            push(n->b);
            push(n->a);
            nothing_is_live();
            call(n->op == Op::Mul ? "_allmul" : n->op == Op::Div ? (is_signed(n->type) ? "_alldiv" : "_aulldiv") : is_signed(n->type) ? "_allrem" : "_aullrem", 16);
            return result_pair();
        case Op::Shl: case Op::Shr: {
            const int t = count_aside(n->b);
            const Pair p = move_to_result(pairs(n->a));
            put_count(n->b, t);
            call(n->op == Op::Shl ? "_allshl" : is_signed(n->type) ? "_allshr" : "_aullshr");
            release(ECX);
            return p;
        }
        case Op::Choose: {
            const int other = labels_++, end = labels_++;
            branch(n->a, other, false);
            Pair p = pairs(n->b);
            const int t = aside(p);
            jump(end);
            label(other);
            p = pairs(n->c);
            emit(Mop::Mov, frame(t), in(p.low));
            emit(Mop::Mov, frame(t + 4), in(p.high));
            release(p);
            label(end);
            return loaded_pair(frame(t));
        }
        case Op::Comma: effects(n->a); return pairs(n->b);
        case Op::Cast: {
            const Node* a = n->a;
            if (is_float(a->type)) return whole_of_float(n);
            if (is_long(a->type)) return pairs(a);
            const Type wide = is_signed(a->type) ? Type::I32 : Type::U32;
            const Reg low = size_of(a->type) == 4 ? ints(a) : converted(f_.make(Op::Cast, wide, const_cast<Node*>(a)));
            if (wide == Type::U32 || is_truth(a)) return {low, loaded(codegen32::number(0))};
            if (low == EAX && !(live_ & bit(EDX))) {
                emit(Mop::Cdq);
                return {low, take(EDX)};
            }
            const Reg high = take();
            emit(Mop::Mov, in(high), in(low));
            emit(Mop::Sar, in(high), codegen32::number(31));
            return {low, high};
        }
        case Op::Call: case Op::InPlace: calls(n); return result_pair();
        default: throw std::logic_error("a number of 8 bytes of another kind");
        }
    }
    Pair arithmetic_of_pairs(const Node* n) {
        const Node *a = n->a, *b = n->b;
        if (commutes(n->op) && is_leaf(a) && !is_leaf(b)) std::swap(a, b);
        const Mop low = simple(n->op), high = n->op == Op::Add ? Mop::Adc : n->op == Op::Sub ? Mop::Sbb : low;
        const auto apply = [&](Pair p, const Operand& l, const Operand& h) {
            emit(low, in(p.low), l);
            emit(high, in(p.high), h);
            return p;
        };
        if (is_leaf(b)) {
            const Pair p = pairs(a);
            return apply(p, leaf(b), leaf(b, true));
        }
        const Pair x = pairs(a);
        if (can_wait(b, 0)) {
            const Pair y = pairs(b);
            apply(x, in(y.low), in(y.high));
            release(y);
            return x;
        }
        const int t = aside(x);
        const Pair y = pairs(b);
        if (commutes(n->op)) return apply(y, frame(t), frame(t + 4));
        const Pair z = loaded_pair(frame(t));
        apply(z, in(y.low), in(y.high));
        release(y);
        return z;
    }
    Pair whole_of_float(const Node* n) {
        floats(n->a);
        nothing_is_live();
        if (n->type == Type::U64) {      // (from 2^63 on: less it, and then its bit)
            const int small = labels_++, end = labels_++;
            const Operand limit = memory(kNoReg, 0, f_.number(9223372036854775808.0, false));
            floating({0xDC}, limit, 2);       // fcom
            flags_of_float(1);
            jump_if(Condition::NotEqual, small);
            floating({0xDC}, limit, 4);       // fsub
            call("_ftol");
            emit(Mop::Xor, in(EDX), codegen32::number(std::numeric_limits<std::int32_t>::min()));
            jump(end);
            label(small);
            call("_ftol");
            label(end);
        } else call("_ftol");
        --depth_;
        return result_pair();
    }

    // --- floats: the value on the processor's stack ---
    Operand float_leaf(const Node* n) const { return n->op == Op::Number ? memory(kNoReg, 0, f_.number(n->number, n->type == Type::F32)) : direct(n->a); }
    void load_float(const Operand& o, Type t) {
        floating({static_cast<std::uint8_t>(t == Type::F32 ? 0xD9 : 0xDD)}, o, 0);
        ++depth_;
    }
    void store_float(const Operand& o, Type t, bool pops) {
        floating({static_cast<std::uint8_t>(t == Type::F32 ? 0xD9 : 0xDD)}, o, pops ? 3 : 2);
        if (pops) --depth_;
    }
    // Where a variable is on the coprocessor's stack, from the top; -1: in memory.
    int kept_at(const Node* n) const {
        if (keeping_ == nullptr || n->a == nullptr || n->a->op != Op::LocalAddress || n->a->local < 0) return -1;
        const auto k = std::ranges::find(keeping_->locals, n->a->local);
        return k == keeping_->locals.end() ? -1 : depth_ - 1 - static_cast<int>(k - keeping_->locals.begin());
    }
    static std::uint8_t of_stack(int code, int at) { return static_cast<std::uint8_t>(0xC0 | code << 3 | at); }
    // The top of the stack with something in memory or kept: fadd, fmul, fcom, fcomp, fsub, fsubr, fdiv, fdivr by `code`.
    void with_operand(const Node* n, int code) {
        if (const int at = n->op == Op::Load ? kept_at(n) : -1; at >= 0) return floating({0xD8, of_stack(code, at)});
        const Operand o = is_float_leaf(n) ? float_leaf(n) : place(n->a);
        release(o);
        floating({static_cast<std::uint8_t>(n->type == Type::F32 ? 0xD8 : 0xDC)}, o, code);
    }
    // Whether it can be: its address may be worked out while the top waits.
    bool is_operand(const Node* n) const { return is_float_leaf(n) || (is_shortened_ && n->op == Op::Load && is_float(n->type) && !loses(n)); }
    void drop_top() { floating({0xDD, 0xD8}); }
    void begin_keeping(const KeptFloats& k) {
        for (std::size_t i = 0; i < k.locals.size(); ++i) {
            const auto local = static_cast<std::size_t>(k.locals[i]);
            if (k.is_set[i]) load_float(place_of(k.locals[i]), f_.locals[local].size == 4 ? Type::F32 : Type::F64);
            else {
                floating({0xD9, 0xEE});      // fldz
                ++depth_;
            }
        }
        keeping_ = &k;
        ways_out_.clear();
    }
    Operand place_of(int local) {
        Node* n = f_.make(Op::LocalAddress, Type::U32);
        n->local = local;
        return direct(n);
    }
    // All that is kept goes to its place. (The stack is as it was in front of this afterwards, for what follows in the loop.)
    void store_kept(const KeptFloats& k) {
        for (std::size_t i = k.locals.size(); i-- > 0;) {
            const bool four = f_.locals[static_cast<std::size_t>(k.locals[i])].size == 4;
            if (k.is_wanted[i]) floating({static_cast<std::uint8_t>(four ? 0xD9 : 0xDD)}, place_of(k.locals[i]), 3);
            else drop_top();
        }
    }
    void end_keeping(bool goes_on) {
        const KeptFloats& k = *keeping_;
        const int behind = labels_++;
        keeping_ = nullptr;
        depth_ -= static_cast<int>(k.locals.size());
        // (the way out to what follows is the most frequent: last, it needs no jump)
        if (goes_on) store_kept(k);
        if (!ways_out_.empty()) {
            if (goes_on) jump(behind);
            for (const auto& [to, way] : ways_out_) {
                label(way);
                store_kept(k);
                jump(to);
            }
            label(behind);
        }
    }
    // Where a jump to `to` goes: out of the loop by way of storing what is kept.
    int way_to(int to) {
        if (keeping_ == nullptr || keeping_->labels.contains(to)) return to;
        const auto known = std::ranges::find(ways_out_, to, &std::pair<int, int>::first);
        if (known != ways_out_.end()) return known->second;
        ways_out_.emplace_back(to, labels_++);
        return ways_out_.back().second;
    }
    // x = x op b, or b op x, of a variable that is kept: done where it is.
    bool change_kept(const Node* n) {
        const Node* sum = as_product(bare_float(n->b));
        if (!is_binary(sum->op) || !is_float(sum->type)) return false;
        const Node *a = bare_float(sum->a), *b = bare_float(sum->b);
        const auto is_it = [&](const Node* x) { return x->op == Op::Load && x->a->op == Op::LocalAddress && x->a->local == n->a->local; };
        const bool first = is_it(a);
        if (!first && !is_it(b)) return false;
        const Node* other = first ? b : a;
        if (is_it(other) || changes(other, n->a->local)) return false;
        const int by = sum->op == Op::Add ? 0 : sum->op == Op::Mul ? 1 : sum->op == Op::Sub ? 4 : 6;
        if (kept_at(n) == 0 && is_operand(other)) {
            with_operand(other, by + (first || by < 2 ? 0 : 1));
            return true;
        }
        floats(other);
        const int code = by + (first && by > 1 ? 1 : 0);
        floating({0xDE, of_stack(code, kept_at(n))});      // (faddp, fmulp, fsubrp, fsubp, fdivrp, fdivp)
        --depth_;
        return true;
    }
    // x / c is x * (1 / c) without /Op, as Visual C++ has it: where 1 / c is a number like others, for it does so with 1 / 1e-320 too.
    const Node* as_product(const Node* n) {
        if (n->op != Op::Div || !is_shortened_ || f_.exact_floats) return n;
        const Node* by = bare_float(n->b);
        if (by->op != Op::Number) return n;
        const double turned = 1 / by->number;
        if (!(by->type == Type::F32 ? std::isnormal(static_cast<float>(turned)) && std::isnormal(static_cast<float>(by->number)) : std::isnormal(turned) && std::isnormal(by->number))) return n;
        Node* number = f_.make(Op::Number, by->type);
        number->number = by->type == Type::F32 ? static_cast<double>(static_cast<float>(turned)) : turned;
        return f_.make(Op::Mul, n->type, n->a, number);
    }
    static bool changes(const Node* n, int local) {
        if (n == nullptr) return false;
        if ((n->op == Op::Assign || n->op == Op::Update) && n->a->op == Op::LocalAddress && n->a->local == local) return true;
        return changes(n->a, local) || changes(n->b, local) || changes(n->c, local) || std::ranges::any_of(n->arguments, [&](const Node* x) { return changes(x, local); });
    }
    // Without conversions that are no instruction: a float keeps all its digits but with /Op.
    const Node* bare_float(const Node* n) const {
        while (is_shortened_ && !f_.exact_floats && n->op == Op::Cast && is_float(n->type) && is_float(n->a->type)) n = n->a;
        return n;
    }
    void load_whole(const Operand& o, bool eight) {
        floating({static_cast<std::uint8_t>(eight ? 0xDF : 0xDB)}, o, eight ? 5 : 0);
        ++depth_;
    }
    int float_aside() {
        const int t = temporary(8, true);
        store_float(frame(t), Type::F64, true);
        return t;
    }
    // (in a loop that keeps some there it is known to be enough)
    bool can_wait_on_stack(const Node* b) const { return !loses(b) && depth_ < (keeping_ == nullptr ? 6 : 7); }
    void floats(const Node* n) {
        switch (n->op) {
        case Op::Number: return load_float(float_leaf(n), n->type);
        case Op::Load: {
            if (const int at = kept_at(n); at >= 0) {
                floating({0xD9, of_stack(0, at)});
                ++depth_;
                return;
            }
            const Operand o = place(n->a);
            release(o);
            return load_float(o, n->type);
        }
        case Op::Assign: assign(n, true); return;
        case Op::Update: update(n, true); return;
        case Op::Negate: floats(n->a); return floating({0xD9, 0xE0});
        case Op::Add: case Op::Sub: case Op::Mul: case Op::Div: return arithmetic_of_floats(n);
        case Op::Choose: {
            const int other = labels_++, end = labels_++;
            branch(n->a, other, false);
            floats(n->b);
            jump(end);
            --depth_;
            label(other);
            floats(n->c);
            return label(end);
        }
        case Op::Comma: effects(n->a); return floats(n->b);
        case Op::Cast: return float_of(n);
        case Op::Call: case Op::InPlace: calls(n); ++depth_; return;
        case Op::Math: return mathematics(n);
        default: throw std::logic_error("a float of another kind");
        }
    }
    void arithmetic_of_floats(const Node* n) {
        n = as_product(n);
        const Node *a = bare_float(n->a), *b = bare_float(n->b);
        if (commutes(n->op) && is_operand(a) && !is_operand(b) && (is_float_leaf(a) || !loses(b))) std::swap(a, b);
        const int code = n->op == Op::Add ? 0 : n->op == Op::Mul ? 1 : n->op == Op::Sub ? 4 : 6;      // (one more: the other way round)
        if (is_operand(b)) {
            floats(a);
            return with_operand(b, code);
        }
        if (is_float_leaf(a) || (is_operand(a) && !loses(b))) {
            floats(b);
            return with_operand(a, code + 1);
        }
        floats(a);
        if (!can_wait_on_stack(b)) {
            const int t = float_aside();
            floats(b);
            return floating({0xDC}, frame(t), commutes(n->op) ? code : code + 1);
        }
        floats(b);
        floating({0xDE, static_cast<std::uint8_t>(n->op == Op::Add ? 0xC1 : n->op == Op::Mul ? 0xC9 : n->op == Op::Sub ? 0xE9 : 0xF9)});
        --depth_;
    }
    void float_of(const Node* n) {
        const Node* a = n->a;
        if (is_float(a->type)) {
            floats(a);
            if (n->type == Type::F32 && a->type == Type::F64 && f_.exact_floats) {      // (Microsoft's compiler does so with /Op only)
                const int t = temporary(4, true);
                store_float(frame(t), Type::F32, true);
                load_float(frame(t), Type::F32);
            }
            return;
        }
        if (is_long(a->type)) {
            const int t = aside(pairs(a));
            load_whole(frame(t), true);
            if (a->type == Type::U64) {
                const int end = labels_++;
                emit(Mop::Cmp, frame(t + 4), codegen32::number(0));
                jump_if(Condition::GreaterEqual, end);
                floating({0xDC}, memory(kNoReg, 0, f_.number(18446744073709551616.0, false)), 0);
                label(end);
            }
            return;
        }
        const Reg r = size_of(a->type) == 4 ? ints(a) : converted(f_.make(Op::Cast, Type::I32, const_cast<Node*>(a)));
        const bool wide = a->type == Type::U32;
        const int t = temporary(wide ? 8 : 4, true);
        emit(Mop::Mov, frame(t), in(r));
        release(r);
        if (wide) emit(Mop::Mov, frame(t + 4), codegen32::number(0));
        load_whole(frame(t), wide);
    }
    void mathematics(const Node* n) {
        const auto one = [&](std::initializer_list<std::uint8_t> after) {
            floats(n->a);
            floating(after);
        };
        switch (n->math) {
        case Math::Fabs: return one({0xD9, 0xE1});
        case Math::Sqrt: return one({0xD9, 0xFA});
        case Math::Sin: return one({0xD9, 0xFE});
        case Math::Cos: return one({0xD9, 0xFF});
        case Math::Tan: return one({0xD9, 0xF2, 0xDD, 0xD8});         // fptan; fstp st(0)
        case Math::Atan: return one({0xD9, 0xE8, 0xD9, 0xF3});        // fld1; fpatan
        case Math::Log: return one({0xD9, 0xED, 0xD9, 0xC9, 0xD9, 0xF1});       // fldln2; fxch; fyl2x
        case Math::Log10: return one({0xD9, 0xEC, 0xD9, 0xC9, 0xD9, 0xF1});     // fldlg2; fxch; fyl2x
        default: break;
        }
        static constexpr const char* kNames[] = {"", "", "", "", "", "", "", "", "", "_CIexp", "_CIpow", "_CIfmod", "_CIacos", "_CIasin", "_CIcosh", "_CIsinh", "_CItanh"};
        floats(n->a);
        if (n->b != nullptr) {
            const int t = float_aside();
            floats(n->b);
            load_float(frame(t), Type::F64);
            floating({0xD9, 0xC9});       // fxch: the first below the second
            --depth_;
        }
        if (n->math == Math::Atan2) return floating({0xD9, 0xF3});
        nothing_is_live();
        call(kNames[static_cast<std::size_t>(n->math)]);
    }

    // --- records: the address of one in a register ---
    Reg record(const Node* n) {
        switch (n->op) {
        case Op::Load: return ints(n->a);
        case Op::Assign: return copy(n, true);
        case Op::Comma: effects(n->a); return record(n->b);
        case Op::Choose: {
            const int other = labels_++, end = labels_++;
            branch(n->a, other, false);
            const Reg r = record(n->b);
            release(r);
            jump(end);
            label(other);
            move_to(r, record(n->c));
            label(end);
            return r;
        }
        case Op::Call: case Op::InPlace: {
            const int t = calls(n);
            if (t == 0) return take(EAX);
            const Reg r = take();
            emit(Mop::Lea, in(r), frame(t));
            return r;
        }
        default: throw std::logic_error("a record of another kind");
        }
    }
    // From the address in `from` to that in `to`; both are free afterwards.
    void copy_bytes(Reg to, Reg from, int size) {
        if (size <= 16) {
            const Reg r = take();
            int at = 0;
            for (const int part : {4, 2, 1})
                for (; at + part <= size; at += part) {
                    emit(Mop::Mov, in(r), memory(from, at), part);
                    emit(Mop::Mov, memory(to, at), in(r), part);
                }
            release(r);
            release(from);
            release(to);
            return;
        }
        emit(Mop::Mov, in(ESI), in(from));
        emit(Mop::Mov, in(EDI), in(to));
        release(from);
        release(to);
        string_copy(size);
    }
    void string_copy(int size) {
        nothing_is_live();
        emit(Mop::Mov, in(ECX), codegen32::number(size / 4));
        string_instructions(false, {0xF3, 0xA5});
        if (size & 2) string_instructions(false, {0x66, 0xA5}, 0, false);
        if (size & 1) string_instructions(false, {0xA4}, 0, false);
    }
    // One or more of them as one: movs from ESI to EDI, or stos of EAX.
    void string_instructions(bool fills, std::vector<std::uint8_t> bytes, RegSet takes_too = 0, bool counts = true) {
        raw(std::move(bytes));
        const RegSet moved = (counts ? bit(ECX) : 0) | bit(EDI) | (fills ? 0 : bit(ESI));
        code_.back().takes = moved | takes_too | (fills ? bit(EAX) : 0);
        code_.back().changes = moved;
    }
    Reg without_sign(const Node* n) {
        move_to(EAX, ints(n->a));
        take(EDX);
        emit(Mop::Cdq);
        emit(Mop::Xor, in(EAX), in(EDX));
        emit(Mop::Sub, in(EAX), in(EDX));
        release(EDX);
        return EAX;
    }
    // What is worked out before the registers are given to a string instruction.
    Operand ready(const Node* n) { return is_leaf(n) ? leaf(n) : frame(count_aside(n)); }
    // Machine code that takes some registers and leaves others changed, with its result in `result`.
    Reg code_with_result(std::vector<std::uint8_t> bytes, RegSet takes, RegSet changes, Reg result) {
        raw(std::move(bytes));
        code_.back().takes = takes;
        code_.back().changes = changes;
        return take(result);
    }
    Reg length(const Node* n) {
        const Operand at = ready(n->a);
        nothing_is_live();
        emit(Mop::Mov, in(EDI), at);
        // or ecx,-1; xor eax,eax; repne scasb; not ecx
        return code_with_result({0x83, 0xC9, 0xFF, 0x33, 0xC0, 0xF2, 0xAE, 0xF7, 0xD1}, bit(EDI), bit(EAX) | bit(ECX) | bit(EDI), ECX);
    }
    // Two bytes each time round, as Visual C++ does it.
    Reg compare_strings(const Node* n) {
        const Operand one = ready(n->a), other = ready(n->b);
        nothing_is_live();
        emit(Mop::Mov, in(EAX), one);
        emit(Mop::Mov, in(ECX), other);
        return code_with_result({
            0x8A, 0x10,                 // next: mov dl,[eax]
            0x3A, 0x11,                 // cmp dl,[ecx]
            0x75, 0x1A,                 // jne differ
            0x0A, 0xD2,                 // or dl,dl
            0x74, 0x12,                 // je same
            0x8A, 0x50, 0x01,           // mov dl,[eax+1]
            0x3A, 0x51, 0x01,           // cmp dl,[ecx+1]
            0x75, 0x0E,                 // jne differ
            0x83, 0xC0, 0x02,           // add eax,2
            0x83, 0xC1, 0x02,           // add ecx,2
            0x0A, 0xD2,                 // or dl,dl
            0x75, 0xE4,                 // jne next
            0x33, 0xC0,                 // same: xor eax,eax
            0xEB, 0x05,                 // jmp end
            0x1B, 0xC0,                 // differ: sbb eax,eax
            0x83, 0xD8, 0xFF,           // sbb eax,-1
        }, bit(EAX) | bit(ECX), bit(EAX) | bit(ECX) | bit(EDX), EAX);
    }
    Reg compare_bytes(const Node* n, bool in_fours) {
        const Operand one = ready(n->a), other = ready(n->b), count = ready(n->c);
        nothing_is_live();
        emit(Mop::Mov, in(ESI), one);
        emit(Mop::Mov, in(EDI), other);
        if (!in_fours || n->c->op == Op::Constant) {
            emit(Mop::Mov, in(ECX), count);
            // xor eax,eax; repe cmpsb; je end; sbb eax,eax; sbb eax,-1. (No bytes at all are the same: the flags are those of the xor.)
            return code_with_result({0x33, 0xC0, 0xF3, 0xA6, 0x74, 0x05, 0x1B, 0xC0, 0x83, 0xD8, 0xFF}, bit(ECX) | bit(ESI) | bit(EDI), bit(EAX) | bit(ECX) | bit(ESI) | bit(EDI), EAX);
        }
        emit(Mop::Mov, in(EDX), count);
        // xor eax,eax; mov ecx,edx; shr ecx,2; repe cmpsd; jne differ; mov ecx,edx; and ecx,3; repe cmpsb; je end; differ: inc eax
        return code_with_result({0x33, 0xC0, 0x8B, 0xCA, 0xC1, 0xE9, 0x02, 0xF3, 0xA7, 0x75, 0x09, 0x8B, 0xCA, 0x83, 0xE1, 0x03, 0xF3, 0xA6, 0x74, 0x01, 0x40},
                                bit(EDX) | bit(ESI) | bit(EDI), bit(EAX) | bit(ECX) | bit(ESI) | bit(EDI), EAX);
    }
    // Op::Fill and Op::Move.
    void strings(const Node* n) {
        const bool fills = n->op == Op::Fill;
        const Operand to = ready(n->a), from = ready(n->b), times = ready(n->c);
        nothing_is_live();
        emit(Mop::Mov, in(EDI), to);
        emit(Mop::Mov, in(fills ? EAX : ESI), from);

        std::vector<std::uint8_t> bytes;
        const auto add = [&](std::initializer_list<std::uint8_t> more) { bytes.insert(bytes.end(), more); };
        const auto once = [&](int size) {
            if (size == 2) add({0x66});
            add({static_cast<std::uint8_t>((fills ? 0xAA : 0xA4) | (size == 1 ? 0 : 1))});
        };
        const auto repeated = [&](int size) {
            add({0xF3});
            once(size);
        };
        if (n->downwards) add({0xFD});      // std
        RegSet takes_too = 0;
        bool counts = true;
        if (n->c->op == Op::Constant) {
            const auto all = static_cast<std::uint32_t>(n->c->value), in_four = 4 / static_cast<std::uint32_t>(n->size), most = n->in_fours ? all / in_four : all;
            const int size = n->in_fours ? 4 : n->size, rest = n->in_fours ? static_cast<int>(all % in_four) * n->size : 0;
            counts = most > kFewStrings;
            if (!counts)
                for (std::uint32_t i = 0; i < most; ++i) once(size);
            else {
                emit(Mop::Mov, in(ECX), codegen32::number(static_cast<std::int32_t>(most)));
                repeated(size);
            }
            for (const int part : {2, 1})
                if (rest & part) once(part);
        } else if (n->in_fours && n->size == 1) {
            emit(Mop::Mov, in(EDX), times);
            emit(Mop::Mov, in(ECX), in(EDX));
            emit(Mop::Shr, in(ECX), codegen32::number(2));
            repeated(4);
            add({0x8B, 0xCA, 0x83, 0xE1, 3});       // mov ecx,edx; and ecx,3
            repeated(1);
            takes_too = bit(EDX);
        } else {
            emit(Mop::Mov, in(ECX), times);
            if (n->in_fours) add({0xD1, 0xE9});     // shr ecx,1
            repeated(n->in_fours ? 4 : n->size);
            if (n->in_fours) {
                add({0x13, 0xC9});                  // adc ecx,ecx
                repeated(2);
            }
        }
        if (n->downwards) add({0xFC});      // cld
        string_instructions(fills, std::move(bytes), takes_too, counts);
    }
    Reg copy(const Node* n, bool wanted) {
        const Node* to = settled(n->a, 3);
        const Reg from = record(n->b);
        const Reg at = ints(to);
        if (!wanted) {
            copy_bytes(at, from, n->size);
            return kNoReg;
        }
        if (n->size > 16) {
            copy_bytes(at, from, n->size);
            const Reg r = take();
            emit(Mop::Lea, in(r), memory(EDI, -n->size));
            return r;
        }
        const int t = temporary(4);
        emit(Mop::Mov, frame(t), in(at));
        copy_bytes(at, from, n->size);
        return loaded(frame(t));
    }

    // --- assignments ---
    static Reg value_of(Pair p) { return p.low; }

    // `a` = `b`: the value, when it is wanted, as its type has it; a float's is on the stack.
    Pair assign(const Node* n, bool wanted) {
        if (n->type == Type::Record) return {copy(n, wanted), kNoReg};
        if (n->a->op == Op::BitField) return {assign_bits(n, wanted), kNoReg};
        if (is_float(n->type)) {
            if (kept_at(n) >= 0) {
                if (!wanted && change_kept(n)) return {};
                floats(n->b);
                floating({0xDD, of_stack(wanted ? 2 : 3, kept_at(n))});
                if (!wanted) --depth_;
                return {};
            }
            const Node* to = settled(n->a, 0);
            floats(n->b);
            const Operand o = place(to);
            release(o);
            const bool again = wanted && n->type == Type::F32 && f_.exact_floats;
            if (again) {
                const int t = temporary(4, true);
                store_float(o, n->type, false);
                store_float(frame(t), Type::F32, true);
                load_float(frame(t), Type::F32);
            } else store_float(o, n->type, !wanted);
            return {};
        }
        if (is_long(n->type)) {
            if (n->b->op == Op::Constant && !wanted) {
                const Operand o = place(n->a);
                emit(Mop::Mov, o, leaf(n->b));
                emit(Mop::Mov, above(o, 4), leaf(n->b, true));
                release(o);
                return {};
            }
            const Node* to = settled(n->a, 2);
            const Pair p = pairs(n->b);
            const Operand o = place(to);
            emit(Mop::Mov, o, in(p.low));
            emit(Mop::Mov, above(o, 4), in(p.high));
            release(o);
            if (!wanted) release(p);
            return wanted ? p : Pair{};
        }
        const int size = size_of(n->type);
        if (const Node* b = bare(n->b); !wanted && (b->op == Op::Constant || (is_address(b) && size == 4))) {
            const Operand o = place(n->a);
            emit(Mop::Mov, o, leaf(b), size);
            release(o);
            return {};
        }
        const Node* to = settled(n->a, 1);
        const Reg r = ints(n->b);
        const Operand o = place(to);
        emit(Mop::Mov, o, in(r), size);
        release(o);
        if (!wanted) release(r);
        return {wanted ? r : kNoReg, kNoReg};
    }
    // A number put into a field at once: all its bits set, or none. A byte of it does where the code is to be short.
    bool set_bits(const Node* field, std::int32_t value, std::int32_t all) {
        if (value != 0 && value != all) return false;
        int size = size_of(field->type), start = field->start;
        Operand o = place(field->a);
        if (f_.favour_size && start / 8 == (start + field->width - 1) / 8) {
            o = above(o, start / 8);
            start %= 8;
            size = 1;
        }
        const auto there = static_cast<std::int32_t>(static_cast<std::uint32_t>(all) << start);
        const std::int32_t with = value == 0 ? ~there : there;
        emit(value == 0 ? Mop::And : Mop::Or, o, codegen32::number(size == 1 ? static_cast<std::int8_t>(with) : with), size);
        release(o);
        return true;
    }
    Reg assign_bits(const Node* n, bool wanted) {
        const Node* field = n->a;
        const int size = size_of(field->type);
        const std::int32_t all = mask(field->width);
        if (const Node* b = bare(n->b); f_.optimize && !wanted && b->op == Op::Constant && set_bits(field, static_cast<std::int32_t>(b->value) & all, all)) return kNoReg;
        const Node* to = settled(field->a, 3);
        Reg r = ints(n->b);
        const int value = wanted ? temporary(4) : 0;
        if (wanted) emit(Mop::Mov, frame(value), in(r));
        emit(Mop::And, in(r), codegen32::number(all));
        if (field->start != 0) emit(Mop::Shl, in(r), codegen32::number(field->start));
        const Operand o = place(to);
        const Reg old = take();
        emit(Mop::Mov, in(old), o, size);
        emit(Mop::And, in(old), codegen32::number(~static_cast<std::int32_t>(static_cast<std::uint32_t>(all) << field->start)));
        emit(Mop::Or, in(r), in(old));
        release(old);
        emit(Mop::Mov, o, in(r), size);
        release(o);
        if (!wanted) {
            release(r);
            return kNoReg;
        }
        emit(Mop::Mov, in(r), frame(value));      // what the field holds of it now
        if (field->width < 32) {
            if (is_signed(field->type)) {
                emit(Mop::Shl, in(r), codegen32::number(32 - field->width));
                emit(Mop::Sar, in(r), codegen32::number(32 - field->width));
            } else emit(Mop::And, in(r), codegen32::number(all));
        }
        return r;
    }
    Pair update(const Node* n, bool wanted) {
        if (in_place(n)) return {update_in_place(n, wanted), kNoReg};
        if (f_.optimize && !wanted && !n->is_volatile && is_long(n->type) && is_long(n->wide) && is_simple(n->binary) && n->a->op != Op::BitField && bare(n->b)->op == Op::Constant) {
            const Node* b = is_long(n->b->type) ? n->b : f_.constant(n->type, n->b->type == Type::U32 ? static_cast<std::int64_t>(static_cast<std::uint32_t>(n->b->value)) : n->b->value);
            const Operand o = place(n->a);
            emit(simple(n->binary), o, leaf(b));
            emit(n->binary == Op::Add ? Mop::Adc : n->binary == Op::Sub ? Mop::Sbb : simple(n->binary), above(o, 4), leaf(b, true));
            release(o);
            return {};
        }
        // lvalue = lvalue op value, the address worked out once
        Node* at = n->a;
        Node* where = at->op == Op::BitField ? at->a : at;
        if (!is_direct(where)) {
            const Reg r = ints(where);
            const int t = temporary(4);
            emit(Mop::Mov, frame(t), in(r));
            release(r);
            where = address_kept_at(t);
        }
        if (at->op == Op::BitField) {
            Node* field = f_.make(Op::BitField, at->type, where);
            field->start = at->start;
            field->width = at->width;
            at = field;
        } else at = where;
        Node* now = f_.make(Op::Load, n->type, at);
        int old = 0;
        if (n->old_value && wanted) {
            old = temporary(8);
            Node* kept = f_.make(Op::LocalAddress, Type::U32);
            kept->value = old;
            assign(f_.make(Op::Assign, n->type, kept, now), false);
            now = f_.make(Op::Load, n->type, kept);
        }
        const bool by_count = shifts(n->binary);
        Node* sum = f_.make(n->binary, n->wide, f_.make(Op::Cast, n->wide, now), by_count ? n->b : f_.make(Op::Cast, n->wide, n->b));
        const Pair p = assign(f_.make(Op::Assign, n->type, at, f_.make(Op::Cast, n->type, sum)), wanted && !n->old_value);
        if (!n->old_value || !wanted) return p;
        if (is_float(n->type)) {
            load_float(frame(old), n->type);
            return {};
        }
        if (is_long(n->type)) return loaded_pair(frame(old));
        return {loaded(frame(old), size_of(n->type)), kNoReg};
    }
    Reg update_in_place(const Node* n, bool wanted) {
        const int size = size_of(n->type);
        const bool is_shift = shifts(n->binary);
        const Node* b = bare(n->b);
        const bool number_of = b->op == Op::Constant || (is_address(b) && size == 4);
        const Node* to = settled(n->a, number_of ? 1 : 2);
        const Reg by = number_of ? kNoReg : ints(n->b);
        const Operand o = place(to);
        Reg result = kNoReg;
        if (wanted && n->old_value) result = loaded(o, size);
        if (is_shift) {
            const int count = static_cast<int>(b->value & 31);
            if (count != 0) emit(n->binary == Op::Shl ? Mop::Shl : is_signed(n->type) ? Mop::Sar : Mop::Shr, o, codegen32::number(count), size);
        } else {
            const Operand v = number_of ? leaf(b) : in(by);
            const bool counts = (n->binary == Op::Add || n->binary == Op::Sub) && v.is_number() && (v.value == 1 || v.value == -1);
            if (counts) emit((n->binary == Op::Add) == (v.value == 1) ? Mop::Inc : Mop::Dec, o, {}, size);
            else emit(simple(n->binary), o, v, size);
        }
        if (by != kNoReg) release(by);
        release(o);
        if (wanted && !n->old_value) result = loaded(o, size);
        return result;
    }

    // --- conditions ---
    void branch(const Node* n, int to, bool when) {
        switch (n->op) {
        case Op::Constant: if ((n->value != 0) == when) jump(to); return;
        case Op::Not: return branch(n->a, to, !when);
        case Op::AndAnd: case Op::OrOr: {
            const bool either = n->op == Op::OrOr;
            if (either == when) {
                branch(n->a, to, when);
                return branch(n->b, to, when);
            }
            const int skip = labels_++;
            branch(n->a, skip, !when);
            branch(n->b, to, when);
            return label(skip);
        }
        case Op::Comma: effects(n->a); return branch(n->b, to, when);
        case Op::Compare:
            if (is_float(n->a->type)) return compare_floats(n, to, when);
            if (is_long(n->a->type)) return compare_pairs(n, to, when);
            if (f_.gives_registers && (n->relation == Relation::Equal || n->relation == Relation::NotEqual) && bare(n->b)->op == Op::Constant && bare(n->b)->value == 0) {
                const Node* a = n->a;
                while (a->op == Op::Cast && is_truth(a->a)) a = a->a;
                if (is_truth(a) || a->op == Op::Comma) return branch(a, to, (n->relation == Relation::NotEqual) == when);
            }
            return compare(n, to, when);
        default: break;
        }
        const Condition c = when ? Condition::NotEqual : Condition::Equal;
        if (is_float(n->type)) {
            floats(n);
            floating({0xD9, 0xE4});             // ftst
            floating({0xDD, 0xD8});             // fstp st(0)
            --depth_;
            return on_flags(0x40, when ? Condition::Equal : Condition::NotEqual, to);
        }
        if (is_long(n->type)) {
            const Pair p = pairs(n);
            emit(Mop::Or, in(p.low), in(p.high));
            release(p);
            return jump_if(c, to);
        }
        if (n->op == Op::Cast && !is_float(n->a->type) && n->a->type != Type::Record && !is_long(n->a->type) && size_of(n->a->type) <= size_of(n->type)) return branch(n->a, to, when);
        const int size = size_of(n->type);
        if (is_place(n)) emit(Mop::Cmp, direct(n->a), codegen32::number(0), size);
        else {
            const Reg r = ints(n);
            emit(Mop::Test, in(r), in(r), size);
            release(r);
        }
        jump_if(c, to);
    }
    // The flags of the last comparison of floats: jumps when those of `mask` are as `c` says.
    void on_flags(int mask_of, Condition c, int to) {
        if (live_ & bit(EAX)) throw std::logic_error("EAX is not free for the flags");
        flags_of_float(mask_of);
        jump_if(c, to);
    }
    void compare_floats(const Node* n, int to, bool when) {
        const Node *a = bare_float(n->a), *b = bare_float(n->b);
        Relation r = n->relation;
        const auto with = [&](const Node* operand) {
            with_operand(operand, 3);
            --depth_;
        };
        if (is_operand(b)) {
            floats(a);
            with(b);
        } else if (is_float_leaf(a) || (is_operand(a) && !loses(b))) {
            floats(b);
            with(a);
            r = codegen16::swapped(r);
        } else {
            floats(a);
            if (can_wait_on_stack(b)) {
                floats(b);
                floating({0xDE, 0xD9});         // fcompp: the second with the first
                depth_ -= 2;
            } else {
                const int t = float_aside();
                floats(b);
                floating({0xDC}, frame(t), 3);
                --depth_;
            }
            r = codegen16::swapped(r);
        }
        int flags = 0x40;
        bool set = true;
        switch (r) {
        case Relation::Equal: break;
        case Relation::NotEqual: set = false; break;
        case Relation::Less: flags = 1; break;
        case Relation::LessEqual: flags = 0x41; break;
        case Relation::Greater: flags = 0x41; set = false; break;
        case Relation::GreaterEqual: flags = 1; set = false; break;
        }
        on_flags(flags, set == when ? Condition::NotEqual : Condition::Equal, to);
    }
    void compare(const Node* n, int to, bool when) {
        const Node *a = bare(n->a), *b = bare(n->b);
        const bool with_sign = is_signed(n->a->type);
        const int size = size_of(n->a->type);
        Relation r = n->relation;
        if (a->op == Op::Constant && b->op != Op::Constant) {
            std::swap(a, b);
            r = codegen16::swapped(r);
        }
        if (is_leaf(b)) {
            if (is_place(a) && leaf(b).is_immediate()) emit(Mop::Cmp, direct(a->a), leaf(b), size);
            else {
                const Reg x = ints(a);
                emit(Mop::Cmp, in(x), leaf(b), size);
                release(x);
            }
        } else {
            const Reg x = ints(a);
            if (can_wait(b, 0)) {
                const Reg y = ints(b);
                emit(Mop::Cmp, in(x), in(y), size);
                release(y);
                release(x);
            } else {
                const int t = temporary(4);
                emit(Mop::Mov, frame(t), in(x));
                release(x);
                const Reg y = ints(b);
                emit(Mop::Cmp, frame(t), in(y), size);
                release(y);
            }
        }
        jump_if(condition_of(when ? r : codegen16::opposite(r), with_sign), to);
    }
    void compare_pairs(const Node* n, int to, bool when) {
        const Node *a = n->a, *b = n->b;
        Relation r = n->relation;
        if (is_leaf(a) && !is_leaf(b)) {
            std::swap(a, b);
            r = codegen16::swapped(r);
        }
        Pair x = pairs(a), y;
        Operand low, high;
        if (is_leaf(b)) {
            low = leaf(b);
            high = leaf(b, true);
        } else if (can_wait(b, 0)) {
            y = pairs(b);
            low = in(y.low);
            high = in(y.high);
        } else {
            const int t = aside(x);
            x = pairs(b);
            r = codegen16::swapped(r);
            low = frame(t);
            high = frame(t + 4);
        }
        const int skip = labels_++;
        const int yes = when ? to : skip, no = when ? skip : to;
        emit(Mop::Cmp, in(x.high), high);
        if (r == Relation::Equal || r == Relation::NotEqual) {
            jump_if(Condition::NotEqual, r == Relation::Equal ? no : yes);
            emit(Mop::Cmp, in(x.low), low);
            jump_if(Condition::Equal, r == Relation::Equal ? yes : no);
            jump(r == Relation::Equal ? no : yes);
        } else {
            const bool less = r == Relation::Less || r == Relation::LessEqual;
            jump_if(condition_of(Relation::Less, is_signed(a->type)), less ? yes : no);
            jump_if(condition_of(Relation::Greater, is_signed(a->type)), less ? no : yes);
            emit(Mop::Cmp, in(x.low), low);
            jump_if(condition_of(r, false), yes);
            jump(no);
        }
        release(x);
        if (y.low != kNoReg) release(y);
        label(skip);
    }

    // --- calls ---
    static bool in_a_register(const Node* n) { return !is_float(n->type) && !is_long(n->type) && n->type != Type::Record; }
    static int bytes_of(const Node* n) { return n->type == Type::Record ? (n->size + 3) & ~3 : std::max(size_of(n->type), 4); }
    void reserve(int bytes) {
        if (bytes >= kPage) {      // (each page of the stack is touched in its order)
            emit(Mop::Mov, in(EAX), codegen32::number(bytes));
            call("_alloca_probe", -bytes);
        } else emit(Mop::Sub, in(ESP), codegen32::number(bytes));
    }
    // Pushed; the bytes that takes.
    int push(const Node* n) {
        const int bytes = bytes_of(n);
        if (n->op == Op::MakeArgument) {
            if (moves_stack(n->b)) throw std::logic_error("_alloca in an argument that is made in its place");
            reserve(bytes);
            emit(Mop::Mov, direct(n->a), in(ESP));
            effects(n->b);
            nothing_is_live();
            return bytes;
        }
        if (n->type == Type::Record) {
            const Reg from = record(n);
            if (bytes <= 16 && n->size == bytes) {
                for (int at = bytes - 4; at >= 0; at -= 4) {
                    if (f_.optimize && f_.favour_size) {
                        emit(Mop::Push, memory(from, at));
                        continue;
                    }
                    const Reg r = loaded(memory(from, at));
                    emit(Mop::Push, in(r));
                    release(r);
                }
                release(from);
                return bytes;
            }
            emit(Mop::Mov, in(ESI), in(from));
            release(from);
            reserve(bytes);
            emit(Mop::Mov, in(EDI), in(ESP));
            string_copy(n->size);
            return bytes;
        }
        if (is_long(n->type)) {
            if (n->op == Op::Constant) {
                emit(Mop::Push, leaf(n, true));
                emit(Mop::Push, leaf(n));
                return bytes;
            }
            const Pair p = pairs(n);
            emit(Mop::Push, in(p.high));
            emit(Mop::Push, in(p.low));
            release(p);
            return bytes;
        }
        if (is_float(n->type)) {
            if (is_float_leaf(n)) {
                const Operand o = float_leaf(n);
                for (int at = bytes - 4; at >= 0; at -= 4) {
                    const Reg r = loaded(above(o, at));
                    emit(Mop::Push, in(r));
                    release(r);
                }
                return bytes;
            }
            floats(n);
            emit(Mop::Sub, in(ESP), codegen32::number(bytes));
            store_float(memory(ESP, 0), n->type, true);
            return bytes;
        }
        if (const Node* b = bare(n); b->op == Op::Constant || is_address(b)) {
            emit(Mop::Push, leaf(b));
            return bytes;
        }
        const Reg r = ints(n);
        emit(Mop::Push, in(r));
        release(r);
        return bytes;
    }
    static bool moves_stack(const Node* n) {
        if (n == nullptr) return false;
        return n->op == Op::Alloca || moves_stack(n->a) || moves_stack(n->b) || moves_stack(n->c) || std::ranges::any_of(n->arguments, [](const Node* a) { return moves_stack(a); });
    }
    // The value of an argument kept in the frame, as a node that loads it.
    Node* kept(const Node* n) {
        const int t = temporary(std::max(size_of(n->type), 4), is_float(n->type));
        Node* at = f_.make(Op::LocalAddress, Type::U32);
        at->value = t;
        assign(f_.make(Op::Assign, n->type, at, const_cast<Node*>(n)), false);
        return f_.make(Op::Load, n->type, at);
    }

    // Whether ESP is not always as far from EBP as the code says: with _alloca, and in what the exceptions' dispatcher calls. A call that leaves it somewhere
    // has what it was in the frame.
    bool moves_stack_itself() {
        if (!may_move_stack_)
            may_move_stack_ = !is_shortened_ || has_exceptions() || std::ranges::any_of(f_.pool, [](const Node& n) { return n.op == Op::Alloca || n.op == Op::InPlace; });
        return *may_move_stack_;
    }
    int place_of_stack() {
        keeps_stack_ = true;
        if (stacks_kept_ == stacks_.size()) {
            stacks_.push_back(room(4));
            rooms_.back().is_volatile = true;
        }
        return stacks_[stacks_kept_++];
    }
    Operand kept_stack(int at) const {
        Operand o = frame(at);
        o.is_volatile = true;
        return o;
    }

    // Called; the result is in its registers. For a record: where it is in the frame, or 0 when EAX says it.
    int calls(const Node* n) {
        nothing_is_live();
        std::vector<Node*> arguments = n->arguments;
        for (Node*& a : arguments)
            if (moves_stack(a) && a->type != Type::Record) a = kept(a);
        if ((n->op == Op::InPlace || n->passing != nullptr) && std::ranges::any_of(arguments, [](const Node* a) { return a->op == Op::MakeArgument; }))
            throw std::logic_error("an argument made in its place, for a convention of its own");
        if (n->op == Op::InPlace) return in_place_code(n, arguments);
        Node* function = n->a;
        const bool named = function->op == Op::GlobalAddress;
        if (!named && !is_place(function)) function = kept(function);
        if (n->passing != nullptr) return call_by(n, function, std::move(arguments));
        std::vector<std::size_t> passed;      // the first of them in ECX, the second in EDX
        for (std::size_t i = 0; i < arguments.size() && passed.size() < (n->fastcall ? 2U : n->this_in_ecx ? 1U : 0U); ++i) {
            if (in_a_register(arguments[i])) passed.push_back(i);
            else if (n->this_in_ecx) break;
        }
        const int before = n->pops_unknown && moves_stack_itself() ? place_of_stack() : 0;
        if (before != 0) emit(Mop::Mov, kept_stack(before), in(ESP));
        int bytes = 0;
        for (std::size_t i = arguments.size(); i-- > 0;)
            if (std::ranges::find(passed, i) == passed.end()) bytes += push(arguments[i]);
        int place_of = 0;
        const bool by_place = n->type == Type::Record && (n->value != 0 || !in_registers(n->size));      // (value: C++, always by its place)
        if (n->type == Type::Record) place_of = lasting(n->size);
        if (by_place) {
            const Reg r = take();
            emit(Mop::Lea, in(r), frame(place_of));
            emit(Mop::Push, in(r));
            release(r);
            bytes += 4;
        }
        if (passed.size() == 2) {      // (the second is worked out first, as those on the stack are from last to first)
            const Node *first = arguments[passed[0]], *second = arguments[passed[1]];
            if (!can_wait(first, 1)) {
                if (second->op != Op::Constant) second = kept(second);
                move_to(ECX, ints(first));
                move_to(EDX, ints(second));
            } else {
                move_to(EDX, ints(second));
                move_to(ECX, ints(first));
            }
        } else if (passed.size() == 1) move_to(ECX, ints(arguments[passed[0]]));
        const RegSet given = std::exchange(live_, RegSet{0});
        if (named) call(function->symbol, n->callee_pops ? bytes : 0);
        else emit(Mop::CallThrough, direct(function->a)).pushed = n->callee_pops ? bytes : 0;
        code_.back().takes = given;
        code_.back().pops_unknown = n->pops_unknown && bytes != 0 && before == 0;
        if (before != 0) {
            emit(Mop::Mov, in(ESP), kept_stack(before));
            --stacks_kept_;
        } else if (!n->callee_pops) take_off(bytes);
        if (n->type != Type::Record || by_place) return 0;
        store_result(place_of, n->size);
        return place_of;
    }
    // Called by a convention of its own.
    int call_by(const Node* n, const Node* function, std::vector<Node*> arguments) {
        const Passing& p = *n->passing;
        const bool keeps_ebp = (p.keeps & bit(EBP)) != 0;
        if (!keeps_ebp) emit(Mop::Push, in(EBP));
        const int place_of = n->type == Type::Record ? lasting(n->size) : 0;
        const bool by_place = n->type == Type::Record && (n->value != 0 || !in_registers(n->size));
        const int bytes = push_arguments(p, arguments, by_place ? place_of : 0);
        // (with an argument in EBP the frame is gone when the call is made)
        Reg through = kNoReg;
        if (function->op != Op::GlobalAddress && has_ebp(p)) {
            RegSet busy = static_cast<RegSet>(1U << ESP | 1U << EBP);
            for (const Parts& a : p.arguments)
                for (const Part& part : a)
                    if (part.reg != kNoReg) busy |= bit(part.reg);
            if (by_place && p.record != kNoReg) busy |= bit(p.record);
            const auto free = static_cast<unsigned>(static_cast<RegSet>(~busy));
            if (free == 0) throw std::logic_error("no register for the function's address");
            through = static_cast<Reg>(std::countr_zero(free));
            emit(Mop::Mov, in(through), direct(function->a));
        }
        load_arguments(p, arguments, by_place ? place_of : 0);
        live_ = 0;
        const int taken = n->callee_pops ? bytes : 0;
        if (function->op == Op::GlobalAddress) call(function->symbol, taken);
        else emit(Mop::CallThrough, through != kNoReg ? in(through) : direct(function->a)).pushed = taken;
        tell_registers(p);
        after_call(p, n->callee_pops ? 0 : bytes);
        if (by_place) return place_of;
        take_result(p, n->type, n->size, place_of);
        return place_of;
    }
    static bool has_ebp(const Passing& p) {
        return std::ranges::any_of(p.arguments, [](const Parts& a) { return a.size() == 1 && a[0].reg == EBP; });
    }
    // Those that go on the stack, the others put where nothing has to be worked out any more. The bytes pushed. `place`: of a record that comes back, or 0.
    int push_arguments(const Passing& p, std::vector<Node*>& arguments, int place) {
        const auto parts = [&p](std::size_t i) -> const Parts* { return i < p.arguments.size() && !p.arguments[i].empty() ? &p.arguments[i] : nullptr; };
        for (std::size_t i = 0; i < arguments.size(); ++i) {
            const Parts* to = parts(i);
            if (to == nullptr) continue;
            const Node* n = bare(arguments[i]);
            const bool ready = is_float(n->type) ? is_float_leaf(n) && (n->op == Op::Load || (*to)[0].reg == kNoReg)
                                                 : is_leaf(n) && (!is_address(n) || ((*to).size() == 1 && (*to)[0].size == 4));
            if (!ready) arguments[i] = kept(arguments[i]);
        }
        int bytes = 0;
        for (std::size_t k = 0; k < arguments.size(); ++k) {
            const std::size_t i = p.first_to_last ? k : arguments.size() - 1 - k;
            if (parts(i) == nullptr) bytes += push(arguments[i]);
            else if (p.reserves) {
                emit(Mop::Sub, in(ESP), codegen32::number(bytes_of(arguments[i])));
                bytes += bytes_of(arguments[i]);
            }
        }
        if (place != 0 && p.record == kNoReg) {
            const Reg r = take();
            emit(Mop::Lea, in(r), frame(place));
            emit(Mop::Push, in(r));
            release(r);
            bytes += 4;
        }
        return bytes;
    }
    void load_arguments(const Passing& p, const std::vector<Node*>& arguments, int place) {
        const std::size_t count = std::min(arguments.size(), p.arguments.size());
        for (std::size_t i = count; i-- > 0;)      // (the first is on top)
            if (!p.arguments[i].empty() && p.arguments[i][0].reg == kNoReg) floating({static_cast<std::uint8_t>(arguments[i]->type == Type::F32 ? 0xD9 : 0xDD)}, float_leaf(arguments[i]), 0);
        if (place != 0 && p.record != kNoReg) emit(Mop::Lea, in(p.record), frame(place));
        for (const int turn : {0, 1, 2})      // (AH after AL, which is loaded with its whole register; EBP last)
            for (std::size_t i = 0; i < count; ++i) {
                int at = 0;
                for (const Part& part : p.arguments[i]) {
                    if (part.reg != kNoReg && turn == (part.reg == EBP ? 2 : part.high ? 1 : 0)) load_argument(part, bare(arguments[i]), at);
                    at += part.size;
                }
            }
    }
    void load_argument(const Part& p, const Node* n, int at) {
        used_ |= bit(p.reg);
        if (n->op == Op::Constant) {
            const auto v = static_cast<std::uint64_t>(n->value) >> (8 * at);
            if (p.high) raw({static_cast<std::uint8_t>(0xB0 + byte_register(p)), static_cast<std::uint8_t>(v)});
            else emit(Mop::Mov, in(p.reg), codegen32::number(static_cast<std::int32_t>(p.size == 4 ? v : p.size == 2 ? v & 0xFFFF : v & 0xFF)));
        } else if (is_address(n)) {
            const Operand o = direct(n);
            if (o.base != kNoReg) emit(Mop::Lea, in(p.reg), o);
            else emit(Mop::Mov, in(p.reg), leaf(n));
        } else {
            const int size = size_of(n->type);
            if (at >= size) return load_argument(p, f_.constant(Type::I32, 0), 0);
            load_part(p, above(direct(n->a), at), std::min(p.size, size - at), is_signed(n->type));
        }
    }
    void after_call(const Passing& p, int bytes) {
        if (p.loses_ds) raw({0x16, 0x1F});      // push ss; pop ds
        if (p.loses_es) raw({0x16, 0x07});
        take_off(bytes);
        if (!(p.keeps & bit(EBP))) emit(Mop::Pop, in(EBP));
        for (const Reg r : {EBX, ESI, EDI})
            if (!(p.keeps & bit(r))) used_ |= bit(r);
    }
    // The result to where the rest looks for it.
    void take_result(const Passing& p, Type type, int size, int place) {
        if (type == Type::Record) return p.result.empty() ? store_result(place, std::min(size, 8)) : store_parts(p.result, place);
        if (in_usual_place(p.result, type, size_of(type))) return;
        if (p.result.size() == 1 && !p.result[0].high && !is_float(type)) return static_cast<void>(emit(Mop::Mov, in(EAX), in(p.result[0].reg)));
        const int t = temporary(8);
        store_parts(p.result, t);
        if (is_float(type)) return floating({static_cast<std::uint8_t>(type == Type::F32 ? 0xD9 : 0xDD)}, frame(t), 0);
        emit(Mop::Mov, in(EAX), frame(t));
        if (is_long(type)) emit(Mop::Mov, in(EDX), frame(t + 4));
    }
    // (a record that was returned is there until the function ends: its address may be used later in the statement)
    int lasting(int size) { return room(size); }
    void take_off(int bytes) { if (bytes != 0) emit(Mop::Add, in(ESP), codegen32::number(bytes)); }
    void store_result(int at, int size) {
        emit(Mop::Mov, frame(at), in(EAX), std::min(size, 4));
        if (size == 8) emit(Mop::Mov, frame(at + 4), in(EDX));
    }

    int in_place_code(const Node* n, const std::vector<Node*>& given) {
        const InPlaceCode& c = *n->code;
        has_code_ = true;
        if (c.writes == 0xFF) saves_all_ = true;
        else used_ |= static_cast<RegSet>(c.writes & (bit(EBX) | bit(ESI) | bit(EDI)));
        std::vector<Node*> arguments = given;
        const Passing* const p = n->passing;
        const bool keeps_ebp = p == nullptr || (p->keeps & bit(EBP)) != 0;
        if (!keeps_ebp) emit(Mop::Push, in(EBP));
        const int place = p != nullptr && n->type == Type::Record ? lasting(n->size) : 0;
        const int by_place = n->value != 0 || !in_registers(n->size) ? place : 0;
        int bytes = 0;
        if (p != nullptr) {
            bytes = push_arguments(*p, arguments, by_place);
            load_arguments(*p, arguments, by_place);
            live_ = 0;
        } else bytes = hand_over(c, arguments);
        const std::size_t begin = code_.size();
        put_code(c);
        if (p != nullptr) {
            for (std::size_t i = begin; i < code_.size(); ++i)
                if (code_[i].is_assembly)
                    for (const Parts& a : p->arguments)
                        for (const Part& part : a)
                            if (part.reg != kNoReg) code_[i].takes |= bit(part.reg);
            after_call(*p, c.caller_pops ? bytes : 0);
            if (by_place == 0) take_result(*p, n->type, n->size, place);
            return place;
        }
        if (c.result != 0 && c.result != bit(EAX) && std::popcount(static_cast<unsigned>(c.result)) == 1 && in_a_register(n))
            emit(Mop::Mov, in(EAX), in(static_cast<Reg>(std::countr_zero(static_cast<unsigned>(c.result)))));
        if (c.caller_pops) take_off(bytes);
        if (n->type != Type::Record) return 0;
        const int t = lasting(n->size);
        store_result(t, std::min(n->size, 8));
        return t;
    }
    int hand_over(const InPlaceCode& c, std::vector<Node*>& arguments) {
        for (std::size_t i = 0; i < arguments.size(); ++i)
            if (i < c.arguments.size() && c.arguments[i] != 0 && !is_leaf(arguments[i])) arguments[i] = kept(arguments[i]);
        int bytes = 0;
        for (std::size_t i = arguments.size(); i-- > 0;)
            if (i >= c.arguments.size() || c.arguments[i] == 0) bytes += push(arguments[i]);
        for (std::size_t i = 0; i < arguments.size() && i < c.arguments.size(); ++i) {
            bool high = false;
            for (const Reg r : {EAX, EBX, ECX, EDX, ESI, EDI}) {      // (the low half of 8 bytes in the first)
                if (!(c.arguments[i] & bit(r))) continue;
                const Operand o = leaf(arguments[i], high);
                const int size = size_of(arguments[i]->type);
                if (o.is_memory() && size < 4) emit(is_signed(arguments[i]->type) ? Mop::MovSign : Mop::MovZero, in(r), o, size);
                else emit(Mop::Mov, in(r), o);
                high = true;
            }
        }
        return bytes;
    }
    void put_code(const InPlaceCode& c) {
        // What EAX, ECX and EDX hold goes on into it from the statement before and from one piece to the next, but not from several ways that meet.
        bool goes_on = code_.size() <= 1 || code_.back().op != Mop::Label;
        Ins now;
        now.op = Mop::Raw;
        const auto done = [&] {
            if (now.bytes.empty()) return;
            now.part = part_;
            now.is_assembly = true;
            now.takes = goes_on ? kLostInCall : RegSet{0};
            goes_on = true;
            now.changes = static_cast<RegSet>(kLostInCall | (c.writes & (bit(EBX) | bit(ESI) | bit(EDI))));
            code_.push_back(std::exchange(now, Ins{}));
            now.op = Mop::Raw;
        };
        std::size_t at = 0, next_label = 0;
        const auto copy = [&](std::size_t end) {
            while (next_label < c.labels.size() && c.labels[next_label].at <= end) {
                const InPlaceCode::Label& l = c.labels[next_label++];
                now.bytes.insert(now.bytes.end(), c.bytes.begin() + static_cast<std::ptrdiff_t>(at), c.bytes.begin() + static_cast<std::ptrdiff_t>(l.at));
                at = l.at;
                done();
                label(l.label);
            }
            now.bytes.insert(now.bytes.end(), c.bytes.begin() + static_cast<std::ptrdiff_t>(at), c.bytes.begin() + static_cast<std::ptrdiff_t>(end));
            at = end;
        };
        std::vector<InPlaceCode::Patch> patches = c.patches;
        std::ranges::stable_sort(patches, {}, &InPlaceCode::Patch::at);
        for (const InPlaceCode::Patch& p : patches) {
            if (p.label >= 0 && p.shortens && jump_in_code(c, p, copy, done)) {
                at = p.at + 4;
                continue;
            }
            copy(p.at);
            const std::int32_t value = p.plus + (p.local >= 0 ? offsets_[static_cast<std::size_t>(p.local)] : 0);
            if (p.local >= 0 && p.modrm != 0 && value >= -128 && value <= 127) {      // (mod 2 made mod 1)
                std::uint8_t& modrm = now.bytes[now.bytes.size() - static_cast<std::size_t>(p.modrm)];
                modrm = static_cast<std::uint8_t>((modrm & 0x3F) | 0x40);
                now.bytes.push_back(static_cast<std::uint8_t>(value));
            } else {
                const int size = p.section ? 2 : p.size;
                has_hidden_jump_ = has_hidden_jump_ || p.label >= 0;
                now.patches.push_back({now.bytes.size(), p.relative, p.symbol, value, p.label, size, p.section});
                now.bytes.resize(now.bytes.size() + static_cast<std::size_t>(size));
            }
            at = p.at + static_cast<std::size_t>(p.section ? 2 : p.size);
        }
        copy(c.bytes.size());
        done();
    }
    // A jump of 5 or 6 bytes as one of the generator's, which are as short as they can be.
    bool jump_in_code(const InPlaceCode& c, const InPlaceCode::Patch& p, const auto& copy, const auto& done) {
        const bool plain = p.at >= 1 && c.bytes[p.at - 1] == 0xE9;
        const bool conditional = p.at >= 2 && c.bytes[p.at - 2] == 0x0F && (c.bytes[p.at - 1] & 0xF0) == 0x80;
        if (!plain && !conditional) return false;
        copy(p.at - (conditional ? 2 : 1));
        done();
        if (conditional) jump_if(static_cast<Condition>(c.bytes[p.at - 1] & 0x0F), p.label);
        else jump(p.label);
        code_.back().written = true;
        return true;
    }

    // --- statements ---
    // An expression for what it does.
    void effects(const Node* n) {
        switch (n->op) {
        case Op::Constant: case Op::Number: case Op::LocalAddress: case Op::GlobalAddress: case Op::ThreadAddress: return;
        case Op::Comma: effects(n->a); return effects(n->b);
        case Op::Cast: return effects(n->a);
        case Op::State: emit(Mop::Mov, frame(kState), codegen32::number(static_cast<std::int32_t>(n->value)), n->size == 1 ? 1 : 4); return;
        case Op::RunCleanup: emit(Mop::CallLabel).label = numbered(cleanups_, n->value); return;
        case Op::Assign: assign(n, false); return;
        case Op::Update: update(n, false); return;
        case Op::Fill: case Op::Move: return strings(n);
        case Op::Absolute: case Op::Length: return effects(n->a);
        case Op::Choose: {
            const int other = labels_++, end = labels_++;
            branch(n->a, other, false);
            effects(n->b);
            jump(end);
            label(other);
            effects(n->c);
            return label(end);
        }
        case Op::AndAnd: case Op::OrOr: {
            const int end = labels_++;
            branch(n->a, end, n->op == Op::OrOr);
            effects(n->b);
            return label(end);
        }
        case Op::Call: case Op::InPlace:
            calls(n);
            if (is_float(n->type)) floating({0xDD, 0xD8});
            return;
        default: break;
        }
        if (n->type == Type::Record) release(record(n));
        else if (is_float(n->type)) {
            floats(n);
            floating({0xDD, 0xD8});
            --depth_;
        } else if (is_long(n->type)) release(pairs(n));
        else release(ints(n));
    }

    void result(const Node* n) {
        if (f_.result == Type::Void) return effects(n);
        if (f_.result == Type::Record) {
            const Reg from = record(n);
            if (by_pointer()) {
                copy_bytes(loaded(result_place_), from, f_.result_size);
                emit(Mop::Mov, in(EAX), result_place_);
                return;
            }
            if (f_.result_size == 8) {
                const Pair p = move_to_result(loaded_pair(memory(from, 0)));
                return release(p);
            }
            release(from);
            emit(Mop::Mov, in(EAX), memory(from, 0), f_.result_size);
        } else if (is_float(f_.result)) {
            floats(n);
            --depth_;
        } else if (is_long(f_.result)) release(move_to_result(pairs(n)));
        else release(move_to(EAX, ints(n)));
    }
    void return_of(const Step& s) {
        if (s.value != nullptr) result(s.value);
        if (keeping_ != nullptr)
            for (std::size_t k = 0; k < keeping_->locals.size(); ++k)
                if (s.value != nullptr && is_float(f_.result)) floating({0xDD, 0xD9});      // fstp st(1): the result stays
                else drop_top();
        if (s.unwinds) {
            const bool there = s.value != nullptr && f_.result != Type::Void && !(f_.result == Type::Record && by_pointer());
            const bool eight = is_long(f_.result) || (f_.result == Type::Record && f_.result_size == 8);
            const int t = there || s.value != nullptr ? temporary(8) : 0;
            if (there && is_float(f_.result)) floating({0xDD}, frame(t), 3);
            else if (t != 0) {
                emit(Mop::Mov, frame(t), in(EAX));
                if (eight) emit(Mop::Mov, frame(t + 4), in(EDX));
            }
            unwind(-1);
            if (there && is_float(f_.result)) floating({0xDD}, frame(t), 0);
            else if (t != 0) {
                emit(Mop::Mov, in(EAX), frame(t));
                if (eight) emit(Mop::Mov, in(EDX), frame(t + 4));
            }
        }
        jump(exit_);
    }
    void unwind(int to) {
        if (std::ranges::none_of(f_.scopes, &Scope::is_finally)) {
            emit(Mop::Mov, frame(at_.scope), codegen32::number(to));
            return;
        }
        emit(Mop::Push, codegen32::number(to));
        emit(Mop::Lea, in(EAX), frame(at_.previous));
        emit(Mop::Push, in(EAX));
        call("_local_unwind2");
        take_off(8);
    }

    void through_table(Reg r, const Search& k) {
        if (k.number != 0) emit(Mop::Sub, in(r), codegen32::number(k.number));
        const std::size_t count = k.places.empty() ? k.targets.size() : k.places.size();
        emit(Mop::Cmp, in(r), codegen32::number(static_cast<std::int32_t>(count - 1)));
        jump_if(Condition::Above, k.label);
        const int table = tables_++;
        Reg by = r;
        if (!k.places.empty()) {
            by = take();
            if (f_.gives_registers) emit(Mop::MovZero, in(by), memory(r, 0, bytes_of_table(table)), 1);
            else {
                emit(Mop::Xor, in(by), in(by));
                emit(Mop::Mov, in(by), memory(r, 0, bytes_of_table(table)), 1);
            }
        }
        Operand at;
        at.kind = Operand::Kind::Memory;
        at.index = by;
        at.scale = 4;
        at.symbol = addresses_of_table(table);
        Ins& i = emit(Mop::JumpTable, at);
        i.label = table;
        i.targets = k.targets;
        i.places = k.places;
        if (by != r) release(by);
    }
    void choose_case(const Step& s) {
        const int skip = labels_++;
        const int otherwise = s.label >= 0 ? s.label : skip;
        if (is_long(s.value->type)) {
            const Pair p = pairs(s.value);
            for (const Case& c : s.cases) {
                const int next = labels_++;
                emit(Mop::Cmp, in(p.low), codegen32::number(static_cast<std::int32_t>(c.value)));
                jump_if(Condition::NotEqual, next);
                emit(Mop::Cmp, in(p.high), codegen32::number(static_cast<std::int32_t>(c.value >> 32)));
                jump_if(Condition::Equal, c.label);
                label(next);
            }
            release(p);
            jump(otherwise);
            return label(skip);
        }
        const Reg r = ints(s.value);
        std::vector<codegen16::Case> cases;
        for (const Case& c : s.cases) cases.push_back({static_cast<std::uint32_t>(c.value), c.label});
        if (cases.empty()) jump(otherwise);
        else
            for (const Search& k : plan_switch(cases, otherwise, is_signed(s.value->type), f_.favour_size, labels_)) switch (k.kind) {
                case Search::Kind::Compare: emit(Mop::Cmp, in(r), codegen32::number(k.number)); break;
                case Search::Kind::JumpIf: jump_if(k.condition, k.label); break;
                case Search::Kind::Jump: jump(k.label); break;
                case Search::Kind::Label: label(k.label); break;
                case Search::Kind::Table: through_table(r, k); break;
                }
        release(r);
        label(skip);
    }

    void statement(const Step& s) {
        const auto scope = static_cast<std::size_t>(s.label);
        switch (s.kind) {
        case Step::Kind::Evaluate: effects(s.value); break;
        case Step::Kind::Label: label(s.label); break;
        case Step::Kind::Jump: jump(way_to(s.label)); break;
        case Step::Kind::Branch: branch(s.value, way_to(s.label), s.when); break;
        case Step::Kind::Switch: choose_case(s); break;
        case Step::Kind::Return: return_of(s); break;
        case Step::Kind::SetScope: emit(Mop::Mov, frame(at_.scope), codegen32::number(s.label)); break;
        case Step::Kind::Unwind: unwind(s.label); break;
        case Step::Kind::Filter:
            begin_part();
            label(filters_.at(scope));
            emit(Mop::Mov, in(EAX), frame(at_.pointers));
            emit(Mop::Mov, in(EAX), memory(EAX, 0));
            emit(Mop::Mov, in(EAX), memory(EAX, 0));
            emit(Mop::Mov, frame(code_of(s.label)), in(EAX));
            break;
        case Step::Kind::FilterEnd:
            release(move_to(EAX, ints(s.value)));
            emit(Mop::ReturnPart).takes = bit(EAX);
            end_part();
            label(handlers_.at(scope));
            emit(Mop::Mov, in(ESP), frame(at_.stack));
            break;
        case Step::Kind::Finally:
            ends_.push_back(labels_++);
            emit(Mop::CallLabel).label = handlers_.at(scope);
            jump(ends_.back());
            begin_part();
            label(handlers_.at(scope));
            break;
        case Step::Kind::EndFinally:
            emit(Mop::ReturnPart);
            end_part();
            label(ends_.back());
            ends_.pop_back();
            break;
        case Step::Kind::Cleanup:
            // (it is called in the midst of a statement too: its values wait in places of their own)
            apart_ = true;
            std::swap(waiting_, waiting_of_cleanups_);
            begin_part();
            label(numbered(cleanups_, s.label));
            break;
        case Step::Kind::EndCleanup:
            emit(Mop::ReturnPart);
            end_part();
            std::swap(waiting_, waiting_of_cleanups_);
            break;
        case Step::Kind::Catch:
            apart_ = true;
            begin_part(true);
            label(numbered(catches_, s.label));
            if (s.has_try) emit(Mop::Mov, frame(kStackOfCpp), in(ESP));
            break;
        case Step::Kind::EndCatch:
            address_inside({0xB8}, s.label);
            code_.back().changes = bit(EAX);
            goes_on_.push_back(s.label);
            emit(Mop::ReturnPart).takes = bit(EAX);
            end_part();
            break;
        }
        nothing_is_live();
        if (depth_ != (keeping_ == nullptr ? 0 : static_cast<int>(keeping_->locals.size()))) throw std::logic_error("a float is left on the stack");
        for (Waiting& w : waiting_) w.taken = false;
    }

    // The parts of the function that are called.
    void begin_part(bool is_handler = false) {
        outer_parts_.push_back(part_);
        part_ = static_cast<int>(is_handler_.size());
        is_handler_.push_back(is_handler);
    }
    void end_part() {
        part_ = outer_parts_.back();
        outer_parts_.pop_back();
    }

    struct Waiting {
        int size, offset;
        bool taken, of_float;
    };

    Function& f_;
    std::vector<Ins> code_;
    int labels_ = 0;
    int exit_ = 0;
    std::vector<Reg> saved_;    // what the function pushes on its way in, known when its body is
    int result_waits_ = 0;      // the place of a result on its way to registers of its own
    int tables_ = 0;
    bool apart_ = false;               // in a cleanup or a handler, which stand behind the function's own code
    RegSet live_ = 0, used_ = 0;
    int depth_ = 0;                    // the floats on the processor's stack
    std::vector<KeptFloats> loops_;    // those that keep variables there
    const KeptFloats* keeping_ = nullptr;           // ... the one that it is in
    std::vector<std::pair<int, int>> ways_out_;     // ... a label outside, and where what is kept is stored for it
    int size_ = 0;                     // of the frame
    std::optional<MachineCode::NoFrame> no_frame_;     // ... and its stack
    std::vector<MachineCode::Home> homes_;      // of the rooms, when the code went by way of shorten.hpp
    std::vector<int> offsets_;         // of each local from EBP
    std::vector<FramedCode::Place> rooms_;      // everything that has a place in the frame
    std::vector<int> rooms_of_locals_;
    std::vector<Waiting> waiting_, waiting_of_cleanups_;
    std::vector<int> cleanups_, catches_;      // C++: the label of each
    int handler_ = 0;
    std::size_t handler_at_ = 0;       // where its code begins in code_
    int part_ = 0;
    std::vector<int> outer_parts_;
    std::vector<bool> is_handler_{false};      // of each part: a handler of C++
    std::vector<int> goes_on_;         // the labels where the function goes on after a handler
    const bool is_ready_ = false;      // the trees are as this generator wants them
    bool is_shortened_ = false;        // ... unless something against it is met on the way
    PlacesOfScopes at_ = kNew;
    Operand result_place_;             // where the address is that a record goes to
    std::vector<bool> named_in_code_;       // of each local
    bool has_hidden_jump_ = false, is_kept_ = false;
    bool has_code_ = false, saves_all_ = false, moves_stack_ = false, framed_ = true;
    std::vector<int> stacks_;       // where ESP is kept while a call is made that may leave it elsewhere, for each that is made inside of another's arguments
    std::size_t stacks_kept_ = 0;
    std::optional<bool> may_move_stack_;
    bool keeps_stack_ = false;
    std::vector<int> filters_, handlers_, codes_, ends_;
};

}  // namespace

Result generate(Function& function, std::string* steps) {
    const std::size_t told = steps == nullptr ? 0 : steps->size();
    try {
        return Generator(function).run(steps);
    } catch (const HasNoPlace& why) {
        if (steps != nullptr) steps->resize(told);
        return Generator(function, why).run(steps);
    }
}
bool is_better_in_loops(Function& function) { return Generator(function).is_better_in_loops(); }

}  // namespace cb::build::codegen32::whole
