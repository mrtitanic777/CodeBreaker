// decompile/decompiler_facts.cpp -- the facts a function is written with, as the C back end takes them, and what it leaves.
//
// The C back end is asked for a function's C with the module's facts of it (what the module says: the function's model in the
// description, the globals of the module, the structures recovered ...) and answers, besides the C, what writing it found (the
// heading as written, the names used, the interrupts taken ...). Both cross typed (translate/backends/c/facts.hpp).
#include "decompile/c_text.hpp"

namespace cb::decompile::c_text {

namespace ctree = translate::ctree;

ctree::Given given_of(const ModuleFacts& m) {
    ctree::Given g;
    g.without_notes = m.without_notes;
    if (m.path == ModuleFacts::Path::Win16) {
        g.lane = ctree::Lane::win16;
        g.distance = m.distance;
        g.model = m.model;
        g.far_return = m.far_return;
        g.selector = m.selector;
        g.have_widths = m.have_code;
        if (m.have_code) {
            g.widths_far = m.widths_far;
            g.widths_near = m.widths_near;
        }
        g.loads = m.loads;
        g.exported = m.exported;
        g.loadds = m.loadds;
        g.ss_stores = m.ss_stores;
        g.ds_stores = m.ds_stores;
        g.selector_structs = m.selector_structs;
        g.callee_pops = m.callee_pops;
        g.register_callees = m.register_callees;
        g.stack_apart = m.stack_apart;
        for (const auto& [value, import] : m.selector_values)
            g.selector_values.emplace(value, std::pair{import.symbol, std::string(import.use == describe::SelectorUse::Segment ? "segment" : "offset")});
        g.code_places = m.code_places;
        g.plans = &m.plans;
    } else if (m.path == ModuleFacts::Path::PowerPc) {
        g.lane = ctree::Lane::powerpc;
        g.functions = &m.functions;   // (the module's own plans are not given to it)
    } else {
        const FlatShared* s = m.shared.get();
        g.lane = ctree::Lane::flat32;
        g.functions = s ? &s->functions : &m.functions;
        g.struct_sizes = &m.struct_sizes;
        g.called_through = s ? &s->called_through : &m.called_through;
        g.aliases = &m.aliases;
        g.pointer_globals = s ? &s->pointer_globals : &m.pointer_globals;
        g.takes = s ? &s->takes : &m.takes;
        if (m.struct_fields) {
            g.struct_fields.emplace();
            for (const auto& [param, planned] : *m.struct_fields) {
                ctree::PlannedStruct p;
                p.structure = planned.structure;
                for (const auto& [offset, field] : planned.fields) p.fields.emplace(offset, ctree::PlannedField{field.type, field.size});
                g.struct_fields->emplace(param, std::move(p));
            }
        }
        g.plans = &m.plans;
    }
    return g;
}

void apply_left(ModuleFacts& base, ctree::Left&& left) {
    if (left.declared) base.declared = std::move(left.declared);
    if (left.registers) base.registers = std::move(left.registers);
    base.structs_used = std::move(left.structs_used);
    base.novalue = left.novalue;
    base.interrupts.insert(left.interrupts.begin(), left.interrupts.end());
    base.selector_decls = std::move(left.selector_decls);
    for (auto& [structure, per] : left.selector_shared)
        for (auto& [function, fields] : per)
            for (auto& [offset, type] : fields) base.selector_shared[structure][function][offset] = std::move(type);
    for (auto& [import, how] : left.selector_imports) base.selector_imports[import] = std::move(how);
    if (left.names) base.names = std::move(left.names);
    if (left.heading) base.heading = std::move(left.heading);
    if (left.code_reads) base.code_reads = std::move(left.code_reads);
    // (the plans the back end made for the module to carry)
    for (const auto& [key, text] : left.plans) base.plans.insert_or_assign(key, text);
}

}  // namespace cb::decompile::c_text
