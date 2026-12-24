// emulate/bit_solver_test.cpp -- the solver against plain arithmetic: every operation, every small question by trying
// all its inputs, and wide questions whose answers are put back into the expression they came from.
#include "emulate/bit_solver.hpp"

#include <array>
#include <bit>
#include <map>
#include <vector>

#include "core/error.hpp"
#include "core/testing.hpp"

using namespace cb;
using namespace cb::emulate::symbolic;

namespace {

using Answer = BitSolver::Answer;
using Values = std::map<std::string_view, std::uint64_t>;

std::uint64_t low(std::uint64_t v, std::uint32_t bits) { return bits >= 64 ? v : v & ((std::uint64_t{1} << bits) - 1); }
std::int64_t as_signed(std::uint64_t v, std::uint32_t bits) {
    return static_cast<std::int64_t>(v << (64 - bits)) >> (64 - bits);
}

// What an expression is where its inputs are `in` (a condition: 0 or 1), worked out with the machine's own arithmetic.
std::uint64_t worked_out(const Expr* e, const Values& in) {
    const std::uint32_t w = e->arg[0] != nullptr ? e->arg[0]->bits : e->bits;
    auto arg = [&](int k) { return worked_out(e->arg[k], in); };
    switch (e->op) {
        case Op::Var: return low(in.at(e->name), e->bits);
        case Op::Const: return e->value;
        case Op::True: return 1;
        case Op::Add: return low(arg(0) + arg(1), w);
        case Op::Sub: return low(arg(0) - arg(1), w);
        case Op::And: return arg(0) & arg(1);
        case Op::Or: return arg(0) | arg(1);
        case Op::Xor: return arg(0) ^ arg(1);
        case Op::Mul: return low(arg(0) * arg(1), w);
        case Op::UDiv: return arg(1) == 0 ? low(~std::uint64_t{0}, w) : arg(0) / arg(1);
        case Op::URem: return arg(1) == 0 ? arg(0) : arg(0) % arg(1);
        case Op::SDiv: case Op::SRem: {
            const std::int64_t a = as_signed(arg(0), w), b = as_signed(arg(1), w);
            if (b == 0) return e->op == Op::SRem ? low(static_cast<std::uint64_t>(a), w) : a < 0 ? 1 : low(~std::uint64_t{0}, w);
            if (b == -1) return e->op == Op::SRem ? 0 : low(std::uint64_t{0} - static_cast<std::uint64_t>(a), w);
            return low(static_cast<std::uint64_t>(e->op == Op::SRem ? a % b : a / b), w);
        }
        case Op::Neg: return low(std::uint64_t{0} - arg(0), w);
        case Op::Not: return low(~arg(0), w);
        case Op::Shl: return arg(1) >= w ? 0 : low(arg(0) << arg(1), w);
        case Op::LShr: return arg(1) >= w ? 0 : arg(0) >> arg(1);
        case Op::AShr: return low(static_cast<std::uint64_t>(as_signed(arg(0), w) >> (arg(1) >= w ? 63 : arg(1))), w);
        case Op::ZExt: case Op::Bool: return arg(0);
        case Op::SExt: return low(static_cast<std::uint64_t>(as_signed(arg(0), w)), e->bits);
        case Op::Extract: return low(arg(0) >> e->lo, e->bits);
        case Op::Concat: return (arg(0) << e->arg[1]->bits) | arg(1);
        case Op::Ite: return arg(0) != 0 ? arg(1) : arg(2);
        case Op::PopCount: return low(static_cast<std::uint64_t>(std::popcount(arg(0))), e->bits);
        case Op::Eq: return arg(0) == arg(1);
        case Op::ULt: return arg(0) < arg(1);
        case Op::ULe: return arg(0) <= arg(1);
        case Op::SLt: return as_signed(arg(0), w) < as_signed(arg(1), w);
        case Op::SLe: return as_signed(arg(0), w) <= as_signed(arg(1), w);
        case Op::BNot: return arg(0) ^ 1;
        case Op::BAnd: return arg(0) & arg(1);
        case Op::BOr: return arg(0) | arg(1);
        case Op::BXor: return arg(0) ^ arg(1);
        case Op::Nz: return arg(0) != 0;
    }
    return 0;
}

// Expressions made up from a seed: the same ones every time.
struct Maker {
    ExprPool& p;
    std::vector<const Expr*> vars;
    std::uint64_t seed;
    bool divides = true;

