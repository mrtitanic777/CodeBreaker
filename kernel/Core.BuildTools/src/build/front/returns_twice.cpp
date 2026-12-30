#include "build/front/returns_twice.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "build/front/expressions.hpp"
#include "build/front/inline_expansion.hpp"
#include "build/front/placing.hpp"

namespace cb::build::front {
namespace {

// The library's, by what its headers make of the name; Catch is Windows' own for 16 bits.
bool is_setjmp(const Declaration& d, const Unit& unit) {
    static constexpr std::array<std::string_view, 5> kNames{"setjmp", "_setjmp", "_setjmp3", "setjmpex", "_setjmpex"};
    if (d.kind != DeclarationKind::Function || d.name == nullptr) return false;
    return std::ranges::find(kNames, std::string_view(*d.name)) != kNames.end() ||
           (unit.target.is_16() && *d.name == "Catch") ||
           std::ranges::find(unit.return_twice, d.name) != unit.return_twice.end();
}

// Calls of _setjmp in 32 bits: they become _setjmp3(buffer, how many more, ...), as with Visual C++ 2.0 and 4.0, whatever is optimized.
class ToldSetjmp {
public:
    explicit ToldSetjmp(Unit& unit) : unit_(unit), expressions_(unit) {}

    void run(FunctionDeclaration& f) {
        std::vector<CallExpression*> calls;
        for_every_expression(*f.body, [&](Expression& e) {
            auto* const call = as<CallExpression>(&e);
            const auto* const r = call != nullptr && call->arguments.size() == 1 ? as<ReferenceExpression>(call->function) : nullptr;
            const auto* const called = r != nullptr ? as<FunctionDeclaration>(r->declaration) : nullptr;
            if (called != nullptr && called->of == nullptr && called->name != nullptr && *called->name == "_setjmp") calls.push_back(call);
        });
        if (calls.empty()) return;
        // The run-time library's numbers of the __try blocks: as they begin in the source (lower_whole.cpp). The innermost comes last.
        std::unordered_map<const Expression*, int> level;
        int tries = 0;
        for_every_statement(*f.body, [&](Statement& s) {
            Statement* body = nullptr;
            if (auto* const e = as<TryExceptStatement>(&s)) body = e->body;
            if (auto* const e = as<TryFinallyStatement>(&s)) body = e->body;
            if (body == nullptr) return;
            for_every_expression(*body, [&, number = tries](Expression& e) { level[&e] = number; });
            ++tries;
        });
        for (CallExpression* const call : calls) {
            std::vector<Expression*> arguments{call->arguments[0], number(tries == 0 ? 0 : 2, call->at)};
            if (tries != 0) {
                const auto in = level.find(call);
                arguments.push_back(expressions_.reference(leaves_tries(), call->at));
                arguments.push_back(number(in == level.end() ? -1 : in->second, call->at));
            }
            const auto* const told = as<CallExpression>(expressions_.call(expressions_.reference(told_of(*call), call->at), std::move(arguments), call->at));
            call->function = told->function;
            call->arguments = told->arguments;
        }
    }

private:
    Expression* number(int value, Position at) {
        auto* const e = unit_.arena.make<IntegerExpression>();
        e->type = unit_.types.basic(TypeKind::Int);
        e->value = static_cast<std::uint64_t>(static_cast<std::int64_t>(value));
        e->at = at;
        return e;
    }
    FunctionDeclaration* outside(const char* name, const FunctionType& type) {
        auto* const f = unit_.arena.make<FunctionDeclaration>();
        f->name = unit_.arena.name(name);
        f->type = unit_.types.function(type);
        f->storage = Storage::Extern;
        f->is_implicit = true;
        f->link_name = unit_.arena.name(object_name(unit_, *f));
        return f;
    }
    // (it stands where _setjmp did among the names)
    FunctionDeclaration* told_of(const CallExpression& call) {
        if (told_ != nullptr) return told_;
        FunctionType type;
        type.result = call.type;
        type.parameters = {unit_.types.pointer_to(unit_.types.basic(TypeKind::Void)), unit_.types.basic(TypeKind::Int)};
        type.variadic = true;
        type.convention = Convention::Cdecl;
        told_ = outside("_setjmp3", type);
        told_->order = as<ValueDeclaration>(as<ReferenceExpression>(call.function)->declaration)->order;
        return told_;
    }
    FunctionDeclaration* leaves_tries() {
        if (leaves_tries_ != nullptr) return leaves_tries_;
        FunctionType type;
        type.result = unit_.types.basic(TypeKind::Void);
        type.parameters = {unit_.types.pointer_to(unit_.types.basic(TypeKind::Void))};
        type.convention = Convention::Stdcall;
        return leaves_tries_ = outside("_seh_longjmp_unwind", type);
    }

    Unit& unit_;
    Expressions expressions_;
    FunctionDeclaration* told_ = nullptr;
    FunctionDeclaration* leaves_tries_ = nullptr;
};

} // namespace

void mark_what_returns_twice(Unit& unit) {
    ToldSetjmp told(unit);
    const bool tells = !unit.target.is_16() && unit.target.version >= 900 && !unit.target.is_rebuild;
    for (Declaration* const d : unit.defined) {
        auto* const f = as<FunctionDeclaration>(d);
        if (f == nullptr || f->body == nullptr) continue;
        for_every_expression(*f->body, [&](Expression& e) {
            const auto* const r = as<ReferenceExpression>(&e);
            if (r != nullptr && is_setjmp(*r->declaration, unit)) f->options.returns_twice = true;
        });
        if (f->options.returns_twice && tells) told.run(*f);
    }
}

} // namespace cb::build::front
