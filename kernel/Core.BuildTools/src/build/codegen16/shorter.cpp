#include "build/codegen16/shorter.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <utility>

#include "build/codegen16/allocate.hpp"

namespace cb::build::codegen16 {

namespace {

bool among(const Registers& some, Reg r) { return std::ranges::find(some, r) != some.end(); }
bool is_word_register(const Operand& o) { return o.is_register() && o.part == Operand::Part::Word && !is_segment(o.reg); }
bool ends_block(const Ins& ins) {
    return ins.op == Mop::Label || ins.op == Mop::Jump || ins.op == Mop::JumpIf || ins.op == Mop::JumpTable || ins.op == Mop::Return || ins.op == Mop::Call ||
           ins.op == Mop::CallThrough || ins.op == Mop::Movs || ins.op == Mop::RepMovs || ins.op == Mop::Stos || ins.op == Mop::RepStos || ins.op == Mop::RepneScas ||
           ins.op == Mop::InPlace;
}

// Code that instructions are taken out of, one after the other from its beginning to its end: the room they leave stays where the last one was, and
// what is behind it is not moved each time.
class CodeWithGap {
public:
    explicit CodeWithGap(std::vector<Ins>& code) : code_(code) {}
    std::size_t size() const { return code_.size() - room_; }
    Ins& operator[](std::size_t i) { return code_[i < gap_ ? i : i + room_]; }
    const Ins& operator[](std::size_t i) const { return code_[i < gap_ ? i : i + room_]; }
    void erase(std::size_t at) {
        const auto from = [&](std::size_t n) { return code_.begin() + static_cast<std::ptrdiff_t>(n); };
        if (room_ == 0) gap_ = at;
        else if (at < gap_) std::move_backward(from(at), from(gap_), from(gap_ + room_));
        else std::move(from(gap_ + room_), from(at + room_), from(gap_));
        gap_ = at;
        ++room_;
    }
    // The code without room in it.
    std::vector<Ins>& whole() {
        const auto from = code_.begin() + static_cast<std::ptrdiff_t>(gap_);
        code_.erase(from, from + static_cast<std::ptrdiff_t>(room_));
        gap_ = room_ = 0;
        return code_;
    }

private:
    std::vector<Ins>& code_;
    std::size_t gap_ = 0, room_ = 0;
};

class Shortener {
public:
    Shortener(Body& body, const LocalFacts& locals, int processor) : code_(body.code), labels_(body.labels), locals_(locals), processor_(processor) {}

    bool run() {
        bool changed = false;
        for (bool again = true; again;) {
            again = false;
            live_ = std::make_unique<Liveness>(code_.whole(), labels_, kFirstVirtual);
            removed_ = 0;
            for (std::size_t i = 0; i < code_.size();) {
                next_ = i + 1;
                again = use_directly(i) || test_halves(i) || into_address(i) || straight_to(i) || address_itself(i) || tested_already(i) || taken_twice(i) || made_to_be_tested(i) || test_together(i) || load_together(i) || again;
                i = next_;
            }
            changed = changed || again;
        }
        code_.whole();
        for (std::size_t i = 0; i + 2 < code_.size(); ++i) address_first(i);
        return changed;
    }

private:
    // (what is wanted was worked out before anything was taken out)
    bool wanted(std::size_t at, Reg r) const { return live_->after(at + removed_, r); }
    // Takes out the instruction at `at`, for a change that goes as far as `last`: up to there it is not known any more what is wanted.
    void drop(std::size_t at, std::size_t last) {
        code_.erase(at);
        ++removed_;
        next_ = last;
    }

    // Whether two places in memory have nothing in common for certain.
    bool apart(const Operand& a, int size_a, const Operand& b, int size_b) const {
        if (a.is_volatile || b.is_volatile) return false;   // (the caller's frame is one, and the parameters are in it)
        const auto by_name = [](const Operand& m) { return m.index == kNoReg && m.segment == kNoReg && (m.local >= 0 || (m.base == kNoReg && m.symbol != 0)); };
        const auto is_private = [&](const Operand& m) { return m.local >= 0 && m.index == kNoReg && locals_.is_private[static_cast<std::size_t>(m.local)]; };
        const auto place = [&](const Operand& m) { return m.local >= 0 ? locals_.place[static_cast<std::size_t>(m.local)] : -1; };
        if (by_name(a) && by_name(b)) return place(a) != place(b) || a.symbol != b.symbol || a.value + size_a <= b.value || b.value + size_b <= a.value;
        return is_private(a) != is_private(b) && (is_private(a) ? b.local < 0 : a.local < 0);
    }
    // Whether what `x` holds is the same after `ins` as before it.
    bool keeps(const Ins& ins, const Operand& x) const {
        const Effects e = effects_of(ins);
        if (x.is_register()) return !among(e.writes, x.reg);
        if (!x.is_memory()) return true;
        for (const Reg r : {x.base, x.index, x.segment})
            if (r != kNoReg && among(e.writes, r)) return false;
        if (!e.writes_memory || ins.op == Mop::Push) return true;
        constexpr int kMostOfFloat = 10;        // (an instruction of the 8087 does not say how much it stores)
        return ins.a.is_memory() && apart(ins.a, ins.op == Mop::X87 ? kMostOfFloat : ins.size, x, 2);
    }