    std::uint32_t pick(std::uint32_t n) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<std::uint32_t>((seed >> 33) % n);
    }
    const Expr* fitted(const Expr* e, std::uint32_t bits) {
        if (e->bits > bits) return p.extract(e, pick(e->bits - bits + 1), bits);
        return pick(2) == 0 ? p.zext(e, bits) : p.sext(e, bits);
    }
    const Expr* value(std::uint32_t bits, int depth) {
        if (depth == 0 || pick(8) == 0) {
            if (pick(3) == 0) return p.constant((std::uint64_t{pick(1u << 30)} << 30) ^ pick(1u << 30), bits);
            return fitted(vars[pick(static_cast<std::uint32_t>(vars.size()))], bits);
        }
        static constexpr std::array kTwo{Op::Add, Op::Sub, Op::And, Op::Or, Op::Xor, Op::Shl, Op::LShr, Op::AShr, Op::Mul,
                                         Op::UDiv, Op::URem, Op::SDiv, Op::SRem};
        const std::uint32_t kind = pick(divides ? 19 : 14);
        if (kind >= 5 && kind - 5 < (divides ? 13u : 8u)) return p.binary(kTwo[kind - 5], value(bits, depth - 1), value(bits, depth - 1));
        switch (kind) {
            case 0: return p.unary(pick(2) == 0 ? Op::Neg : Op::Not, value(bits, depth - 1));
            case 1: return p.ite(condition(depth - 1), value(bits, depth - 1), value(bits, depth - 1));
            case 2: return p.popcount(value(bits, depth - 1), bits);
            case 3: return fitted(p.to_bool(condition(depth - 1)), bits);
            case 4: return bits < 2 ? value(bits, 0) : p.concat(value(bits - bits / 2, depth - 1), value(bits / 2, depth - 1));
            default: return fitted(value(bits + 3 > 64 ? bits : bits + 3, depth - 1), bits);
        }
    }
    const Expr* condition(int depth) {
        static constexpr std::array kCompare{Op::Eq, Op::ULt, Op::ULe, Op::SLt, Op::SLe};
        static constexpr std::array kLogic{Op::BAnd, Op::BOr, Op::BXor};
        const std::uint32_t kind = depth == 0 ? pick(5) : pick(10);
        const std::uint32_t bits = vars[0]->bits;
        if (kind < 5) return p.compare(kCompare[kind], value(bits, depth), value(bits, depth));
        if (kind < 8) return p.logic(kLogic[kind - 5], condition(depth - 1), condition(depth - 1));
        return kind == 8 ? p.negate(condition(depth - 1)) : p.nonzero(value(bits, depth));
    }
};

bool all_hold(const std::vector<const Expr*>& conditions, const Values& in) {
    for (const Expr* c : conditions) {
        if (worked_out(c, in) == 0) return false;
    }
    return true;
}

constexpr std::uint64_t kSteps = 50'000'000;

}  // namespace

CB_TEST("emulate.bit_solver.small_questions_have_the_answers_that_trying_everything_finds", [] {
    int possible = 0, impossible = 0;
    for (std::uint64_t round = 0; round < 1500; ++round) {
        ExprPool p;
        const std::uint32_t bits = 1 + static_cast<std::uint32_t>(round % 5);
        Maker m{p, {p.var("x", bits), p.var("y", bits)}, round * 977 + 5};
        BitSolver solver;   // (one for the round's questions, each of them more conditions or others)
        std::vector<const Expr*> conditions;
        for (int k = 0; k < 4; ++k) {
            conditions.push_back(m.condition(3));
            if (k == 3) conditions.erase(conditions.begin());
            bool want = false;
            for (std::uint64_t at = 0; at < (std::uint64_t{1} << (2 * bits)) && !want; ++at) {
                want = all_hold(conditions, {{"x", low(at, bits)}, {"y", at >> bits}});
            }
            std::vector<BitSolver::Literal> asked;
            for (const Expr* c : conditions) asked.push_back(solver.literal(c));
            const Answer got = solver.check(asked, kSteps);
            CB_CHECK(got == (want ? Answer::Sat : Answer::Unsat));
            ++(want ? possible : impossible);
            if (got == Answer::Sat) {
                CB_CHECK(all_hold(conditions, {{"x", solver.value("x", bits).value_or(0)}, {"y", solver.value("y", bits).value_or(0)}}));
            }
        }
    }
    CB_CHECK(possible > 1000 && impossible > 1000);   // both kinds were asked
});

