#include "build/codegen16/spill.hpp"

#include <algorithm>
#include <utility>

namespace cb::build::codegen16 {

void put_in_frame(Lowered& function, Reg value, int local) {
    std::vector<Ins> out;
    out.reserve(function.code.size() + 16);
    for (Ins& ins : function.code) {
        const auto mentions = [&](const Operand& o) { return o.reg == value || o.base == value || o.index == value || o.segment == value; };
        if (!mentions(ins.a) && !mentions(ins.b) && !mentions(ins.c)) {
            out.push_back(std::move(ins));
            continue;
        }
        const Effects e = effects_of(ins);
        const bool writes = std::find(e.writes.begin(), e.writes.end(), value) != e.writes.end();
        // (half of it written: the other half stays)
        const bool half = writes && ins.a.is_register() && ins.a.reg == value && ins.a.part != Operand::Part::Word && !ins.whole;
        const bool reads = half || std::find(e.reads.begin(), e.reads.end(), value) != e.reads.end();
        const Reg here = static_cast<Reg>(kFirstVirtual + function.virtuals.size());
        Virtual v = function.virtuals[value - kFirstVirtual];
        v.like = kNoReg;
        v.in_frame = true;
        function.virtuals.push_back(v);
        for (Operand* o : {&ins.a, &ins.b, &ins.c})
            for (Reg* r : {&o->reg, &o->base, &o->index, &o->segment})
                if (*r == value) *r = here;
        ins.exchanges = false;
        Ins move;
        move.op = Mop::Mov;
        Operand place;
        place.kind = Operand::Kind::Memory;
        place.local = local;
        place.base = BP;   // (with a place from BP when the frame is laid out)
        if (reads) {
            move.a = in(here);
            move.b = place;
            out.push_back(move);
        }
        out.push_back(std::move(ins));
        if (writes) {
            move.a = place;
            move.b = in(here);
            out.push_back(move);
        }
    }
    function.code = std::move(out);
}

}  // namespace cb::build::codegen16
