#include "formats/pe_x64_flow.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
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
        for (const Code& c : code_) sweep(c);
        for (const auto& [jump, table] : tables_) cases_of(table);
        pointers_in_data();
        follow_all();
        // What no function reached, and still starts as one does: only a computed address, or nothing at all, leads there. (A piece of a function that a
        // table this does not know leads to goes back into that function.)
        for (const std::uint32_t at : after_padding_) {
            const Code* c = holding(at);
            if (starts_.contains(at) || cases_.contains(at) || c->seen[at - c->rva] > 1 || goes_back(*c, at)) continue;
            add(at);
            follow_all();
        }
        // A jump out of its function, past the start of another or back before its own, to where code has ended just before: a tail call, aligned or not
        // (a system call's stub, eleven bytes after the last one's).
        for (bool found = true; found;) {
            found = false;
            for (const auto& [from, to] : jumps_) {
                const auto next = starts_.upper_bound(from);
                if (next == starts_.begin() || starts_.contains(to) || !after_end_.contains(to) || cases_.contains(to)) continue;
                if (to >= *std::prev(next) && (next == starts_.end() || to < *next)) continue;
                add(to);
                follow_all();
                found = true;
            }
        }
        return std::move(starts_);
    }

    std::map<std::uint32_t, std::vector<std::uint32_t>> tables() {
        for (const Code& c : code_) sweep(c);
        std::map<std::uint32_t, std::vector<std::uint32_t>> out;
        for (const auto& [jump, table] : tables_) {
            const auto next = starts_.upper_bound(static_cast<std::uint32_t>(jump));
            if (next == starts_.begin()) continue;
            const std::uint64_t from = *std::prev(next), to = next == starts_.end() ? UINT64_MAX : *next;
            std::vector<std::uint32_t> entries;
            each_case(table, [&](std::uint64_t at) {
                if (at < from || at >= to) return false;
                entries.push_back(static_cast<std::uint32_t>(at));
                return true;
            });
            if (!entries.empty()) out[static_cast<std::uint32_t>(jump)] = std::move(entries);
        }
        return out;
    }

