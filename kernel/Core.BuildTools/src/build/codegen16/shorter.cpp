#include "build/codegen16/shorter.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <utility>

#include "build/codegen16/allocate.hpp"

namespace cb::build::codegen16 {

namespace {

bool among(const std::vector<Reg>& some, Reg r) { return std::ranges::find(some, r) != some.end(); }
bool is_word_register(const Operand& o) { return o.is_register() && o.part == Operand::Part::Word && !is_segment(o.reg); }
bool ends_block(const Ins& ins) {
    return ins.op == Mop::Label || ins.op == Mop::Jump || ins.op == Mop::JumpIf || ins.op == Mop::JumpTable || ins.op == Mop::Return || ins.op == Mop::Call ||
           ins.op == Mop::CallThrough || ins.op == Mop::Movs || ins.op == Mop::RepMovs || ins.op == Mop::Stos || ins.op == Mop::RepStos || ins.op == Mop::RepneScas ||
           ins.op == Mop::InPlace;
}

class Shortener {
public:
    Shortener(Body& body, const LocalFacts& locals, int processor) : code_(body.code), labels_(body.labels), locals_(locals), processor_(processor) {}

    bool run() {
        bool changed = false;
        for (bool again = true; again;) {
            again = false;
            live_ = std::make_unique<Liveness>(code_, labels_, kFirstVirtual);
            removed_ = 0;
            for (std::size_t i = 0; i < code_.size();) {
                next_ = i + 1;
                again = use_directly(i) || test_halves(i) || into_address(i) || tested_already(i) || load_together(i) || again;
                i = next_;
            }
            changed = changed || again;
        }
        for (std::size_t i = 0; i + 2 < code_.size(); ++i) address_first(i);
        return changed;
    }

private:
    // (what is wanted was worked out before anything was taken out)
    bool wanted(std::size_t at, Reg r) const { return live_->after(at + removed_, r); }
    // Takes out the instruction at `at`, for a change that goes as far as `last`: up to there it is not known any more what is wanted.
    void drop(std::size_t at, std::size_t last) {
        code_.erase(code_.begin() + static_cast<std::ptrdiff_t>(at));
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
        return ins.a.is_memory() && apart(ins.a, ins.size, x, 2);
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

    // `or ax,dx; or ax,ax`: the first gives the flags of the second.
    bool tested_already(std::size_t i) {
        if (i + 1 >= code_.size()) return false;
        const Ins &work = code_[i], &test = code_[i + 1];
        // (two registers only: `and` and `xor` with a number may still get another form, whose flags are others)
        if (work.op != Mop::Or || work.size != 2 || !is_word_register(work.a) || !is_word_register(work.b) || work.a == work.b) return false;
        if ((test.op != Mop::Or && test.op != Mop::Test) || test.size != work.size || !(test.a == work.a) || !(test.b == work.a)) return false;
        drop(i + 1, i);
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

    std::vector<Ins>& code_;
    int labels_;
    const LocalFacts& locals_;
    int processor_;
    std::unique_ptr<Liveness> live_;
    std::size_t removed_ = 0, next_ = 0;
};

}  // namespace

bool shorten(Body& body, const LocalFacts& locals, int processor) { return Shortener(body, locals, processor).run(); }

}  // namespace cb::build::codegen16