    // `mov ax,X` for one instruction further on, that can have X itself.
    bool use_directly(std::size_t i) {
        const Ins& load = code_[i];
        if (load.op != Mop::Mov || load.size != 2 || !is_word_register(load.a) || load.b.is_volatile || load.b.reg == SP) return false;
        const Reg r = load.a.reg;
        const Operand x = load.b;
        for (std::size_t k = i + 1; k < code_.size(); ++k) {
            Ins& use = code_[k];
            const Effects e = effects_of(use);
            if (among(e.reads, r) || among(e.writes, r)) {
                if (!among(e.reads, r)) return false;   // (nothing reads it: `drop_unread` sees to that)
                if (wanted(k, r) && !among(e.writes, r)) return false;
                if (!takes(use, r, x)) return false;
                drop(i, k);
                return true;
            }
            if (ends_block(use) || !keeps(use, x)) return false;
        }
        return false;
    }
    // Puts `x` in the place of the register, when the instruction can have it there and is not longer with it than both were.
    bool takes(Ins& use, Reg r, const Operand& x) const {
        const Operand whole = in(r);
        const auto reaches = [&](const Operand& m) { return m.is_memory() && (m.base == r || m.index == r || m.segment == r); };
        if (reaches(use.a) || reaches(use.b) || use.size != 2) return false;
        if (use.op == Mop::Push && use.a == whole) {
            if (processor_ < 1 && x.is_immediate()) return false;   // (the 8086 pushes no numbers)
            use.a = x;
            return true;
        }
        if (use.op != Mop::Mov || !(use.b == whole)) return false;
        if (use.a.is_memory()) {   // (a number takes two bytes in the place of the register's code)
            if (x.is_memory()) return false;
        } else if (is_segment(use.a.reg) && (x.is_immediate() || (x.is_register() && is_segment(x.reg)))) return false;
        use.b = x;
        return true;
    }

    // `mov [m],ax; mov ax,dx; or ax,[m]`: AX is still there to be added to.
    bool test_halves(std::size_t i) {
        if (i + 1 >= code_.size() || i == 0) return false;
        const Ins &load = code_[i], &both = code_[i + 1];
        if (load.op != Mop::Mov || load.size != 2 || !(load.a == in(AX)) || !is_word_register(load.b)) return false;
        if (both.op != Mop::Or || both.size != 2 || !(both.a == in(AX)) || !both.b.is_memory() || both.b.is_volatile) return false;
        for (std::size_t k = i; k-- > 0;) {
            const Ins& store = code_[k];
            if (store.op == Mop::Mov && store.size == 2 && store.a == both.b && store.b == in(AX)) {
                code_[i + 1].b = load.b;
                drop(i, i + 1);
                return true;
            }
            if (ends_block(store) || !keeps(store, both.b) || !keeps(store, in(AX))) return false;
        }
        return false;
    }

    // `add bx,5; mov ax,[es:bx]`: the number goes into the address, when nothing else reads the register.
    bool into_address(std::size_t i) {
        const Ins& add = code_[i];
        if ((add.op != Mop::Add && add.op != Mop::Sub && add.op != Mop::Inc && add.op != Mop::Dec) || add.size != 2 || !is_word_register(add.a) || wanted(i, FLAGS)) return false;
        const bool one = add.op == Mop::Inc || add.op == Mop::Dec;
        if (!one && !add.b.is_constant()) return false;
        if (one) return false;   // (as long as a byte in the address)
        const std::int32_t by = add.op == Mop::Add ? add.b.value : -add.b.value;
        const Reg r = add.a.reg;
        for (std::size_t k = i + 1; k < code_.size(); ++k) {
            Ins& use = code_[k];
            const Effects e = effects_of(use);
            if (!among(e.reads, r) && !among(e.writes, r)) {
                if (ends_block(use)) return false;
                continue;
            }
            Operand* m = nullptr;
            for (Operand* o : {&use.a, &use.b})
                if (o->is_memory() && (o->base == r || o->index == r) && o->base != o->index) m = o;
            if (!m || use.op == Mop::JumpTable || wanted_after(k, r, e)) return false;
            const Operand& other = m == &use.a ? use.b : use.a;
            if ((other.is_register() && other.reg == r && !(use.op == Mop::Mov && m == &use.b)) || use.op == Mop::Les) return false;
            m->value = static_cast<std::int16_t>(m->value + by);
            drop(i, k);
            return true;
        }
        return false;
    }
    bool wanted_after(std::size_t at, Reg r, const Effects& e) const { return wanted(at, r) && !among(e.writes, r); }

