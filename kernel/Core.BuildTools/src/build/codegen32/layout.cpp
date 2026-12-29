#include "build/codegen32/layout.hpp"

#include <algorithm>
#include <iterator>

namespace cb::build::codegen32 {

namespace {

bool goes_on(const Ins& i) { return i.op != Mop::Jump && i.op != Mop::Return && i.op != Mop::ReturnPart && i.op != Mop::JumpTable; }

Ins make(Mop op, int label) {
    Ins i;
    i.op = op;
    i.label = label;
    return i;
}

bool same(const Ins& x, const Ins& y) {
    return x.op == y.op && x.size == y.size && x.a == y.a && x.b == y.b && x.c == y.c && x.symbol == y.symbol && x.takes == y.takes && x.pops == y.pops && x.pushed == y.pushed;
}
bool can_be_shared(const Ins& i) { return i.op != Mop::Jump && i.op != Mop::JumpIf && i.op != Mop::Label && i.op != Mop::Return && i.op != Mop::ReturnPart && i.op != Mop::JumpTable && i.op != Mop::Nothing; }

// The last instructions of pieces that go on at one label, any two that are the same: Visual C++ compares each with one piece only.
bool share_any_end(Unit& u) {
    std::vector<Ins>& code = u.code;
    for (std::size_t kept = 1; kept < code.size(); ++kept) {
        if (code[kept].op != Mop::Jump || !can_be_shared(code[kept - 1])) continue;
        for (std::size_t j = kept + 1; j < code.size(); ++j) {
            if (code[j].op != Mop::Jump || code[j].label != code[kept].label || !same(code[j - 1], code[kept - 1])) continue;
            // (the later one stays: what jumps there jumps over less)
            const int label = u.labels++;
            code[kept].label = label;
            code.insert(code.begin() + static_cast<std::ptrdiff_t>(j) - 1, make(Mop::Label, label));
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(kept) - 1);
            return true;
        }
    }
    return false;
}


}  // namespace

void move_to_jumps(Unit& u) {
    std::vector<Ins>& code = u.code;
    for (std::size_t moves = 0; moves < code.size(); ++moves) {
        std::vector<int> used(static_cast<std::size_t>(u.labels), 0);
        for (const Ins& i : code)
            each_target(i, [&](int label) { ++used[static_cast<std::size_t>(label)]; });
        for (const int label : u.ways_in) used[static_cast<std::size_t>(label)] += 2;
        bool moved = false;
        for (std::size_t at = 0; at < code.size() && !moved; ++at) {
            if (code[at].op != Mop::Jump || used[static_cast<std::size_t>(code[at].label)] != 1) continue;
            const int label = code[at].label;
            const auto to = std::ranges::find_if(code, [&](const Ins& i) { return i.op == Mop::Label && i.label == label; });
            const auto begin = static_cast<std::size_t>(to - code.begin());
            if (to == code.end() || begin == 0 || begin == at + 1 || goes_on(code[begin - 1])) continue;
            std::size_t end = begin + 1;
            while (end < code.size() && code[end].op != Mop::Label && goes_on(code[end])) ++end;
            std::vector<Ins> piece(code.begin() + static_cast<std::ptrdiff_t>(begin) + 1, code.begin() + static_cast<std::ptrdiff_t>(end));
            if (end < code.size() && code[end].op == Mop::Label) piece.push_back(make(Mop::Jump, code[end].label));
            else if (end < code.size()) piece.push_back(code[end++]);
            if (end > at && begin <= at) continue;      // (it is the piece the jump is in)
            std::vector<Ins> now;
            now.reserve(code.size() + 1);
            for (std::size_t i = 0; i < code.size(); ++i) {
                if (i == at) now.insert(now.end(), piece.begin(), piece.end());
                else if (i < begin || i >= end) now.push_back(code[i]);
            }
            code = std::move(now);
            moved = true;
        }
        if (!moved) return;
    }
}

void return_in_place(Unit& u) {
    std::vector<const Ins*> ends(static_cast<std::size_t>(u.labels), nullptr);
    for (std::size_t i = u.code.size(); i-- > 0;) {
        if (u.code[i].op != Mop::Label || i + 1 == u.code.size()) continue;
        const Ins& next = u.code[i + 1];
        ends[static_cast<std::size_t>(u.code[i].label)] = next.op == Mop::Return ? &next : next.op == Mop::Label ? ends[static_cast<std::size_t>(next.label)] : nullptr;
    }
    for (Ins& i : u.code)
        if (i.op == Mop::Jump && ends[static_cast<std::size_t>(i.label)] != nullptr) i = Ins(*ends[static_cast<std::size_t>(i.label)]);
}

void share_ends(Unit& u) {
    std::vector<Ins>& code = u.code;
    for (bool again = true; again;) {
        again = false;
        for (std::size_t l = 1; l < code.size() && !again; ++l) {
            if (code[l].op != Mop::Label) continue;
            // the piece that comes before the label, or the last that jumps to it
            std::size_t kept = l;
            while (kept > 0 && code[kept - 1].op == Mop::Label) --kept;
            if (kept == 0) continue;
            std::vector<std::size_t> jumps;
            for (std::size_t i = 0; i < code.size(); ++i)
                if (code[i].op == Mop::Jump && code[i].label == code[l].label) jumps.push_back(i);
            if (!goes_on(code[kept - 1])) {
                if (jumps.empty()) continue;
                kept = jumps.back();
                jumps.pop_back();
            }
            if (kept == 0 || !can_be_shared(code[kept - 1])) continue;
            for (const std::size_t j : jumps) {
                if (j == 0 || j == kept || !same(code[j - 1], code[kept - 1])) continue;
                const int label = u.labels++;
                code[j].label = label;
                code.insert(code.begin() + static_cast<std::ptrdiff_t>(kept) - 1, make(Mop::Label, label));
                const std::size_t gone = j > kept - 1 ? j : j - 1;      // (one more is before it when it is after the new label)
                code.erase(code.begin() + static_cast<std::ptrdiff_t>(gone));
                again = true;
                break;
            }
        }
        if (!again && u.shortest) again = share_any_end(u);
    }
}

}  // namespace cb::build::codegen32
