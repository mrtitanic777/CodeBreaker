#include "build/codegen32/left_over.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

namespace cb::build::codegen32 {

std::optional<LeftOver> left_over_of(std::string_view name) {
    constexpr std::array<std::pair<std::string_view, bool>, 2> kBegins{{{"in_", false}, {"extraout_", true}}};
    constexpr std::array<std::pair<std::string_view, Reg>, 3> kRegisters{{{"EAX", EAX}, {"ECX", ECX}, {"EDX", EDX}}};
    for (const auto& [begin, by_call] : kBegins) {
        if (!name.starts_with(begin)) continue;
        std::string_view rest = name.substr(begin.size());
        for (const auto& [word, reg] : kRegisters)
            if (rest.starts_with(word) && (rest.size() == word.size() || rest[word.size()] == '_')) return LeftOver{static_cast<int>(reg), by_call};     // (`extraout_EDX_00`: of another call)
    }
    return std::nullopt;
}

void take_left_over(Unit& u, const std::vector<LeftValue>& values) {
    for (const LeftValue& v : values) {
        const auto names = [&](Ins& i) {
            bool is_named = false;
            each_register(i, [&](Reg& r) { is_named = is_named || r == v.value; });
            return is_named;
        };
        if (std::ranges::any_of(u.code, [&](const Ins& i) { return writes_first(i) && i.a.is_register() && i.a.reg == v.value; })) continue;
        const auto first = std::ranges::find_if(u.code, names);
        if (first == u.code.end()) continue;
        auto place = u.code.begin();
        if (v.from.by_call) {
            place = first;
            while (place != u.code.begin() && std::prev(place)->op != Mop::Call && std::prev(place)->op != Mop::CallThrough) --place;
        }
        Ins i;
        i.op = Mop::Mov;
        i.a = in(v.value);
        i.b = in(static_cast<Reg>(v.from.reg));
        if (place != u.code.end()) i.pushed = place->pushed;
        u.code.insert(place, std::move(i));
    }
}

}  // namespace cb::build::codegen32
