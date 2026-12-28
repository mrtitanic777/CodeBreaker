#include "build/codegen16/longs_of_386.hpp"

#include <cstddef>
#include <utility>

namespace cb::build::codegen16 {
namespace {

// Whether `high` is the word that follows `low` in memory.
bool follows(const Operand& high, const Operand& low) {
    if (!low.is_memory() || low.is_volatile) return false;
    Operand next = low;
    next.value += 2;
    return next == high;
}

}  // namespace

void join_pushes(std::vector<Ins>& code) {
    std::vector<Ins> out;
    out.reserve(code.size());
    for (Ins& ins : code) {
        const bool joins = ins.op == Mop::Push && ins.size == 2 && !out.empty() && out.back().op == Mop::Push && out.back().size == 2 && follows(out.back().a, ins.a);
        if (joins) {
            ins.size = 4;
            out.back() = std::move(ins);
        } else out.push_back(std::move(ins));
    }
    code = std::move(out);
}

}  // namespace cb::build::codegen16
