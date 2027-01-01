#include "verify/gate16/handed16.hpp"

#include <algorithm>
#include <format>
#include <iterator>

#include "emulate/emulator.hpp"

namespace cb::verify::gate16 {

namespace w16 = emulate::windows16;

// Every byte is taken for the start of an instruction, so that no address and no read is missed.
FrameUse frame_use(ByteView code) {
    FrameUse out;
    for (std::size_t i = 0; i + 2 < code.size(); ++i) {
        const std::uint8_t modrm = code[i + 1], mod = modrm >> 6, reg = modrm >> 3 & 7;
        if ((modrm & 7) != 6 || (mod != 1 && (mod != 2 || i + 3 >= code.size()))) continue;   // [bp+d] alone
        const int at = mod == 1 ? static_cast<std::int8_t>(code[i + 2]) : static_cast<std::int16_t>(code[i + 2] | code[i + 3] << 8);
        if (at >= 0) continue;
        const std::uint8_t op = code[i];
        if (op == 0x8D) {
            out.taken.insert(at);
            continue;
        }
        const bool stores = op == 0x88 || op == 0x89 || op == 0x8C || op == 0x8F || op == 0xC6 || op == 0xC7 || (op == 0xD9 && (reg == 2 || reg == 3 || reg == 7)) ||
                            (op == 0xDD && (reg == 2 || reg == 3 || reg == 7));
        // (and the ones that change what is there, `or word ptr [bp-4], 8`: a word of flags is put together so, and never looked at)
        const bool changes = (op < 0x38 && (op & 7) <= 1) || (op >= 0x80 && op <= 0x83 && reg != 7) || op == 0xC0 || op == 0xC1 || (op >= 0xD0 && op <= 0xD3) ||
                             ((op == 0xF6 || op == 0xF7) && (reg == 2 || reg == 3)) || ((op == 0xFE || op == 0xFF) && reg <= 1);
        if (stores || changes) continue;
        const bool wide = i > 0 && code[i - 1] == 0x66;
        const int size = op >= 0xD8 && op <= 0xDF ? 8 : wide || op == 0xC4 || op == 0xC5 || (op == 0xFF && (reg == 3 || reg == 5)) ? 4 : 2;
        for (int k = 0; k < size; ++k) out.read.insert(at + k);
    }
    return out;
}

// A record in the frame has no border of its own: the next local lies right behind it, and elsewhere in the build. So a byte is the record's where no other address
// is taken before it, and where the function never reads it itself, as it does its own locals, or one instruction filled the place from its start through that byte.
std::vector<HandedRecord> handed_records(const w16::Trace16& t, const FrameUse& use, std::size_t data_length) {
    std::vector<HandedRecord> out;
    if (t.observed.writes_seen.value_or(0) >= emulate::emulator::kMaxMem) return out;
    struct Made {
        std::int64_t n;
        const std::string* name;
        std::vector<std::int64_t> words;
    };
    std::vector<Made> made;
    for (const w16::CalleeCall& c : t.calls_out) made.push_back({c.n, &c.name, {c.args.begin(), c.args.end()}});
    for (const emulate::ImportHit& h : t.imports_hit) {
        const std::size_t removed = h.arg_bytes && *h.arg_bytes > 0 ? static_cast<std::size_t>(*h.arg_bytes) / 2 : h.cleaned / 2;
        const std::size_t words = h.interrupt ? 0 : std::min(removed, h.args_stack.size());
        made.push_back({h.n, &h.api, {h.args_stack.begin(), h.args_stack.begin() + static_cast<std::ptrdiff_t>(words)}});
    }
    std::ranges::stable_sort(made, {}, &Made::n);
    const auto& writes = t.observed.mem_writes;
    // (BP as the function set it up: the place the caller's was pushed to, or one more than it, as Windows marks a far frame)
    std::optional<std::int64_t> bp;
    for (const auto& w : writes)
        if (w16::kStackBase <= w.addr && w.addr < w16::kStackBase + 0x10000ull && w.size == 2 && (w.value == t.entry_regs.bp || w.value == t.entry_regs.bp + 1u)) {
            bp = static_cast<std::int64_t>(w.addr - w16::kStackBase);
            break;
        }
    // (a far function of Windows pushes its caller's DS right below BP, before it stores anything else: that word is nobody's local, and a record under it ends there.
    // CALENDAR's 3:08B3 hands on a text of 12 bytes and the two behind it. The DS of a far pointer a record ends with is stored after other words of it)
    const bool keeps_ds = bp && [&] {
        const std::uint64_t place = w16::kStackBase + static_cast<std::uint64_t>(*bp - 2);
        bool pushed = false, below = false;
        for (const auto& w : writes) {
            if (w.addr < w16::kStackBase || w.addr >= place + 2) continue;
            if (w.addr + w.size > place) {
                if (below || pushed || w.addr != place || w.size != 2 || w.value != t.entry_regs.ds) return false;
                pushed = true;
            }
            below = true;
        }
        return pushed;
    }();
    const int top = keeps_ds ? -2 : 0;
    // (an application's stack is in its data segment: a near pointer to a local is one word there, whatever DS was when the function was entered)
    const bool shared = t.entry_regs.ss == t.entry_regs.ds || (t.layout.data_base && *t.layout.data_base == w16::kStackBase);
    struct Byte {
        std::uint8_t value;
        std::int64_t block;   // where the run of stores by one instruction that it is in begins; its own place where there is none
    };
    std::map<std::uint64_t, Byte> now;
    struct Run {
        std::uint64_t first = 0, next = 0;
        int pieces = 0;
    };
    std::map<std::uint64_t, Run> runs;   // (by the instruction)
    std::size_t done = 0;
    for (std::size_t call = 0; call < made.size(); ++call) {
        for (; done < writes.size() && static_cast<std::int64_t>(writes[done].n) <= made[call].n; ++done) {
            const auto& w = writes[done];
            Run& run = runs[w.pc];
            if (run.pieces == 0 || w.addr != run.next) run = {w.addr, w.addr, 0};
            run.next = w.addr + w.size;
            ++run.pieces;
            for (std::uint64_t i = 0; i < w.size; ++i) {
                if (i < 8) now.insert_or_assign(w.addr + i, Byte{static_cast<std::uint8_t>(w.value >> (8 * i)), static_cast<std::int64_t>(w.addr)});
                else now.erase(w.addr + i);   // (what it stored there is not recorded)
            }
            if (run.pieces >= 3)
                for (auto it = now.lower_bound(run.pieces == 3 ? run.first : w.addr); it != now.end() && it->first < run.next; ++it) it->second.block = static_cast<std::int64_t>(run.first);
        }
        const std::vector<std::int64_t>& words = made[call].words;
        for (std::size_t k = 0; k < words.size(); ++k) {
            HandedRecord record{call, k, *made[call].name};
            const bool in_stack = shared || (k + 1 < words.size() && words[k + 1] == t.entry_regs.ss);
            if (bp && in_stack && words[k] < *bp && use.taken.contains(static_cast<int>(words[k] - *bp))) {
                const int from = static_cast<int>(words[k] - *bp);
                const auto next = use.taken.upper_bound(from);
                record.border = (next == use.taken.end() ? top : std::min(*next, top)) - from;
                const std::int64_t place = static_cast<std::int64_t>(w16::kStackBase) + words[k];
                for (auto it = now.lower_bound(static_cast<std::uint64_t>(place)); it != now.end() && static_cast<std::int64_t>(it->first) < place + record.border; ++it) {
                    const int j = static_cast<int>(static_cast<std::int64_t>(it->first) - place);
                    record.stored.emplace(j, it->second.value);
                    if (!use.read.contains(from + j) || it->second.block <= place) record.meant.insert(j);
                }
            } else if (t.layout.data_base && words[k] >= 0 && static_cast<std::size_t>(words[k]) < data_length) {
                // (the data segment is laid out as the original's: what is stored there in one piece from the address on is the same in the build)
                const std::uint64_t place = std::uint64_t{*t.layout.data_base} + static_cast<std::uint64_t>(words[k]);
                for (auto it = now.find(place); it != now.end() && it->first == place + record.stored.size(); ++it) {
                    record.meant.insert(static_cast<int>(record.stored.size()));
                    record.stored.emplace(static_cast<int>(record.stored.size()), it->second.value);
                }
                record.border = static_cast<int>(record.stored.size());
            }
            if (!record.stored.empty() || record.border != 0) out.push_back(std::move(record));
        }
    }
    return out;
}

// The first byte of a record the two hand on that is another in ours, but those in `unsaid`, and what the verdict says of it. Only calls both made are asked about.
std::optional<std::pair<HandedByte, std::string>> handed_difference(const std::vector<HandedRecord>& original, const lanes::PointerName& name_orig,
                                                                    const std::vector<HandedRecord>& ours, const lanes::PointerName& name_ours, std::size_t calls,
                                                                    const std::set<HandedByte>& unsaid) {
    const auto word = [](const HandedRecord& h, int j) -> std::optional<std::int64_t> {
        const auto low = h.stored.find(j), high = h.stored.find(j + 1);
        return low == h.stored.end() || high == h.stored.end() ? std::nullopt : std::optional<std::int64_t>(low->second | high->second << 8);
    };
    // (an address in it: of a place in the frame, which each build lays out its own way, or of one of the module's functions, which lies elsewhere in the build)
    const auto same_address = [&](const HandedRecord& x, const HandedRecord& y, int j) {
        for (int from = j - 1; from <= j; ++from) {
            const auto a = word(x, from), b = word(y, from);
            if (a && b && *a >= w16::kSharedStackLow && *a < 0xFFF0 && *b >= w16::kSharedStackLow && *b < 0xFFF0) return true;
            const auto a_segment = word(x, from + 2), b_segment = word(y, from + 2);
            if (!a || !b || !a_segment || !b_segment) continue;
            const auto function = name_orig(*a, *a_segment);
            if (function && function == name_ours(*b, *b_segment)) return true;
        }
        return false;
    };
    for (const HandedRecord& x : original) {
        if (x.call >= calls) break;
        const auto y = std::ranges::find_if(ours, [&](const HandedRecord& h) { return h.call == x.call && h.argument == x.argument; });
        if (y == ours.end()) continue;
        const auto says = [&](int j, const std::string& a, const std::string& b) {
            return std::pair(HandedByte{x.call, x.argument, j}, std::format("hands {} another record: byte {} at argument {}: original {}, ours {}", x.name, j, x.argument + 1, a, b));
        };
        for (const auto& [j, value] : x.stored) {
            if (!x.meant.contains(j) || j >= y->border || unsaid.contains({x.call, x.argument, j})) continue;
            const auto mine = y->stored.find(j);
            if (mine == y->stored.end()) return says(j, std::format("{:02x}", value), "none");
            if (y->meant.contains(j) && mine->second != value && !same_address(x, *y, j)) return says(j, std::format("{:02x}", value), std::format("{:02x}", mine->second));
        }
        // (a byte the original leaves as it was is the record's as long as more of the record follows. Behind its last one ours may have any local: SUWIN's 4:8740
        // hands on a text of 24 bytes, and its C keeps half an address there that it never looks at again)
        const int end = std::min(x.border, x.meant.empty() ? 0 : *x.meant.rbegin() + 1);
        for (const auto& [j, value] : y->stored)
            if (y->meant.contains(j) && j < end && !x.stored.contains(j) && !unsaid.contains({x.call, x.argument, j})) return says(j, "none", std::format("{:02x}", value));
    }
    return std::nullopt;
}

void add_unsaid(std::set<HandedByte>& unsaid, const std::vector<HandedRecord>& original, const std::vector<HandedRecord>& again, const std::function<bool(std::size_t)>& same_call) {
    for (const HandedRecord& x : original) {
        const auto y = std::ranges::find_if(again, [&](const HandedRecord& h) { return h.call == x.call && h.argument == x.argument; });
        const bool comparable = y != again.end() && same_call(x.call);
        for (int j = 0; j < x.border; ++j) {
            const auto was = x.stored.find(j);
            const bool had = was != x.stored.end();
            bool same = false;
            if (comparable) {
                const auto is = y->stored.find(j);
                same = had == (is != y->stored.end()) && (!had || was->second == is->second);
            }
            if (!same) unsaid.insert({x.call, x.argument, j});
        }
    }
}

}  // namespace cb::verify::gate16