CB_TEST("emulate.bit_solver.wide_operations_agree_with_the_machine", [] {
    // the value of an operation at two given inputs: that it is what the machine says can be, that it is anything else cannot
    for (const Op op : {Op::Add, Op::Sub, Op::And, Op::Or, Op::Xor, Op::Mul, Op::UDiv, Op::URem, Op::SDiv, Op::SRem, Op::Shl, Op::LShr, Op::AShr}) {
        ExprPool p;
        BitSolver solver;
        for (const std::uint32_t bits : {16u, 32u, 64u}) {
            const Expr* x = p.var("x", bits);
            const Expr* y = p.var("y", bits);
            const Expr* r = p.binary(op, x, y);
            for (const auto& [a, b] : std::initializer_list<std::pair<std::uint64_t, std::uint64_t>>{
                     {0x8000000000008001ull, 7}, {1234567, 0}, {0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull}, {0x80000000ull, 33}, {99991, 313}}) {
                const Values in{{"x", low(a, bits)}, {"y", low(b, bits)}};
                const BitSolver::Literal is = solver.literal(p.compare(Op::Eq, r, p.constant(worked_out(r, in), bits)));
                const BitSolver::Literal x_is = solver.literal(p.compare(Op::Eq, x, p.constant(a, bits)));
                const BitSolver::Literal y_is = solver.literal(p.compare(Op::Eq, y, p.constant(b, bits)));
                CB_CHECK(solver.check(std::array{x_is, y_is, is}, kSteps) == Answer::Sat);
                CB_CHECK(solver.check(std::array{x_is, y_is, BitSolver::negated(is)}, kSteps) == Answer::Unsat);
            }
        }
    }
});

CB_TEST("emulate.bit_solver.answers_to_wide_questions_hold", [] {
    int possible = 0;
    for (std::uint64_t round = 0; round < 300; ++round) {
        ExprPool p;
        const std::uint32_t bits = std::array{8u, 16u, 32u}[round % 3];
        Maker m{p, {p.var("x", bits), p.var("y", bits), p.var("z", bits)}, round * 7919 + 3, false};
        BitSolver solver;
        const std::vector<const Expr*> conditions{m.condition(3), m.condition(3)};
        const Answer got = solver.check(std::array{solver.literal(conditions[0]), solver.literal(conditions[1])}, 2'000'000);
        if (got != Answer::Sat) continue;
        ++possible;
        Values in;
        for (const std::string_view name : {"x", "y", "z"}) in[name] = solver.value(name, bits).value_or(0);
        CB_CHECK(all_hold(conditions, in));
    }
    CB_CHECK(possible > 100);
});

CB_TEST("emulate.bit_solver.a_value_keeps_the_bits_the_question_is_not_about", [] {
    ExprPool p;
    BitSolver solver;
    const Expr* x = p.var("x", 32);
    const Expr* byte = p.compare(Op::Eq, p.extract(x, 8, 8), p.constant(0x5A, 8));
    CB_CHECK(solver.check(std::array{solver.literal(byte)}, kSteps) == Answer::Sat);
    CB_CHECK_EQ(solver.value("x", 32, 0x11223344).value_or(0), 0x11225A44u);
    CB_CHECK(!solver.value("y", 32).has_value());
    CB_CHECK(solver.check(std::array{solver.literal(p.true_condition())}, kSteps) == Answer::Sat);
    CB_CHECK(!solver.value("x", 32).has_value());   // (a question that is not about it)
    CB_CHECK(solver.check({}, kSteps) == Answer::Sat);
});

CB_TEST("emulate.bit_solver.it_gives_up_at_its_step_limit_and_can_be_asked_again", [] {
    ExprPool p;
    BitSolver solver;
    const Expr* x = p.zext(p.var("x", 24), 48);
    const Expr* y = p.zext(p.var("y", 24), 48);
    // two factors, neither of them 1, of a product of two primes
    const Expr* product = p.compare(Op::Eq, p.binary(Op::Mul, x, y), p.constant(std::uint64_t{4093} * 4091, 48));
    const std::array asked{solver.literal(product), solver.literal(p.compare(Op::ULt, p.constant(1, 48), x)),
                           solver.literal(p.compare(Op::ULt, p.constant(1, 48), y))};
    CB_CHECK(solver.check(asked, 100) == Answer::Unknown);
    CB_CHECK(!solver.value("x", 24).has_value());
    CB_CHECK(solver.check(asked, 2'000'000'000) == Answer::Sat);
    CB_CHECK_EQ(solver.value("x", 24).value_or(0) * solver.value("y", 24).value_or(0), std::uint64_t{4093} * 4091);
});

CB_TEST("emulate.bit_solver.widths_that_do_not_fit_are_an_internal_error", [] {
    ExprPool p;
    BitSolver solver;
    CB_CHECK_THROWS_AS(InternalError, (void)solver.literal(p.compare(Op::Eq, p.var("x", 8), p.var("y", 16))));
    CB_CHECK_THROWS_AS(InternalError, (void)solver.literal(p.var("x", 8)));   // no condition
});
