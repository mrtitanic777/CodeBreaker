// emulate/bit_solver.hpp -- CodeBreaker's own solver: inputs that make conditions over bit-vectors hold, or the proof
// that there are none.
//
//     BitSolver s;
//     const BitSolver::Literal a = s.literal(x_below_y), b = s.literal(x_is_9);     conditions of emulate/symbolic.hpp
//     if (s.check({{a, BitSolver::negated(b)}}, steps) == BitSolver::Answer::Sat) s.value("x", 32);
//
// A condition is made into a circuit of its inputs' bits (gates of the same shape are one gate, and what is constant is
// folded away), the circuit into clauses, and the clauses are searched by a CDCL SAT solver. What a question asks is
// assumed for that question only, so everything built and learned for one question serves the next: the questions of one
// run's path, each a condition further on, share almost all of it. A question looks only at the gates under its own
// conditions.
//
// The meaning of each operation is SMT-LIB's (and Z3's): x / 0 is all ones, x % 0 is x, a shift by the width or more
// leaves nothing (or the sign).
//
// Its work is counted in steps of its own (clauses visited), never in time, and its arithmetic is in integers only: the
// same questions in the same order get the same answers and the same values on every machine, 32-bit or 64-bit.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

#include "emulate/symbolic.hpp"

namespace cb::emulate::symbolic {

class BitSolver {
public:
    BitSolver();
    BitSolver(const BitSolver&) = delete;
    BitSolver& operator=(const BitSolver&) = delete;
    ~BitSolver();

    using Literal = std::uint32_t;   // a condition, or its opposite
    static constexpr Literal negated(Literal l) { return l ^ 1u; }

    // The literal of `condition`, made once for each node: the expression must live as long as the solver. A node whose
    // widths do not fit each other is an InternalError.
    Literal literal(const Expr* condition);

    // Sat: every literal of `conditions` can hold at once, and value() says how. Unsat: they cannot. Unknown: not
    // settled in `steps`, or the circuit is larger than the solver takes.
    enum class Answer { Sat, Unsat, Unknown };
    Answer check(std::span<const Literal> conditions, std::uint64_t steps);

    // What input `name` of `bits` (at most 64) is in the last Sat answer. Absent when the question was not about it; the
    // bits it was not about are those of `otherwise`.
    std::optional<std::uint64_t> value(std::string_view name, std::uint32_t bits, std::uint64_t otherwise = 0) const;

    struct Counts {
        std::size_t gates = 0;
        std::uint64_t steps = 0, conflicts = 0, decisions = 0;   // of every question so far
    };
    Counts counts() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace cb::emulate::symbolic
