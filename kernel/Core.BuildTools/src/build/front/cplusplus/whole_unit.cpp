// The end of a translation unit in C++: what is used of what was only kept, and then all of it made C (see
// cplusplus.hpp).
#include <algorithm>
#include <utility>

#include "build/front/cplusplus/cplusplus.hpp"
#include "build/front/cplusplus/lowering.hpp"

namespace cb::build::front::cplusplus {

// operator new and delete are there without being declared.
void Cplusplus::declare_new_and_delete(Parser& p) {
    const Type* const memory = unit_.types.pointer_to(unit_.types.basic(TypeKind::Void));
    const auto declare = [&](Operator op, QualifiedType result, QualifiedType taken) {
        auto* const f = p.make<FunctionDeclaration>(Position{});
        f->name = operator_name(unit_.arena, op);
        f->special = SpecialMember::Operator;
        f->op = op;
        f->linkage = Linkage::Cpp;
        FunctionType type;
        type.result = result;
        type.parameters = {taken};
        type.convention = Convention::Cdecl; // (whatever /Gd, /Gr or /Gz says)
        f->type = unit_.types.function(type);
        auto* const parameter = p.make<ParameterDeclaration>(Position{});
        parameter->type = parameter->written = taken;
        f->parameters.push_back(parameter);
        unit_.file_scope->add(f);
    };
    declare(Operator::New, memory, unit_.types.size_type());
    declare(Operator::Delete, unit_.types.basic(TypeKind::Void), memory);
}

void Cplusplus::read_used_bodies(Parser& p) {
    const auto is_needed = [](const FunctionDeclaration& f) {
        if (f.is_used || (f.storage == Storage::Extern && f.made_from == nullptr)) return true;
        // (a class with objects has its tables, and they have its virtual functions)
        if (!f.is_virtual || f.of == nullptr || f.of->members == nullptr) return false;
        return std::ranges::any_of(f.of->members->all(), [](const Declaration* d) {
            const auto* const one = as<FunctionDeclaration>(d);
            return one != nullptr && one->special == SpecialMember::Constructor && one->is_used;
        });
    };
    for (bool more = true; more;) {
        more = false;
        for (std::size_t i = 0; i < when_used_.size(); ++i) {
            const Waiting w = when_used_[i];
            if (w.function->is_defined || !is_needed(*w.function)) continue;
            if (w.is_outside && elsewhere_.contains(w.function->of)) continue;
            more = true;
            const Parser::InScope in(p, w.scope);
            read_body(p, w.function, w.tokens);
        }
    }
}

bool Cplusplus::bring(Parser& p, FunctionDeclaration& f) {
    if (!f.is_defined && f.is_implicit && f.of != nullptr) make_implicit_body(p, f);
    f.is_used = true;
    read_used_bodies(p);
    return f.is_defined;
}

std::vector<const FunctionDeclaration*> Cplusplus::unused_members() const {
    std::vector<const FunctionDeclaration*> out;
    const auto add = [&](const FunctionDeclaration* f) {
        if (f->is_inline && !f->is_used && f->storage != Storage::Extern && !f->is_virtual && !f->is_implicit && f->name != nullptr) out.push_back(f);
    };
    for (const FunctionDeclaration* const f : in_classes_) add(f);
    for (const Waiting& w : when_used_)
        if (!w.function->is_defined) add(w.function);
    return out;
}

void Cplusplus::end_of_unit(Parser& p) {
    read_used_bodies(p);
    check_member_pointers(p.peek().at);
    check_jumps();
    if (!makes_c_ || unit_.diagnostics.errors() != 0) return;
    // (a friend that is written in the class and declared extern is there without a call)
    for (FunctionDeclaration* const f : in_classes_)
        if (f->of == nullptr && f->storage == Storage::Extern) unit_.defined.push_back(f);
    Lowering(unit_, means(p), source_, [&](FunctionDeclaration& f) { return bring(p, f); }).unit_ended(all_here_);
}

} // namespace cb::build::front::cplusplus
