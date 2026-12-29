#include "build/codegen16/ungiven.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "build/codegen16/machine.hpp"

namespace cb::build::codegen16 {
namespace {

std::size_t place_of(const std::vector<Local>& locals, int local) {
    const int home = locals[static_cast<std::size_t>(local)].home;
    return static_cast<std::size_t>(home >= 0 ? home : local);
}

bool ends_way(Mop op) { return op == Mop::Jump || op == Mop::JumpTable || op == Mop::Return; }

}  // namespace

std::optional<int> read_before_given(const Body& body, const std::vector<Local>& locals) {
    using Places = std::vector<bool>;
    Places is_checked(locals.size(), true);
    for (std::size_t i = 0; i < locals.size(); ++i) {
        const Local& l = locals[i];
        if (l.parameter || (l.is_given && l.may_be_ungiven) || l.is_record || l.is_volatile || l.has_address) is_checked[place_of(locals, static_cast<int>(i))] = false;
    }
    const std::vector<Ins>& code = body.code;
    for (const Ins& ins : code) {
        if (ins.op != Mop::Lea) continue;
        for (const Operand* o : {&ins.a, &ins.b, &ins.c})
            if (o->is_memory() && o->local >= 0) is_checked[place_of(locals, o->local)] = false;
    }
    // what may have been given a value where a label stands, by any of the ways there
    std::vector<Places> at_label(static_cast<std::size_t>(body.labels), Places(locals.size(), false));
    std::vector<bool> is_reached(static_cast<std::size_t>(body.labels), false);
    std::optional<int> found;
    for (bool changed = true; changed;) {
        changed = false;
        found.reset();
        Places given(locals.size(), false);
        bool reached = true;
        const auto leads_to = [&](int label) {
            const auto n = static_cast<std::size_t>(label);
            Places& there = at_label[n];
            changed = changed || !is_reached[n];
            is_reached[n] = true;
            for (std::size_t i = 0; i < given.size(); ++i) {
                if (!given[i] || there[i]) continue;
                there[i] = true;
                changed = true;
            }
        };
        for (const Ins& ins : code) {
            if (ins.op == Mop::Label) {
                if (reached) leads_to(ins.label);
                reached = is_reached[static_cast<std::size_t>(ins.label)];
                given = at_label[static_cast<std::size_t>(ins.label)];
                continue;
            }
            if (!reached) continue;
            const Effects effects = effects_of(ins);
            for (const Operand* o : {&ins.a, &ins.b, &ins.c}) {
                if (!o->is_memory() || o->local < 0) continue;
                const std::size_t place = place_of(locals, o->local);
                if (effects.reads_memory && is_checked[place] && !given[place] && !found) found = o->local;
                if (effects.writes_memory) given[place] = true;
            }
            if (ins.op == Mop::JumpTable) std::ranges::for_each(ins.targets, leads_to);
            else if (ins.label >= 0) leads_to(ins.label);
            if (ends_way(ins.op)) reached = false;
        }
    }
    return found;
}

}  // namespace cb::build::codegen16