private:
    struct Table {
        std::uint64_t rva = 0;
        bool relative = false;   // 4-byte distances from the table; else 8-byte addresses
    };

    void follow_all() {
        while (!work_.empty()) {
            const std::uint32_t at = work_.back();
            work_.pop_back();
            read(at);
        }
    }

    // Every instruction of a section, one after the other: where an aligned one comes after an end and its padding, and the tables of the switches.
    void sweep(const Code& c) {
        const std::uint8_t* p = c.bytes.data();
        std::size_t left = c.bytes.size();
        std::uint64_t address = c.rva;
        bool ended = true, padded = false;
        std::map<unsigned, std::uint64_t> taken;   // register -> the address a `lea` put there
        std::optional<std::uint64_t> relative;     // a table a distance was read from, until the jump
        while (left != 0) {
            if (!cs::api().cs_disasm_iter(engine_.handle(), &p, &left, &address, engine_.slot())) {
                ++p, --left, ++address;
                ended = false, padded = true;   // (no code: what is behind it may be anything)
                continue;
            }
            const cs_insn& i = *engine_.slot();
            const std::string_view name = i.mnemonic;
            const cs_x86& x = i.detail->x86;
            if (name == "nop" || name == "int3") {
                padded = true;
                continue;
            }
            if (!ended && !std::exchange(padded, false) && i.address % kAlignment == 0) run_into_.insert(static_cast<std::uint32_t>(i.address));
            // (a jump on a condition reads flags nobody has set: no function starts with one)
            const bool conditional = name.starts_with('j') && name != "jmp";
            if (ended && !conditional && i.address % kAlignment == 0 && c.bytes[i.address - c.rva] != 0) after_padding_.insert(static_cast<std::uint32_t>(i.address));
            if (ended) after_end_.insert(static_cast<std::uint32_t>(i.address));
            ended = name == "jmp" || name.starts_with("ret") || name == "ud2";
            const cs_x86_op* const from = x.op_count == 2 && x.operands[1].type == X86_OP_MEM ? &x.operands[1] : nullptr;
            if (name == "jmp" && x.op_count == 1) {
                const cs_x86_op& to = x.operands[0];
                if (to.type == X86_OP_IMM && holding(static_cast<std::uint64_t>(to.imm)) != nullptr) jumps_.emplace_back(static_cast<std::uint32_t>(i.address), static_cast<std::uint32_t>(to.imm));
                if (to.type == X86_OP_MEM && to.mem.scale == 8 && to.mem.index != X86_REG_INVALID) {
                    if (to.mem.base == X86_REG_INVALID) tables_[i.address] = {static_cast<std::uint64_t>(to.mem.disp) - image_.header().image_base, false};
                    else if (const auto base = taken.find(to.mem.base); base != taken.end()) tables_[i.address] = {base->second + static_cast<std::uint64_t>(to.mem.disp), false};
                } else if (to.type == X86_OP_REG && relative) {
                    tables_[i.address] = {*relative, true};
                }
                relative.reset();
            } else if (name == "lea" && from != nullptr && from->mem.base == X86_REG_RIP) {
                taken[x.operands[0].reg] = address + static_cast<std::uint64_t>(from->mem.disp);
            } else if (name == "movsxd" && from != nullptr && from->mem.scale == 4 && taken.contains(from->mem.base)) {
                relative = taken.at(from->mem.base) + static_cast<std::uint64_t>(from->mem.disp);
            }
            if (ended && name != "jmp") taken.clear();
        }
    }

    const std::set<std::uint32_t>& cases_of(const Table& table) {
        const auto [known, fresh] = targets_.try_emplace(table.rva);
        if (fresh)
            each_case(table, [&](std::uint64_t to) {
                known->second.insert(static_cast<std::uint32_t>(to));
                cases_.insert(static_cast<std::uint32_t>(to));
                return true;
            });
        return known->second;
    }

    // Where each entry of a table leads, up to the next table or what is no code: while `take` says so.
    void each_case(const Table& table, const std::function<bool(std::uint64_t)>& take) {
        if (table_places_.empty())
            for (const auto& [jump, other] : tables_) table_places_.insert(other.rva);
        const std::uint64_t size = table.relative ? 4 : 8;
        for (std::uint64_t at = table.rva; at == table.rva || !table_places_.contains(at); at += size) {
            const auto bytes = image_.read_rva(at, size);
            if (!bytes || bytes->size() < size) break;
            std::uint64_t to = 0;
            if (table.relative) {
                std::int32_t away = 0;
                std::memcpy(&away, bytes->data(), sizeof away);
                to = table.rva + static_cast<std::uint64_t>(static_cast<std::int64_t>(away));
            } else {
                std::memcpy(&to, bytes->data(), sizeof to);
                to -= image_.header().image_base;
            }
            if (holding(to) == nullptr || !take(to)) break;
        }
    }

    // Whether the code at `start`, up to its first end, jumps back into a function before it.
    bool goes_back(const Code& c, std::uint32_t start) {
        const auto [known, fresh] = goes_back_.try_emplace(start, false);
        if (fresh) known->second = jumps_back(c, start);
        return known->second;
    }
    bool jumps_back(const Code& c, std::uint32_t start) {
        const std::uint8_t* p = c.bytes.data() + (start - c.rva);
        std::size_t left = c.bytes.size() - (start - c.rva);
        std::uint64_t address = start, reach = start;
        while (left != 0 && cs::api().cs_disasm_iter(look_.handle(), &p, &left, &address, look_.slot())) {
            const cs_insn& i = *look_.slot();
            const std::string_view name = i.mnemonic;
            const cs_x86& x = i.detail->x86;
            if (name.starts_with('j') && x.op_count == 1 && x.operands[0].type == X86_OP_IMM) {
                const auto to = static_cast<std::uint64_t>(x.operands[0].imm);
                if (to < start && !starts_.contains(static_cast<std::uint32_t>(to)) && !after_padding_.contains(static_cast<std::uint32_t>(to))) return true;
                if (to > start && c.contains(to)) reach = std::max(reach, to);
            }
            if ((name == "jmp" || name.starts_with("ret") || name == "ud2" || name == "int3") && address > reach) return false;
        }
        return false;
    }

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
        if (c->bytes[at] == kInt3 || c->bytes[at] == 0 || cases_.contains(static_cast<std::uint32_t>(rva))) return false;
        if (after_padding_.contains(static_cast<std::uint32_t>(rva))) return true;
        if (run_into_.contains(static_cast<std::uint32_t>(rva))) return false;   // (`jb` with a distance of CC before it)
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
            if (own && address > reach && starts_.contains(static_cast<std::uint32_t>(address))) return;   // (its last call does not come back)
            if (!own && (*p == kInt3 || (address != start && starts_.contains(static_cast<std::uint32_t>(address))))) return;
            // (aligned, after an end and its padding, and nothing of this function's: what starts there is looked at by itself)
            if (!own && address != start && after_padding_.contains(static_cast<std::uint32_t>(address)) && !cases_.contains(static_cast<std::uint32_t>(address)) && !goes_back(*c, static_cast<std::uint32_t>(address))) return;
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
                if (const auto table = tables_.find(i.address); table != tables_.end())
                    for (const std::uint32_t to : cases_of(table->second))
                        if (c->contains(to)) reach = std::max<std::uint64_t>(reach, to);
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
        if (run_into_.contains(static_cast<std::uint32_t>(target))) return false;
        return c->bytes[static_cast<std::size_t>(target - c->rva) - 1] == kInt3 || (after_padding_.contains(static_cast<std::uint32_t>(target)) && starts_.contains(static_cast<std::uint32_t>(target)));
    }

    const pe::Image& image_;
    std::vector<Code> code_;
    std::set<std::uint32_t> starts_;
    std::set<std::uint32_t> after_padding_;             // aligned, after an end and nothing but padding
    std::set<std::uint32_t> run_into_;                  // aligned, and the instruction before goes on to it
    std::set<std::uint32_t> after_end_;                 // the same, aligned or not
    std::vector<std::pair<std::uint32_t, std::uint32_t>> jumps_;   // every direct jump: from, to
    std::map<std::uint64_t, Table> tables_;             // by the jump through each
    std::set<std::uint64_t> table_places_;              // each table's own
    std::map<std::uint64_t, std::set<std::uint32_t>> targets_;   // by table
    std::set<std::uint32_t> cases_;                     // where the tables lead: inside functions
    std::vector<std::uint32_t> work_;
    std::map<std::uint32_t, bool> goes_back_;
    cs::Engine look_{CS_ARCH_X86, CS_MODE_64, {.detail = true, .slot = true}};   // (jumps_back's, beside the reading of a function)
    cs::Engine engine_{CS_ARCH_X86, CS_MODE_64, {.detail = true, .slot = true}};
};

}  // namespace

std::set<std::uint32_t> follow(const pe::Image& image, std::set<std::uint32_t> starts) { return Flow(image, std::move(starts)).run(); }

std::map<std::uint32_t, std::vector<std::uint32_t>> tables(const pe::Image& image, const std::set<std::uint32_t>& starts) { return Flow(image, starts).tables(); }

}  // namespace cb::formats::pe_x64_flow
