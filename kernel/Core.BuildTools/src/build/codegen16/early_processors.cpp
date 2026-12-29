#include "build/codegen16/early_processors.hpp"

#include <bit>
#include <cstdint>
#include <optional>
#include <utility>

namespace cb::build::codegen16 {
namespace {

class Rewriter {
public:
    Rewriter(Lowered& function, bool favour_size) : f_(function), favour_size_(favour_size) {}

    void run() {
        std::vector<Ins> code = std::move(f_.code);
        out_.reserve(code.size() + 16);
        for (Ins& ins : code) {
            line_ = ins.line;
            const bool shifts = ins.op == Mop::Shl || ins.op == Mop::Shr || ins.op == Mop::Sar || ins.op == Mop::Rol || ins.op == Mop::Ror;
            if (ins.op == Mop::Push && ins.a.is_immediate()) push(ins);
            else if (shifts && ins.b.is_constant() && ins.b.value != 1) shift(ins);
            else if (ins.op == Mop::ImulBy) multiply(ins);
            else out_.push_back(std::move(ins));
        }
        f_.code = std::move(out_);
    }

private:
    Ins& emit(Mop op, int size, Operand a = {}, Operand b = {}) {
        Ins& ins = out_.emplace_back();
        ins.op = op;
        ins.size = size;
        ins.a = a;
        ins.b = b;
        ins.line = line_;
        return ins;
    }
    Operand temp(Reg like) {
        f_.virtuals.push_back({kWords, like, -1});
        return in(static_cast<Reg>(kFirstVirtual + f_.virtuals.size() - 1));
    }

    void push(const Ins& ins) {
        const Operand t = temp(AX);
        if (ins.a.is_constant() && ins.a.value == 0) emit(Mop::Xor, 2, t, t);
        else emit(Mop::Mov, 2, t, ins.a);
        emit(Mop::Push, 2, t);
    }

    void shift(const Ins& ins) {
        const std::int32_t n = ins.b.value;
        if (n == 2 && ins.a.is_register() && !after_division()) {
            Ins once = ins;
            once.b = immediate(1);
            out_.push_back(once);
            out_.push_back(once);
            return;
        }
        const bool is_word = after_division();
        // (the number goes ahead of a parameter that is loaded to be shifted)
        std::optional<Ins> load;
        if (!out_.empty() && ins.a.is_register()) {
            const Ins& last = out_.back();
            if (last.op == Mop::Mov && last.a == ins.a && last.b.is_memory() && last.b.local >= 0) {
                load = last;
                out_.pop_back();
            }
        }
        if (is_word) emit(Mop::Mov, 2, in(CX), immediate(n));
        else emit(Mop::Mov, 1, in(CX, Operand::Part::Low), immediate(n)).whole = true;
        if (load) out_.push_back(*load);
        Ins by = ins;
        by.b = in(CX, Operand::Part::Low);
        out_.push_back(by);
    }
    // Whether what is shifted is a quotient: `cwd; and dx,7; add ax,dx`.
    bool after_division() const { return !out_.empty() && out_.back().op == Mop::Add && out_.back().a == in(AX) && out_.back().b == in(DX); }

    void multiply(const Ins& ins) {
        const auto n = static_cast<std::uint16_t>(ins.c.value);
        if (n != 3 && (favour_size_ || n < 3 || n > 15)) {
            // (what a call or a product has just left in AX stays there)
            if (!out_.empty() && ins.b.is_register() && out_.back().op == Mop::Mov && out_.back().a == ins.b && out_.back().b == in(AX)) {
                const Operand by = temp(CX);
                emit(Mop::Mov, 2, by, immediate(ins.c.value));
                emit(Mop::Mov, 2, in(AX), ins.b);
                emit(Mop::Imul, 2, by);
            } else {
                emit(Mop::Mov, 2, in(AX), immediate(ins.c.value));
                emit(Mop::Imul, 2, ins.b);
            }
            emit(Mop::Mov, 2, ins.a, in(AX)).lazy = true;
            return;
        }
        // bit after bit, from the highest: doubled, and what is multiplied added
        const Operand once = temp(CX), all = temp(AX);
        emit(Mop::Mov, 2, all, ins.b);
        emit(Mop::Mov, 2, once, all);
        if (n == 15) {
            for (int i = 0; i < 4; ++i) emit(Mop::Add, 2, all, all);
            emit(Mop::Sub, 2, all, once);
        } else {
            for (int bit = std::bit_width(n) - 2; bit >= 0; --bit) {
                emit(Mop::Add, 2, all, all);
                if ((n >> bit) & 1) emit(Mop::Add, 2, all, once);
            }
        }
        emit(Mop::Mov, 2, ins.a, all).lazy = true;
    }

    Lowered& f_;
    bool favour_size_;
    std::vector<Ins> out_;
    std::uint16_t line_ = 0;        // that of the instruction that is taken apart
};

}  // namespace

void use_early_instructions(Lowered& function, bool favour_size) { Rewriter(function, favour_size).run(); }

}  // namespace cb::build::codegen16
