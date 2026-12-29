#include "build/front/returns_twice.hpp"

#include <algorithm>
#include <array>
#include <string_view>

#include "build/front/inline_expansion.hpp"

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

} // namespace

void mark_what_returns_twice(Unit& unit) {
    for (Declaration* const d : unit.defined) {
        auto* const f = as<FunctionDeclaration>(d);
        if (f == nullptr || f->body == nullptr) continue;
        for_every_expression(*f->body, [&](Expression& e) {
            const auto* const r = as<ReferenceExpression>(&e);
            if (r != nullptr && is_setjmp(*r->declaration, unit)) f->options.returns_twice = true;
        });
    }
}

} // namespace cb::build::front
