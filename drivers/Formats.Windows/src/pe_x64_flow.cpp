#include "formats/pe_x64_flow.hpp"

#include <algorithm>
#include <cstring>
#include <optional>
#include <string_view>
#include <vector>

#include "core/capstone_api.hpp"

namespace cb::formats::pe_x64_flow {

namespace {

namespace cs = cb::disasm::capstone;

constexpr std::uint8_t kInt3 = 0xCC, kRet = 0xC3;
constexpr std::uint32_t kAlignment = 16;

struct Code {
    std::uint32_t rva = 0;
    ByteView bytes;
    std::vector<std::uint32_t> seen;   // at each instruction read: how far the function that read it reached, 1 where it was past its end; 0: not read
    bool contains(std::uint64_t at) const { return at >= rva && at < rva + bytes.size(); }
};

class Flow {
public:
    Flow(const pe::Image& image, std::set<std::uint32_t> starts) : image_(image), starts_(std::move(starts)), work_(starts_.begin(), starts_.end()) {
        for (const pe::Section& s : image.sections())
            if (s.is_code()) {
                const ByteView bytes = image.section_data(s);
                code_.push_back({static_cast<std::uint32_t>(s.virtual_address), bytes, std::vector<std::uint32_t>(bytes.size())});
            }
    }

    std::set<std::uint32_t> run() {
        pointers_in_data();
        while (!work_.empty()) {
            const std::uint32_t at = work_.back();
            work_.pop_back();
            read(at);
        }
        return std::move(starts_);
    }

private:
    const Code* holding(std::uint64_t rva) const {
        const auto it = std::ranges::find_if(code_, [&](const Code& c) { return c.contains(rva); });
        return it == code_.end() ? nullptr : &*it;
    }

    void add(std::uint64_t rva) {
        if (starts_.insert(static_cast<std::uint32_t>(rva)).second) work_.push_back(static_cast<std::uint32_t>(rva));
    }

    // Whether a function can start at `rva`, as its bytes say: aligned, and the code before it has ended.
    bool after_an_end(std::uint64_t rva) const {
        const Code* c = holding(rva);
        if (c == nullptr || rva % kAlignment != 0) return false;
        const std::size_t at = static_cast<std::size_t>(rva - c->rva);
        if (c->bytes[at] == kInt3 || c->bytes[at] == 0) return false;
        return at == 0 || c->bytes[at - 1] == kInt3 || c->bytes[at - 1] == kRet;
    }

    void pointers_in_data() {
        const std::uint64_t base = image_.header().image_base;
        for (const pe::Section& s : image_.sections()) {
            if (s.is_code()) continue;
            const ByteView data = image_.section_data(s);
            for (std::size_t k = 0; k + 8 <= data.size(); k += 8) {
                std::uint64_t value = 0;
                std::memcpy(&value, data.data() + k, sizeof value);
                if (value > base && after_an_end(value - base)) add(value - base);
            }
        }
    }

    // One function, from its start to the padding after it. `reach` is the furthest place a branch of it goes: up to there the code is certainly its own.
    // Past it (the cases of a switch, which only a table names) a call counts only where a function can start: what is read may be a table. What another
    // function has read, and reached as far from, is not read again once this one has come to an end or a jump away: it says nothing new, and every function
    // would go on through all that follow it.
    void read(std::uint32_t start) {
        const auto c = std::ranges::find_if(code_, [&](const Code& held) { return held.contains(start); });
        if (c == code_.end()) return;
        const std::uint8_t* p = c->bytes.data() + (start - c->rva);
        std::size_t left = c->bytes.size() - (start - c->rva);
        std::uint64_t address = start, reach = start;
        bool own = true, left_once = false;
        while (left != 0) {
            if (!own && (*p == kInt3 || (address != start && starts_.contains(static_cast<std::uint32_t>(address))))) return;
            const std::size_t here = static_cast<std::size_t>(address - c->rva);
            const std::uint32_t now = own ? static_cast<std::uint32_t>(reach) : 1;
            if (left_once && c->seen[here] >= now) return;
            c->seen[here] = std::max(c->seen[here], now);
            if (!cs::api().cs_disasm_iter(engine_.handle(), &p, &left, &address, engine_.slot())) return;
            const cs_insn& i = *engine_.slot();
            const std::string_view name = i.mnemonic;
            const cs_x86& x = i.detail->x86;
            std::optional<std::uint64_t> target;
            if (x.op_count == 1 && x.operands[0].type == X86_OP_IMM) target = static_cast<std::uint64_t>(x.operands[0].imm);
            bool ends = false;
            if (name == "call") {
                if (target && holding(*target) != nullptr && *target != address && (own || after_an_end(*target))) add(*target);
            } else if (name == "jmp") {
                ends = true;
                if (target && after_an_end(*target) && left_behind(start, address, *target)) add(*target);
                else if (target && c->contains(*target)) reach = std::max(reach, *target);
            } else if (name.starts_with('j') || name.starts_with("loop")) {
                if (target && c->contains(*target)) reach = std::max(reach, *target);
            } else if (name.starts_with("ret") || name.starts_with("iret") || name == "ud2" || name == "int3" || name == "hlt") {
                ends = name != "hlt";
            } else if (name == "lea" && x.op_count == 2 && x.operands[1].type == X86_OP_MEM && x.operands[1].mem.base == X86_REG_RIP) {
                const std::uint64_t to = address + static_cast<std::uint64_t>(x.operands[1].mem.disp);
                if (after_an_end(to)) add(to);
            }
            left_once = left_once || ends;
            if (ends && address > reach) own = false;
            else if (address <= reach) own = true;
        }
    }

    // Whether `target` is outside the function at `start`, read up to `at`: before it, or after padding that no branch has crossed.
    bool left_behind(std::uint32_t start, std::uint64_t at, std::uint64_t target) const {
        if (target < start) return true;
        if (target < at) return false;
        const Code* c = holding(target);
        return c->bytes[static_cast<std::size_t>(target - c->rva) - 1] == kInt3;
    }

    const pe::Image& image_;
    std::vector<Code> code_;
    std::set<std::uint32_t> starts_;
    std::vector<std::uint32_t> work_;
    cs::Engine engine_{CS_ARCH_X86, CS_MODE_64, {.detail = true, .slot = true}};
};

}  // namespace

std::set<std::uint32_t> follow(const pe::Image& image, std::set<std::uint32_t> starts) { return Flow(image, std::move(starts)).run(); }

}  // namespace cb::formats::pe_x64_flow
