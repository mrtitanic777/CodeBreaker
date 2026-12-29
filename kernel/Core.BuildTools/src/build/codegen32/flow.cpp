#include "build/codegen32/flow.hpp"

#include <algorithm>

namespace cb::build::codegen32 {

bool RegisterSet::add_all(const RegisterSet& other) {
    bool grew = false;
    for (std::size_t w = 0; w < words_.size(); ++w) {
        const std::uint64_t now = words_[w] | other.words_[w];
        grew = grew || now != words_[w];
        words_[w] = now;
    }
    return grew;
}

void step_back(const Ins& i, RegisterSet& live) {
    const Effects e = effects_of(i);
    for (const Reg r : e.writes) live.remove(r);
    for (const Reg r : e.reads) live.add(r);
}

bool flags_wanted_after(const std::vector<Ins>& code, std::size_t at) {
    std::vector<std::size_t> left;
    std::vector<int> seen;
    const auto goes_on_at = [&](int label) {
        if (std::ranges::find(seen, label) != seen.end()) return;
        seen.push_back(label);
        const auto to = std::ranges::find_if(code, [&](const Ins& i) { return i.op == Mop::Label && i.label == label; });
        if (to != code.end()) left.push_back(static_cast<std::size_t>(to - code.begin()));
    };
    const auto leave = [&](std::size_t from) {
        const Ins& i = code[from];
        each_target(i, goes_on_at);
        if (i.op != Mop::Jump && i.op != Mop::Return && i.op != Mop::ReturnPart && i.op != Mop::JumpTable && from + 1 < code.size()) left.push_back(from + 1);
    };
    leave(at);
    while (!left.empty()) {
        const std::size_t now = left.back();
        left.pop_back();
        const Effects e = effects_of(code[now]);
        if (e.reads_flags) return true;
        if (!e.writes_flags) leave(now);
    }
    return false;
}

std::vector<Block> blocks_of(const std::vector<Ins>& code, std::size_t registers, int labels) {
    std::vector<Block> blocks;
    std::vector<int> at_label(static_cast<std::size_t>(labels), -1);
    for (std::size_t i = 0; i < code.size();) {
        Block b;
        b.begin = i;
        while (i < code.size() && code[i].op == Mop::Label) at_label[static_cast<std::size_t>(code[i++].label)] = static_cast<int>(blocks.size());
        while (i < code.size() && code[i].op != Mop::Label) {
            if (ends_block(code[i++].op)) break;
        }
        b.end = i;
        b.live_in = b.live_out = RegisterSet(registers);
        blocks.push_back(std::move(b));
    }
    for (std::size_t b = 0; b < blocks.size(); ++b) {
        const Ins& last = code[blocks[b].end - 1];
        const auto leads = [&](int to) {
            blocks[b].after.push_back(to);
            blocks[static_cast<std::size_t>(to)].before.push_back(static_cast<int>(b));
        };
        std::vector<int> to;
        each_target(last, [&](int label) { to.push_back(at_label[static_cast<std::size_t>(label)]); });
        std::ranges::sort(to);
        to.erase(std::ranges::unique(to).begin(), to.end());
        for (const int t : to) leads(t);
        if (last.op != Mop::Jump && last.op != Mop::Return && last.op != Mop::ReturnPart && last.op != Mop::JumpTable && b + 1 < blocks.size()) leads(static_cast<int>(b) + 1);
    }
    for (bool again = true; again;) {
        again = false;
        for (std::size_t b = blocks.size(); b-- > 0;) {
            Block& k = blocks[b];
            for (const int to : k.after) k.live_out.add_all(blocks[static_cast<std::size_t>(to)].live_in);
            RegisterSet live = k.live_out;
            for (std::size_t i = k.end; i-- > k.begin;) step_back(code[i], live);
            again = k.live_in.add_all(live) || again;
        }
    }
    return blocks;
}

}  // namespace cb::build::codegen32