    // `lea ax,[si+2]; mov bx,ax`: the address goes to BX at once.
    bool straight_to(std::size_t i) {
        if (i + 1 >= code_.size() || code_[i].op != Mop::Lea || code_[i].size != 2 || !is_word_register(code_[i].a)) return false;
        const Ins& copy = code_[i + 1];
        if (copy.op != Mop::Mov || copy.size != 2 || !is_word_register(copy.a) || !(copy.b == code_[i].a) || wanted(i + 1, copy.b.reg)) return false;
        code_[i].a = copy.a;
        drop(i + 1, i);
        return true;
    }

    // `lea bx,[si+2]; mov ax,[es:bx]`: what is read through BX is read through SI, when that is shorter.
    bool address_itself(std::size_t i) {
        const Ins& load = code_[i];
        const Operand& x = load.b;
        if (load.op != Mop::Lea || load.size != 2 || !is_word_register(load.a) || !x.is_memory() || x.local >= 0 || x.symbol != 0 || x.index != kNoReg) return false;
        const Reg r = load.a.reg, from = x.base;
        if (from == r || (from != SI && from != DI && from != BX)) return false;
        const std::int32_t by = x.value;
        const auto room = [](std::int32_t v) { return v == 0 ? 0 : v >= -128 && v < 128 ? 1 : 2; };
        const auto stepped = [&](const Operand& m) { return static_cast<std::int16_t>(m.value + by); };
        int longer = 0;
        std::vector<Operand*> uses;
        for (std::size_t k = i + 1; k < code_.size(); ++k) {
            Ins& use = code_[k];
            if (ends_block(use)) return false;
            const Effects e = effects_of(use);
            if (among(e.reads, r)) {
                Operand* m = nullptr;
                for (Operand* o : {&use.a, &use.b}) {
                    if (o->is_memory() && o->base == r && o->index == kNoReg && o->local < 0 && o->symbol == 0) m = o;
                    else if (o->is_register() && o->reg == r && !(o == &use.a && (use.op == Mop::Mov || use.op == Mop::Les) && o->part == Operand::Part::Word)) return false;
                }
                if (!m || use.c.kind != Operand::Kind::None || use.op == Mop::Lea) return false;
                longer += room(stepped(*m)) - room(static_cast<std::int16_t>(m->value));
                uses.push_back(m);
            }
            if (among(e.writes, r) || !wanted(k, r)) {
                if (uses.empty() || longer >= 2 + room(by)) return false;
                for (Operand* m : uses) {
                    m->value = stepped(*m);
                    m->base = from;
                }
                drop(i, k);
                return true;
            }
            if (among(e.writes, from)) return false;
        }
        return false;
    }

    // It jumps when a value is 0, or when it is not, and nothing else asks for the flags.
    bool asks_for_zero(std::size_t i) const {
        return i < code_.size() && code_[i].op == Mop::JumpIf && (code_[i].condition == Condition::Equal || code_[i].condition == Condition::NotEqual) && !wanted(i, FLAGS);
    }
    static bool tests(const Ins& ins, const Operand& r, int size) { return (ins.op == Mop::Or || ins.op == Mop::Test) && ins.size == size && ins.a == r && ins.b == r; }

    // `or ax,dx; or ax,ax`: the first gives the flags of the second.
    bool tested_already(std::size_t i) {
        if (i + 1 >= code_.size()) return false;
        const Ins& work = code_[i];
        if (!work.a.is_register() || is_segment(work.a.reg) || work.size > 2 || !tests(code_[i + 1], work.a, work.size)) return false;
        const bool same_flags = (work.op == Mop::Or || work.op == Mop::And || work.op == Mop::Xor) && !work.b.is_immediate() && !(work.a == work.b);   // (with a number it may still get another form)
        const bool same_zero = same_flags || work.op == Mop::Neg || work.op == Mop::Add || work.op == Mop::Sub;
        if (!same_flags && !(same_zero && asks_for_zero(i + 2))) return false;
        drop(i + 1, i);
        return true;
    }

