#include "build/front/library_functions.hpp"

#include <algorithm>
#include <array>
#include <string_view>

#include "build/front/types.hpp"

namespace cb::build::front {

std::optional<LibraryFunction> library_function(const FunctionDeclaration& called) {
    struct Entry {
        std::string_view name;
        LibraryFunction function;
        std::size_t addresses, words;       // its arguments: the first ones are pointers
        bool gives_address;
    };
    using enum LibraryFunction;
    static constexpr std::array kEntries{
        Entry{"strlen", Strlen, 1, 0, false}, Entry{"strcpy", Strcpy, 2, 0, true},       Entry{"strcat", Strcat, 2, 0, true},      Entry{"strcmp", Strcmp, 2, 0, false},
        Entry{"memcpy", Memcpy, 2, 1, true},  Entry{"memset", Memset, 1, 2, true},       Entry{"memcmp", Memcmp, 2, 1, false},     Entry{"abs", Abs, 0, 1, false},
        Entry{"labs", Abs, 0, 1, false},      Entry{"_rotl", RotateLeft, 0, 2, false},   Entry{"_rotr", RotateRight, 0, 2, false}, Entry{"_lrotl", RotateLeft, 0, 2, false},
        Entry{"_lrotr", RotateRight, 0, 2, false},
    };
    const auto e = std::ranges::find(kEntries, std::string_view(*called.name), &Entry::name);
    if (e == kEntries.end() || called.storage == Storage::Static || called.is_defined) return std::nullopt;
    const FunctionType& type = *called.function_type();
    if (!type.has_prototype || type.variadic || type.parameters.size() != e->addresses + e->words) return std::nullopt;
    const auto fits = [](const Type& t, bool is_address) { return is_address ? t.is_pointer() : t.kind == TypeKind::Int || t.kind == TypeKind::UnsignedInt || t.kind == TypeKind::Long || t.kind == TypeKind::UnsignedLong; };
    for (std::size_t i = 0; i < type.parameters.size(); ++i)
        if (!fits(*type.parameters[i].type, i < e->addresses)) return std::nullopt;
    return fits(*type.result.type, e->gives_address) ? std::optional(e->function) : std::nullopt;
}

}  // namespace cb::build::front
