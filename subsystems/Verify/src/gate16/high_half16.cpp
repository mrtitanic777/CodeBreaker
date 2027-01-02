#include "verify/gate16/high_half16.hpp"

#include <algorithm>
#include <initializer_list>
#include <map>
#include <string_view>

namespace cb::verify::gate16 {

namespace dsc = decompile::describe;

bool gives_high_half(const std::vector<dsc::Insn>& body, const std::vector<std::uint64_t>& way, const std::function<bool(const dsc::Insn&)>& gives_four) {
    std::map<std::uint64_t, const dsc::Insn*> at;
    for (const dsc::Insn& i : body) at.emplace(static_cast<std::uint64_t>(i.address), &i);
    const auto any = [](const std::vector<std::uint16_t>& registers, std::initializer_list<std::string_view> names) {
        return std::ranges::any_of(registers, [&](std::uint16_t r) { return std::ranges::find(names, std::string_view(dsc::register_name16(r))) != names.end(); });
    };
    bool ax_written = false, dx_read = false;
    const dsc::Insn* behind = nullptr;
    for (auto step = way.rbegin(); step != way.rend(); ++step) {
        const auto known = at.find(*step);
        if (known == at.end()) return false;
        const dsc::Insn& i = *known->second;
        if (i.in_group(dsc::kGroupCall)) return !ax_written && gives_four(i);
        if (i.in_group(dsc::kGroupInt)) return false;
        if (any(i.regs_write, {"dx", "edx"})) {
            if (i.mn == "div" || i.mn == "idiv") return false;
            if (i.mn == "cwd" || i.mn == "mul" || i.mn == "imul") return !ax_written;
            const bool tested = behind != nullptr && behind->in_group(dsc::kGroupJump) && behind->mn != "jmp" && i.mn != "mov";
            return !dx_read && !tested;
        }
        if (any(i.regs_write, {"dl", "dh"})) return false;
        dx_read = dx_read || any(i.regs_read, {"dx", "edx", "dl", "dh"});
        ax_written = ax_written || any(i.regs_write, {"ax", "eax", "al", "ah"});
        behind = &i;
    }
    return false;
}

}  // namespace cb::verify::gate16
