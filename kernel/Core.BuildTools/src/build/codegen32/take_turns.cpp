#include "build/codegen32/take_turns.hpp"

#include <algorithm>
#include <array>
#include <optional>

#include "build/codegen32/flow.hpp"

namespace cb::build::codegen32 {

namespace {

constexpr std::array<Reg, 3> kTurns{EAX, ECX, EDX};

bool has(const std::vector<Reg>& all, Reg r) { return std::ranges::find(all, r) != all.end(); }
// How often it is named, but as what is only written.
int named(const Ins& i, Reg r) {
    int n = 0;
    Ins copy = i;
    if (writes_first(i) && !reads_first(i) && i.a.is_register() && !(i.a == i.b)) copy.a = {};
    each_register(copy, [&](const Reg& k) { n += k == r; });
    return n;
}

class Turns {
public:
    explicit Turns(Unit& u) : u_(u) {}

    void run() {
        const std::size_t count = blocks().size();
        for (std::size_t b = 0; b < count; ++b) {
            const Block block = blocks()[b];
            for (std::size_t at = block.begin; at < block.end; ++at) {
                const Ins& i = u_.code[at];
                if (i.op == Mop::Label) written_ = {};
                if ((i.op == Mop::Call || i.op == Mop::CallThrough) && gives_result(block, at)) written_[EAX] = static_cast<int>(at) + 1;
                if (i.op == Mop::Call || i.op == Mop::CallThrough || !i.a.is_register() || !writes_first(i) || std::ranges::find(kTurns, i.a.reg) == kTurns.end()) continue;
                if ((i.op == Mop::Mov || i.op == Mop::MovZero || i.op == Mop::MovSign || (i.op == Mop::Lea && !u_.favour_size)) && i.b.is_memory()) give(blocks()[b], at);
                written_[u_.code[at].a.reg] = static_cast<int>(at) + 1;
            }
        }
    }

private:
    // Whether what a call leaves in EAX is used.
    bool gives_result(const Block& b, std::size_t at) const {
        for (std::size_t k = at + 1; k < b.end; ++k) {
            const Effects e = effects_of(u_.code[k]);
            if (has(e.reads, EAX)) return true;
            if (has(e.writes, EAX)) return false;
        }
        return b.live_out.has(EAX);
    }
    std::vector<Block> blocks() const { return blocks_of(u_.code, kFirstVirtual, u_.labels); }

    // Up to where the register written at `at` is wanted; nothing: it is changed, asked for by its number or wanted after the block.
    std::optional<std::size_t> last_use(const Block& b, std::size_t at) const {
        const Reg r = u_.code[at].a.reg;
        std::optional<std::size_t> end;
        for (std::size_t k = at + 1; k < b.end; ++k) {
            const Effects e = effects_of(u_.code[k]);
            const bool reads = has(e.reads, r), writes = has(e.writes, r);
            if (reads) {
                if (static_cast<int>(std::ranges::count(e.reads, r)) != named(u_.code[k], r) || is_shift_by(u_.code[k], r)) return std::nullopt;
                if (u_.code[k].a.is_register() && u_.code[k].a.reg == r && writes_first(u_.code[k]) && reads_first(u_.code[k])) return std::nullopt;
                end = k;
            }
            if (writes) return end;
        }
        return b.live_out.has(r) ? std::nullopt : end;
    }
    static bool is_shift_by(const Ins& i, Reg r) { return (i.op == Mop::Shl || i.op == Mop::Shr || i.op == Mop::Sar) && i.b.is_register() && i.b.reg == r; }

    bool is_free(const Block& b, std::size_t at, std::size_t end, Reg r) const {
        RegisterSet live = b.live_out;
        for (std::size_t k = b.end; k-- > at;) {
            const Effects e = effects_of(u_.code[k]);
            if (k <= end && k > at && has(e.reads, r)) return false;
            if (k < end && live.has(r)) return false;
            if (k < end && k > at && has(e.writes, r)) return false;
            step_back(u_.code[k], live);
        }
        return true;
    }
    void give(const Block& b, std::size_t at) {
        const std::optional<std::size_t> end = last_use(b, at);
        if (!end) return;
        const Reg now = u_.code[at].a.reg;
        std::array<Reg, 3> turns = kTurns;
        std::ranges::stable_sort(turns, {}, [&](Reg r) { return written_[r]; });
        for (const Reg next : turns) {
            if (written_[next] == written_[now]) return;
            if (!is_free(b, at, *end, next)) continue;
            u_.code[at].a.reg = next;
            for (std::size_t k = at + 1; k <= *end; ++k) {
                if (k == *end) {      // (the last may write it again)
                    Ins& i = u_.code[k];
                    const bool writes = i.a.is_register() && i.a.reg == now && writes_first(i);
                    each_register(i, [&](Reg& r) { if (r == now) r = next; });
                    if (writes) i.a.reg = now;
                } else each_register(u_.code[k], [&](Reg& r) { if (r == now) r = next; });
            }
            return;
        }
    }

    Unit& u_;
    std::array<int, 3> written_{};      // where each was written last; 0: nowhere
};

}  // namespace

void take_turns(Unit& u) { Turns(u).run(); }

}  // namespace cb::build::codegen32