    // `sbb ax,ax; neg ax; jz`: the value is the carry, for which it is asked itself.
    bool made_to_be_tested(std::size_t i) {
        if (i + 2 >= code_.size() || code_[i].op != Mop::Sbb || !is_word_register(code_[i].a) || !(code_[i].a == code_[i].b)) return false;
        const Operand r = code_[i].a;
        std::size_t last = i + 1;
        if (code_[last].op == Mop::Neg && code_[last].size == 2 && code_[last].a == r) ++last;
        if (last < code_.size() && tests(code_[last], r, 2)) ++last;
        if (last == i + 1 || !asks_for_zero(last) || wanted(last, r.reg)) return false;
        code_[last].condition = code_[last].condition == Condition::Equal ? Condition::AboveEqual : Condition::Below;
        for (std::size_t n = last - i; n > 1; --n) {
            code_.erase(i);
            ++removed_;
        }
        drop(i, i);
        return true;
    }

    // `cmp word [m+2],0; jnz a; cmp word [m],0; jnz a`, either half first: one comparison of 4 bytes.
    bool test_together(std::size_t i) {
        if (processor_ < 3 || i + 3 >= code_.size()) return false;
        const auto is_test = [](const Ins& ins) { return ins.op == Mop::Cmp && ins.size == 2 && ins.a.is_memory() && !ins.a.is_volatile && ins.b.is_constant() && ins.b.value == 0; };
        const Ins &one = code_[i], &away = code_[i + 1], &other = code_[i + 2], &last = code_[i + 3];
        if (!is_test(one) || !is_test(other) || away.op != Mop::JumpIf || away.condition != Condition::NotEqual || !asks_for_zero(i + 3)) return false;
        const bool same_way = last.condition == Condition::NotEqual ? last.label == away.label : leads_to(i + 4, away.label);
        if (!same_way || wanted(i + 1, FLAGS)) return false;
        Operand low = one.a, high = other.a;
        if (low.value > high.value) std::swap(low, high);
        low.value += 2;
        if (!(low == high)) return false;
        low.value -= 2;
        code_[i + 2].a = low;
        code_[i + 2].size = 4;
        code_.erase(i);
        ++removed_;
        drop(i, i);
        return true;
    }
    bool leads_to(std::size_t at, int label) const {
        for (; at < code_.size() && code_[at].op == Mop::Label; ++at)
            if (code_[at].label == label) return true;
        return false;
    }

    // `neg ax; neg ax`: nothing.
    bool taken_twice(std::size_t i) {
        if (i + 1 >= code_.size() || (code_[i].op != Mop::Neg && code_[i].op != Mop::Not) || !code_[i].a.is_register()) return false;
        const Ins &one = code_[i], &two = code_[i + 1];
        if (!same_instruction(two, one) || wanted(i + 1, FLAGS)) return false;
        code_.erase(i);
        ++removed_;
        drop(i, i);
        return true;
    }

    // `mov bx,[bp-4]; mov es,[bp-2]`, either way round: `les bx,[bp-4]`.
    bool load_together(std::size_t i) {
        if (i + 1 >= code_.size()) return false;
        const auto loads = [](const Ins& ins) { return ins.op == Mop::Mov && ins.size == 2 && ins.a.is_register() && ins.a.part == Operand::Part::Word && ins.b.is_memory() && !ins.b.is_volatile; };
        if (!loads(code_[i]) || !loads(code_[i + 1])) return false;
        const bool segment_first = code_[i].a.reg == ES;
        const Ins &segment = segment_first ? code_[i] : code_[i + 1], &offset = segment_first ? code_[i + 1] : code_[i];
        if (segment.a.reg != ES || is_segment(offset.a.reg)) return false;
        Operand next = offset.b;
        next.value += 2;
        if (!(next == segment.b)) return false;
        // (the second address must not need what the first load gives)
        const Reg given = code_[i].a.reg;
        const Operand& second = code_[i + 1].b;
        if (second.base == given || second.index == given || second.segment == given) return false;
        Ins both = offset;
        both.op = Mop::Les;
        code_[i + 1] = std::move(both);
        drop(i, i);
        return true;
    }

    // `lea ax,[bp-4]; push ss; push ax`, as Microsoft C 8 has it for a far address of a local.
    void address_first(std::size_t i) {
        const Ins &segment = code_[i], &load = code_[i + 1], &offset = code_[i + 2];
        if (segment.op == Mop::Push && segment.a == in(SS) && load.op == Mop::Lea && is_word_register(load.a) && offset.op == Mop::Push && offset.a == load.a) std::swap(code_[i], code_[i + 1]);
    }

    CodeWithGap code_;
    int labels_;
    const LocalFacts& locals_;
    int processor_;
    std::unique_ptr<Liveness> live_;
    std::size_t removed_ = 0, next_ = 0;
};

}  // namespace

bool shorten(Body& body, const LocalFacts& locals, int processor) { return Shortener(body, locals, processor).run(); }

}  // namespace cb::build::codegen16
