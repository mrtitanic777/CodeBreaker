#include "verify/lanes/win16.hpp"

#include <algorithm>
#include <cctype>
#include <format>

#include "base/cache.hpp"
#include "core/capstone_api.hpp"
#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "decompile/describe.hpp"
#include "emulate/native_shadow.hpp"
#include "platforms/win16.hpp"
#include "verify/gate16/handed16.hpp"
#include "verify/gate16/isolated16.hpp"
#include "l2/backends/c.hpp"
#include "jobs/workers.hpp"

namespace cb::verify::lanes {

namespace {

namespace w16 = emulate::windows16;
namespace stdfs = std::filesystem;

constexpr std::size_t kW16ArgWords = platforms::kWin16ArgumentWords;
constexpr std::uint16_t kW16Safe = w16::kSafeSelector;

std::int64_t w16_signed(std::uint64_t v) { return static_cast<std::int64_t>(v); }

// ---- the scattered inputs ---------------------------------------------------------------------------------------------------

// The small generator the four scattered inputs draw from (SplitMix64, seeded with 0x16: the same on every run and machine).
class W16Rng {
public:
    explicit W16Rng(std::uint64_t seed) : state_(seed) {}
    std::uint64_t next() {
        std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    std::uint64_t below(std::uint64_t n) { return next() % n; }

private:
    std::uint64_t state_;
};

Vector16 w16_input(const std::vector<std::uint64_t>& words) {
    Vector16 v;
    for (std::uint64_t w : words) v.args.push_back(w16_signed(w));
    return v;
}

// ---- the explorer's view of an input ------------------------------------------------------------------------------------------

// The explorer reads an input's arguments as words rising up the stack from `args_at`; the tracer pushes them in Pascal order, the first deepest. So to
// the explorer an input's words are the other way round, and its memory is linear addresses of the original's run -- in the data segment (offset there in
// whichever build), or the scratch segment pointers go to (at one place in every build); a place elsewhere is not something an input sets.
guided::Input w16_to_explorer(const Vector16& v, std::optional<std::uint32_t> ds) {
    guided::Input g;
    for (auto it = v.args.rbegin(); it != v.args.rend(); ++it) g.args.push_back(static_cast<std::uint64_t>(*it));
    if (!v.mem.empty()) {
        std::vector<guided::MemInit> blocks;
        for (const w16::MemoryInit& m : v.mem) {
            if (const auto* at = std::get_if<std::uint32_t>(&m.where)) blocks.push_back({*at, m.data});
            else if (ds) blocks.push_back({static_cast<std::uint64_t>(*ds) + std::get<w16::DataOffset>(m.where).offset, m.data});
            else blocks.push_back({std::get<w16::DataOffset>(m.where).offset, m.data});
        }
        g.mem_init = std::move(blocks);
    }
    if (v.stub_ret) g.stub_ret = static_cast<std::uint64_t>(*v.stub_ret);
    if (v.vary != 0) g.extra["vary"] = static_cast<std::int64_t>(v.vary);
    if (v.registers) g.extra["registers"] = std::int64_t{(*v.registers)[0]} | std::int64_t{(*v.registers)[1]} << 16 | std::int64_t{(*v.registers)[2]} << 32;
    for (const auto& [call, answer] : v.answers) g.answers[call] = answer;
    return g;
}

Vector16 w16_from_explorer(const guided::Input& g, std::optional<std::uint32_t> ds) {
    Vector16 v;
    for (auto it = g.args.rbegin(); it != g.args.rend(); ++it) v.args.push_back(static_cast<std::int64_t>(*it & 0xFFFF));
    if (g.mem_init) {
        for (const guided::MemInit& m : *g.mem_init) {
            // (a word at a segment's last byte ends with it: past it is no memory to write, and a run that cannot begin judges nothing -- GDI's 34:88E6)
            const auto within = [&](std::uint64_t base) {
                return Bytes(m.data.begin(), m.data.begin() + static_cast<std::ptrdiff_t>(std::min<std::uint64_t>(m.data.size(), base + 0x10000 - m.address)));
            };
            if (ds && *ds <= m.address && m.address < static_cast<std::uint64_t>(*ds) + 0x10000)
                v.mem.push_back({w16::DataOffset{static_cast<std::uint32_t>(m.address - *ds)}, within(*ds)});
            else if (w16::kOtherBase <= m.address && m.address < static_cast<std::uint64_t>(w16::kOtherBase) + 0x10000)
                v.mem.push_back({static_cast<std::uint32_t>(m.address), within(w16::kOtherBase)});
            else if (w16::kScratchBase <= m.address && m.address < static_cast<std::uint64_t>(w16::kScratchBase) + 0x10000)
                v.mem.push_back({static_cast<std::uint32_t>(m.address), within(w16::kScratchBase)});
        }
    }
    if (g.stub_ret) v.stub_ret = static_cast<std::int64_t>(*g.stub_ret & 0xFFFFFFFF);
    if (const auto it = g.extra.find("vary"); it != g.extra.end()) v.vary = static_cast<std::uint32_t>(std::get<std::int64_t>(it->second));
    if (const auto it = g.extra.find("registers"); it != g.extra.end()) {
        const std::int64_t all = std::get<std::int64_t>(it->second);
        v.registers = {static_cast<std::uint16_t>(all), static_cast<std::uint16_t>(all >> 16), static_cast<std::uint16_t>(all >> 32)};
    }
    for (const auto& [call, answer] : g.answers) v.answers[call] = static_cast<std::uint32_t>(answer);
    return v;
}

guided::CompareOp w16_compare_op(emulate::native_trace::CompareOp op) {
    return guided::parse_compare_op(emulate::native_trace::to_text(op));
}

// The original's run as the explorer reads it: its branches (and what each compared), every address that ran, where the arguments are.
guided::Observation w16_observed(const w16::Trace16& r, const Vector16& v, bool origins = true) {
    guided::Observation o;
    if (r.branches) {
        // (a compare of a register: where the word it holds was read last, if it was -- a notification's code in the structure its message points at)
        std::map<std::pair<std::uint64_t, std::uint64_t>, std::uint64_t> read_at;
        for (const emulate::native_trace::MemRead& m : r.observed.mem_reads)
            if (m.value && *m.value > 1) read_at.insert_or_assign({m.size, *m.value}, m.addr);
        for (const emulate::native_trace::BranchEntry& b : *r.branches) {
            guided::Branch branch;
            branch.address = b.address;
            branch.taken = b.taken;
            if (b.compare) {
                guided::Compare c;
                c.op = w16_compare_op(b.compare->op);
                c.size = static_cast<unsigned>(b.compare->size);
                c.a = b.compare->a;
                c.b = b.compare->b;
                c.a_at = b.compare->at_a;
                if (!c.a_at && origins)
                    if (const auto read = read_at.find({b.compare->size, b.compare->a}); read != read_at.end()) c.a_at = read->second;
                c.b_at = b.compare->at_b;
                branch.compare = c;
            }
            o.branches.push_back(std::move(branch));
        }
    }
    o.reach.insert(r.observed.path.begin(), r.observed.path.end());
    for (const auto& [call, answer] : r.answered) o.answered.emplace_back(call, answer);
    o.args_at = static_cast<std::uint64_t>(w16::kStackBase) + w16::kFarReturn - 2 * v.args.size();
    o.stack_low = w16::kStackBase + (r.layout.data_base == w16::kStackBase ? w16::kSharedStackLow : 0);
    o.stack_high = static_cast<std::uint64_t>(w16::kStackBase) + 0x10000;
    return o;
}

concolic::PathEntry w16_path_entry(const emulate::native_shadow::PathEntry& e) {
    concolic::PathEntry p;
    p.site = w16_signed(e.site);
    p.taken = e.taken;
    p.cond = e.condition;
    switch (e.kind) {
    case emulate::native_shadow::PathKind::Jump: p.kind = concolic::Kind::Jump; break;
    case emulate::native_shadow::PathKind::Inner: p.kind = concolic::Kind::Inner; break;
    case emulate::native_shadow::PathKind::Pin: p.kind = concolic::Kind::Pin; break;
    }
    return p;
}

// The module's data segment's base (the NE header's autodata segment), when it has one.
std::optional<std::uint32_t> w16_data_base(const stdfs::path& module) {
    const formats::ne::Module ne = formats::ne::Module::open_file(module);
    const unsigned auto_seg = ne.header().autodata_segment;
    if (auto_seg == 0) return std::nullopt;
    return w16::segment_base(auto_seg);
}

// Input `v` with the named inputs (the shadow's variables) set to `values`: an argument word, what an unmodelled call returns, bytes of the data segment
// or of the scratch segment.
std::optional<Vector16> w16_derive(const Vector16& v, const concolic::Values& values, const concolic::Vars& names, std::optional<std::uint32_t> ds) {
    Vector16 out = v;
    std::map<std::uint64_t, std::uint8_t> mem;   // by linear address, sorted: the runs below are made of neighbours
    for (const w16::MemoryInit& m : v.mem) {
        std::uint64_t at = 0;
        if (const auto* linear = std::get_if<std::uint32_t>(&m.where)) {
            at = *linear;
        } else {
            if (!ds) continue;
            at = static_cast<std::uint64_t>(*ds) + std::get<w16::DataOffset>(m.where).offset;
        }
        for (std::size_t k = 0; k < m.data.size(); ++k) mem[at + k] = m.data[k];
    }
    bool changed = false;
    for (const auto& [name, value] : values) {
        const auto known = names.find(name);
        if (known == names.end()) continue;
        const concolic::InputVar& var = known->second;
        using Place = concolic::InputVar::Place;
        if (var.place == Place::Arg && var.where >= 0 && static_cast<std::size_t>(var.where) < out.args.size()) {
            std::int64_t& word = out.args[static_cast<std::size_t>(var.where)];
            changed |= word != static_cast<std::int64_t>(value & 0xFFFF);
            word = static_cast<std::int64_t>(value & 0xFFFF);
        } else if (var.place == Place::Ret) {
            changed |= static_cast<std::uint64_t>(v.stub_ret.value_or(0)) != value;
            out.stub_ret = static_cast<std::int64_t>(value & 0xFFFFFFFF);
        } else if (var.place == Place::Mem) {
            const std::uint64_t at = static_cast<std::uint64_t>(var.where);
            const auto have = mem.find(at);
            const std::uint64_t then = have != mem.end() ? have->second : static_cast<std::uint64_t>(var.value);
            changed |= then != (value & 0xFF);
            mem[at] = static_cast<std::uint8_t>(value & 0xFF);
        }
    }
    if (!changed) return std::nullopt;
    out.mem.clear();
    for (auto it = mem.begin(); it != mem.end();) {
        const std::uint64_t at = it->first;
        Bytes run;
        std::uint64_t next = at;
        for (; it != mem.end() && it->first == next; ++it, ++next) run.push_back(it->second);
        if (ds && *ds <= at && at < static_cast<std::uint64_t>(*ds) + 0x10000)
            out.mem.push_back({w16::DataOffset{static_cast<std::uint32_t>(at - *ds)}, std::move(run)});
        else if (w16::kScratchBase <= at && at < static_cast<std::uint64_t>(w16::kScratchBase) + 0x10000)
            out.mem.push_back({static_cast<std::uint32_t>(at), std::move(run)});
    }
    return out;
}

// The words a frame helper's C is entered with: a far pointer into the stack segment to each place, the last parameter deepest (its callers push them so).
std::vector<std::int64_t> w16_frame_arguments(const Frame16& frame) {
    std::vector<std::int64_t> words;
    for (auto it = frame.rbegin(); it != frame.rend(); ++it) {
        words.push_back(w16::kStackSelector);
        words.push_back((kWin16CallerBp - it->first) & 0xFFFF);
    }
    return words;
}

// "name(a,b)" or "name" as lane_common writes a recorded call.
std::string w16_hex(ByteView bytes) {
    std::string s;
    for (std::uint8_t b : bytes) s += std::format("{:02x}", b);
    return s;
}

}  // namespace

// ---- inputs -----------------------------------------------------------------------------------------------------------------------

std::vector<std::uint16_t> Vector16::words() const {
    std::vector<std::uint16_t> out;
    for (std::int64_t a : args) out.push_back(static_cast<std::uint16_t>(a));
    return out;
}

std::vector<Vector16> win16_vectors() {
    const std::size_t n = kW16ArgWords;
    const std::uint64_t sel = kW16Safe;
    std::vector<Vector16> out = {
        w16_input(std::vector<std::uint64_t>(n, 0)),
        w16_input(std::vector<std::uint64_t>(n, 0x0400)),
        w16_input(std::vector<std::uint64_t>(n, 0x0080)),
        w16_input(lane_common::counting(n)),
        w16_input(lane_common::counting(n, 0x100, 0x100)),
        w16_input(lane_common::descending(n, 0xFFFF)),
        w16_input(lane_common::alternating(n, lane_common::Pattern(std::function<std::uint64_t(std::size_t)>([](std::size_t i) { return 0x20 * (i + 1); })),
                                           lane_common::Pattern(sel))),   // offset, selector, ...
        w16_input(lane_common::alternating(n, lane_common::Pattern(sel),
                                           lane_common::Pattern(std::function<std::uint64_t(std::size_t)>([](std::size_t i) { return 0x20 * (i + 1); })))),   // selector, offset, ...
        w16_input(std::vector<std::uint64_t>(n, sel)),
        w16_input({1, 0x40, sel, 2, 0x80, sel, 3, 0x100}),
    };
    // Four more, every word a different one spread over the segment: with the same word in each argument, or small ones pointing at the quiet start of the
    // data segment, a function reading the wrong argument or the wrong field read what it should have.
    W16Rng rng(0x16);
    for (int k = 0; k < 4; ++k) {
        std::vector<std::uint64_t> words;
        for (std::size_t i = 0; i < n; ++i) words.push_back((0x0100 + rng.below(0x7F00 - 0x0100)) & ~std::uint64_t{1});
        if (k % 2 != 0)   // (and as far pointers: offset, selector)
            for (std::size_t i = 0; i < n; ++i)
                if (i % 2 != 0) words[i] = sel;
        out.push_back(w16_input(words));
    }
    return out;
}

namespace {

// The numbers a function tests something for, in the order of its code, and what ByteTests16 says of its bytes. `over_tables`: read on behind what is no code, the
// table of a switch among it.
struct Tested16 {
    std::vector<std::uint32_t> numbers;
    ByteTests16 bytes;
};
Tested16 w16_tested(const formats::ne::Module& module, std::uint32_t segment, CodeSpan span, bool over_tables = false) {
    const std::vector<formats::ne::Segment> segments = module.segments();
    if (segment == 0 || segment > segments.size()) throw FormatError("win16 lane", 0, std::format("the module has no segment {}", segment));
    const formats::ne::Segment& s = segments[segment - 1];
    const ByteView file = module.data();
    if (s.file_offset >= file.size()) return {};
    const ByteView code = file.subspan(s.file_offset, std::min<std::uint64_t>(s.length, file.size() - s.file_offset));
    if (span.start >= code.size()) return {};
    const ByteView body = code.subspan(span.start, std::min<std::size_t>(span.end > span.start ? span.end - span.start : 0, code.size() - span.start));
    // (a switch written as a chain of subtractions -- `dec ax / dec ax / sub ax, 4 / sub ax, 9 / sub ax, 72h`, each case's `je` after its step: a window
    // procedure's messages 1, 2, 6, 0Fh, 81h -- tests the running total, not each step's number: the totals are the cases)
    Tested16 tested;
    std::vector<std::uint32_t>& seen = tested.numbers;
    auto note = [&](std::uint32_t c) {
        if (c != 0 && c != 0xFFFF && std::find(seen.begin(), seen.end(), c) == seen.end()) seen.push_back(c);
    };
    // (a byte is compared as itself, or in AX: made a word without a sign, or with one)
    const auto byte_of = [&](unsigned reg, std::size_t size, std::uint32_t c) {
        const std::uint8_t byte = static_cast<std::uint8_t>(c);
        const bool one = size == 1 ? byte >= 0x80 : reg == X86_REG_AX && ((c >= 0x80 && c <= 0xFF) || (c >= 0xFF80 && c < 0xFFFF));
        if (one && std::ranges::find(tested.bytes.high, byte) == tested.bytes.high.end()) tested.bytes.high.push_back(byte);
    };
    std::map<unsigned, std::uint32_t> total;   // by register: lookup only
    platforms::DecoderSet decoders;
    std::size_t read = 0;   // (the bytes decoded)
    const auto look_at = [&](const cs_insn& ins) {
        read = static_cast<std::size_t>(ins.address) - span.start + ins.size;
        const std::string mnemonic = ins.mnemonic;
        const cs_x86& x = ins.detail->x86;
        const bool reg_first = x.op_count > 0 && x.operands[0].type == X86_OP_REG;
        const unsigned reg = reg_first ? static_cast<unsigned>(x.operands[0].reg) : 0;
        const bool counts = mnemonic == "dec" || mnemonic == "inc" || mnemonic == "sub" || mnemonic == "add";
        if (reg_first && counts && (mnemonic == "dec" || mnemonic == "inc" || (x.op_count > 1 && x.operands[1].type == X86_OP_IMM))) {
            std::int64_t step = (mnemonic == "dec" || mnemonic == "inc") ? 1 : x.operands[1].imm;
            step = (mnemonic == "dec" || mnemonic == "sub") ? step : -step;
            std::uint32_t& sum = total[reg];
            sum = static_cast<std::uint32_t>(static_cast<std::int64_t>(sum) + step) & 0xFFFF;
            note(sum);
            if (reg == X86_REG_AL || (reg == X86_REG_AX && sum <= 0xFF)) byte_of(reg, x.operands[0].size, sum);
            return true;
        }
        if (reg_first && mnemonic != "cmp" && mnemonic != "test" && mnemonic != "or") total.erase(reg);   // (the register set anew: a chain ends)
        if (mnemonic != "cmp" && mnemonic != "test" && mnemonic != "and") return true;
        if (mnemonic == "cmp" && x.op_count > 1) {
            if (x.operands[1].type == X86_OP_IMM) byte_of(reg, x.operands[0].size, static_cast<std::uint32_t>(x.operands[1].imm) & 0xFFFF);
            else if (x.operands[0].size == 1) tested.bytes.pairs = true;
        }
        for (int i = 0; i < x.op_count; ++i)
            if (x.operands[i].type == X86_OP_IMM) note(static_cast<std::uint32_t>(x.operands[i].imm) & 0xFFFF);
        return true;
    };
    for (std::size_t from = 0; from < body.size(); from = std::max(read, from + 1)) {
        read = from;
        total.clear();
        decoders.get(platforms::Arch::X86, 16, true).each(body.subspan(from), span.start + from, 0, look_at);
        if (!over_tables) break;
    }
    return tested;
}

}  // namespace

ByteTests16 win16_byte_tests(const formats::ne::Module& module, std::uint32_t segment, CodeSpan span) {
    return w16_tested(module, segment, span, true).bytes;
}

std::vector<Vector16> win16_directed(const formats::ne::Module& module, std::uint32_t segment, CodeSpan span, std::size_t most) {
    const std::vector<std::uint32_t> seen = w16_tested(module, segment, span).numbers;
    std::vector<Vector16> out;
    const std::uint64_t sel = kW16Safe;
    const std::size_t take = std::max<std::size_t>(most / 2, 24);
    for (std::size_t i = 0; i < seen.size() && i < take; ++i) {
        const std::uint64_t c = seen[i];
        out.push_back(w16_input(std::vector<std::uint64_t>(kW16ArgWords, c)));
        out.push_back(w16_input(lane_common::alternating(kW16ArgWords, lane_common::Pattern(c), lane_common::Pattern(sel))));
    }
    return out;
}

std::optional<Frame16> win16_frame_slots(std::string_view text, std::string_view name) {
    // The head of the function: everything before its body.
    const std::string_view head = text.substr(0, text.find('{'));
    // `name(frame_XX,frame_YY)` -- the parameters, each a place in the caller's frame.
    std::size_t at = std::string_view::npos;
    for (std::size_t from = head.find(name); from != std::string_view::npos; from = head.find(name, from + 1)) {
        const bool word_start = from == 0 || !(std::isalnum(static_cast<unsigned char>(head[from - 1])) || head[from - 1] == '_');
        if (word_start && from + name.size() < head.size() && head[from + name.size()] == '(') {
            at = from + name.size() + 1;
            break;
        }
    }
    if (at == std::string_view::npos) return std::nullopt;
    const std::size_t close = head.find(')', at);
    if (close == std::string_view::npos) return std::nullopt;
    const std::string_view params = head.substr(at, close - at);
    if (params.empty()) return std::nullopt;
    // `type __far *frame_XX;` -- what each is a pointer to.
    static const Regex typed(R"((\w+) __far \*frame_([0-9a-f]+);)");
    std::map<std::uint32_t, std::string> types;
    typed.for_each_match(head, [&](const RegexMatch& m) {
        if (const auto less = text::parse_int<std::uint32_t>(m.group(2), 16)) types[*less] = std::string(m.group(1));
        return true;
    });
    Frame16 out;
    for (std::string_view p : text::split(params, ',')) {
        if (!p.starts_with("frame_") && !p.empty()) return std::nullopt;
        if (p.empty()) continue;   // (a trailing comma)
        const auto less = text::parse_int<std::uint32_t>(p.substr(6), 16);
        if (!less) return std::nullopt;
        const auto ty = types.find(*less);
        if (ty == types.end()) return std::nullopt;
        const std::optional<std::size_t> bytes = translate::backends::c::scalar_size(ty->second);
        out.emplace_back(*less, static_cast<std::uint32_t>(bytes.value_or(2)));
    }
    return out;
}

// ---- the jumps of a code segment ---------------------------------------------------------------------------------------------------

JumpTable::JumpTable(Bytes segment_code, std::uint32_t segment) : code_(std::move(segment_code)), segment_(segment) {}

std::optional<JumpTable::Table> JumpTable::table_of(CodeSpan span, const platforms::Insn& jump, std::uint32_t site, std::optional<std::uint32_t> last, bool by_bytes) const {
    static const Regex through(R"(^word ptr cs:\[(bx|si|di) ([+-]) (0x)?([0-9a-f]+)\]$)");
    const auto m = jump.mnemonic == "jmp" ? through.search(jump.op_str) : std::nullopt;
    if (!m) return std::nullopt;
    Table table;
    table.site = site;
    table.at = text::parse_int<std::uint32_t>(m->group(4), m->has(3) ? 16 : 10).value_or(0);
    if (m->group(2) == "-") table.at = (0x10000 - table.at) & 0xFFFF;   // (from 8000h on: DSKMAINT's 4:C164 `cs:[bx - 3E97h]`, of whose 1797 instructions 470 were counted)
    // (it ends where a place it leads to begins, at a word that is no place in the function, and with the last number the function lets through)
    const std::size_t most = last && !by_bytes ? *last + std::size_t{1} : code_.size();
    std::uint32_t stop = static_cast<std::uint32_t>(std::min<std::size_t>(span.end, code_.size()));
    for (std::uint32_t at = table.at; at + 2 <= stop && table.cases.size() < most; at += 2) {
        const std::uint32_t to = code_[at] | code_[at + 1] << 8;
        if (to < span.start || to >= span.end || to >= code_.size() || (to >= table.at && to < at + 2)) break;
        table.cases.push_back(to);
        if (to > table.at) stop = std::min(stop, to);
    }
    if (table.cases.empty()) return std::nullopt;
    table.numbers = last ? *last + 1 : static_cast<std::uint32_t>(table.cases.size());
    return table;
}

std::vector<JumpTable::Table> JumpTable::tables(CodeSpan span) {
    std::vector<Table> out;
    walk(span, {}, [](const platforms::Insn&, std::uint32_t) {}, &out);
    std::ranges::sort(out, {}, &Table::site);
    return out;
}

void JumpTable::walk(CodeSpan span, const std::set<std::uint64_t>& ran, const std::function<void(const platforms::Insn&, std::uint32_t)>& each, std::vector<Table>* found) {
    const std::uint64_t base = w16::segment_base(segment_);
    std::set<std::uint32_t> seen;
    std::vector<std::uint32_t> open{span.start};
    for (const std::uint64_t a : ran)   // (what a jump of another kind led to is known from the runs)
        if (a >= base + span.start && a < base + span.end) open.push_back(static_cast<std::uint32_t>(a - base));
    while (!open.empty()) {
        std::uint32_t off = open.back();
        open.pop_back();
        std::optional<std::uint32_t> last;   // (the number compared with last on the way here)
        bool by_bytes = false;               // (a byte of the segment was read since: a table of bytes says which word of the next is meant)
        while (off >= span.start && off < span.end && off < code_.size() && seen.insert(off).second) {
            const ByteView window = ByteView(code_).subspan(off, std::min<std::size_t>(16, code_.size() - off));
            const std::vector<platforms::Insn> decoded = decoders_.get(platforms::Arch::X86, 16).disasm(window, off, 1);
            if (decoded.empty()) break;
            const platforms::Insn& ins = decoded.front();
            each(ins, off);
            const std::string& m = ins.mnemonic;
            if (m == "cmp") {
                const std::size_t comma = ins.op_str.rfind(", ");
                const std::string_view number = comma == std::string::npos ? std::string_view() : std::string_view(ins.op_str).substr(comma + 2);
                const bool hex = number.starts_with("0x");
                last = number.empty() ? std::nullopt : text::parse_int<std::uint32_t>(hex ? number.substr(2) : number, hex ? 16 : 10);
                if (last && *last > 0x3FF) last.reset();
                by_bytes = false;
            } else if (m == "mov" && ins.op_str.find("byte ptr cs:[") != std::string::npos) {
                by_bytes = true;
            }
            if (m.starts_with("ret") || m == "iret" || m == "ljmp") break;
            if (const std::optional<Table> table = table_of(span, ins, off, last, by_bytes)) {
                open.insert(open.end(), table->cases.begin(), table->cases.end());
                if (found != nullptr) found->push_back(*table);
            }
            if (m.starts_with('j') || m.starts_with("loop")) {
                // (a place below 10 is written in decimal, `jmp 8`)
                const auto target = !ins.op_str.empty() && ins.op_str[0] >= '0' && ins.op_str[0] <= '9' ? text::parse_int<std::uint32_t>(ins.op_str, 16) : std::nullopt;
                if (target) open.push_back(*target);
                if (m == "jmp") break;
            }
            off += ins.size;
        }
    }
}

JumpTable::Reach JumpTable::reach(CodeSpan span, const std::set<std::uint64_t>& ran) {
    const std::uint64_t base = w16::segment_base(segment_);
    Reach out;
    walk(span, ran, [&](const platforms::Insn& ins, std::uint32_t off) {
        const bool went = ran.contains(base + off);
        ++out.instructions;
        out.ran += went;
        if (ins.mnemonic == "call" || ins.mnemonic == "lcall") {
            ++out.calls;
            if (!went) out.calls_not_run.push_back(off);
            else if (!ins.op_str.empty() && !(ins.op_str[0] >= '0' && ins.op_str[0] <= '9')) out.pointer_calls_run.push_back(off);
        }
    });
    std::ranges::sort(out.calls_not_run);
    return out;
}

JumpTable::Outputs JumpTable::outputs(CodeSpan span, const std::set<std::uint64_t>& ran) {
    using Output = w16::Setup::Output;
    struct Local {
        bool taken = false, set = false, pointer = false, selector = false;
        bool walked = false;      // read by an index: an array, however little of it is read at once
        std::uint32_t read = 0;   // bytes, the most at once
        std::uint32_t read_from = 0xFFFFFFFF, taken_from = 0xFFFFFFFF;   // the first instruction that does
    };
    static const Regex place(R"(\[bp (\+ [sd]i )?- (0x)?([0-9a-f]+)\])");
    std::map<std::uint32_t, Local> locals;   // by how far below BP
    walk(span, ran, [&](const platforms::Insn& ins, std::uint32_t off) {
        const auto at = place.search(ins.op_str);
        if (!at) return;
        const std::uint32_t below = text::parse_int<std::uint32_t>(at->group(3), at->has(2) ? 16 : 10).value_or(0);
        if (below == 0) return;
        Local& local = locals[below];
        const std::string& m = ins.mnemonic;
        const std::size_t comma = ins.op_str.find(',');
        const bool first = comma == std::string::npos || at->start() < comma;
        if (m == "lea") {
            if (ins.op_str.starts_with("sp")) local.set = true;   // (what the function saved)
            else local.taken = true, local.taken_from = std::min(local.taken_from, off);
        } else if (m == "les" || m == "lds") {
            local.pointer = true;
            local.read = 4;
        } else if (m == "mov" && !first && ins.op_str.starts_with("es")) {
            local.selector = true;
            local.read = std::max(local.read, 2u);
        } else if ((m == "mov" && (first || ins.op_str.starts_with("ds"))) || m == "pop") {
            local.set = !at->has(1) || local.set;   // (an element of an array, set by its index, is not all of it)
        } else {
            local.read = std::max(local.read, ins.op_str.find("dword ptr") != std::string::npos ? 4u : ins.op_str.find("byte ptr") != std::string::npos ? 1u : 2u);
            local.walked |= at->has(1);
        }
        if (local.read != 0 && m != "lea") local.read_from = std::min(local.read_from, off);
    });
    Outputs out;
    for (const auto& [below, local] : locals) {
        if (!local.taken) continue;
        std::uint32_t last = below - std::min(below, local.read);   // how far below BP what is read ends
        std::optional<std::uint32_t> stop;
        for (auto it = std::make_reverse_iterator(locals.find(below)); it != locals.rend() && !stop; ++it) {
            // (one read before its own address is taken was filled with what lies before it: the texts of NETDI's 13:1012, eight in one frame)
            if (it->second.set || (it->second.taken && it->second.taken_from <= it->second.read_from)) stop = it->first;
            else if (it->second.read != 0) last = it->first - std::min(it->first, it->second.read);
        }
        if (stop) last = std::max(last, *stop);
        constexpr std::uint32_t kText = 4, kMost = 128;
        const std::uint32_t room = stop ? below - *stop : std::min(below, 2u);
        // (an array walked is filled whole: LZEXPAND's 11:05A8 has eight bytes of a file read there and compares each with its mark's)
        constexpr std::uint32_t kWalked = 16, kUnbounded = 8;
        const std::uint32_t array = !local.walked ? 0 : std::min(kWalked, stop ? below - *stop : std::min(below, kUnbounded));
        const bool text = array == 0 && below - last <= 1 && room >= kText;   // (none of it read, or its first byte alone)
        const std::uint32_t bytes = std::max(array, std::min(kMost, text ? kText : last == below ? std::min(2u, room) : below - last));
        std::vector<Output> words((bytes + 1) / 2, text ? Output::Letters : Output::Number);
        if (bytes % 2 == 1) words.back() = Output::Byte;   // (what is beside it may be another local, in a build)
        for (std::size_t w = 0; w < words.size() && !text; ++w) {
            const auto here = locals.find(below - 2 * static_cast<std::uint32_t>(w));
            if (here == locals.end()) continue;
            if (here->second.pointer && w + 1 < words.size()) words[w] = Output::Offset, words[w + 1] = Output::Selector;
            if (here->second.selector) {
                words[w] = Output::Selector;
                if (w > 0) words[w - 1] = Output::Offset;
            }
        }
        out.emplace(below, std::move(words));
    }
    return out;
}

concolic::Trail JumpTable::trail(CodeSpan span, std::span<const std::uint64_t> path) {
    const std::uint64_t base = w16::segment_base(segment_);
    const std::uint64_t lo = base + span.start, hi = base + span.end;
    concolic::Trail out;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        const std::uint64_t a = path[i];
        if (a < lo || a >= hi) continue;
        const std::uint32_t off = static_cast<std::uint32_t>(a - base);
        auto known = known_.find(off);
        if (known == known_.end()) {
            std::optional<Jump> jump;
            if (off < code_.size()) {
                const ByteView window = ByteView(code_).subspan(off, std::min<std::size_t>(8, code_.size() - off));
                const std::vector<platforms::Insn> decoded = decoders_.get(platforms::Arch::X86, 16).disasm(window, off, 1);
                if (!decoded.empty()) {
                    const platforms::Insn& ins = decoded.front();
                    const bool conditional = (ins.mnemonic.starts_with('j') && ins.mnemonic != "jmp") || ins.mnemonic.starts_with("loop");
                    if (conditional && !ins.op_str.empty() && ins.op_str[0] >= '0' && ins.op_str[0] <= '9') {
                        if (const auto target = text::parse_int<std::uint32_t>(ins.op_str, 16)) jump = Jump{*target, off + ins.size};
                    }
                }
            }
            known = known_.emplace(off, jump).first;
        }
        const std::optional<Jump>& j = known->second;
        const std::uint64_t then = path[i + 1] - base;
        if (j && j->target != j->next && (then == j->target || then == j->next)) out.push_back({w16_signed(a), then == j->target});
    }
    return out;
}

// ---- what a run is asked, and what it did -------------------------------------------------------------------------------------------

w16::ProbeOptions win16_judge_base() {
    w16::ProbeOptions o;
    o.ports = true;
    return o;
}

w16::ProbeOptions win16_run_options(const w16::ProbeOptions& base, const Win16Target& target, const Vector16& v, const Win16Side& side) {
    w16::ProbeOptions o = base;
    o.function = w16::CodePoint{target.segment, target.offset};
    o.args = v.words();
    o.near_entry = target.near_entry;
    o.data_image = !side.data_image.empty() ? side.data_image : base.data_image;
    o.stub_ret = v.stub_ret ? std::optional<std::uint32_t>(static_cast<std::uint32_t>(*v.stub_ret)) : std::nullopt;
    o.mem_init = v.mem;
    o.vary = v.vary;
    o.registers = v.registers;
    o.answers = v.answers;
    if (v.context) o.context = v.context.get();
    if (side.steps) o.insn_cap = *side.steps;
    if (side.stack != Win16Side::Stack::Usual) {
        constexpr std::uint16_t kLower = 0x40;
        constexpr std::uint32_t kReturn = 4;   // (a far return, below the arguments)
        o.stack_top = w16::kStackTop - kLower;
        if (side.stack == Win16Side::Stack::LowerJunk) {
            const auto junk = [&o](std::uint32_t from, std::uint32_t to) {
                Bytes left(to - from);
                for (std::uint32_t i = 0; i < left.size(); ++i) left[i] = static_cast<std::uint8_t>(0xA5 ^ ((from + i) * 7));
                o.mem_init.insert(o.mem_init.begin(), {w16::kStackBase + from, std::move(left)});   // (what the input puts there stays)
            };
            const std::uint32_t low = o.data_end ? std::max(w16::kSharedStackLow, o.data_end->segment_end) : w16::kSharedStackLow;
            junk(low, o.stack_top - 2 * static_cast<std::uint32_t>(o.args.size()) - kReturn);
            junk(o.stack_top, w16::kStackTop);   // (above the arguments too: an address the input made up is below SP in the usual place, above it here)
        }
    }
    if (side.frame) {   // (a caller-frame helper: see kWin16CallerBp)
        o.bp = kWin16CallerBp;
        for (const auto& [less, size] : *side.frame)
            o.mem_init.push_back({static_cast<std::uint32_t>(w16::kStackBase + ((kWin16CallerBp - less) & 0xFFFF)), Bytes(size, kWin16FrameFill)});
    }
    return o;
}

std::string win16_call_text(const emulate::ImportHit& hit, std::span<const std::int64_t> inputs, const w16::EntryRegisters& entry,
                            const std::map<std::uint16_t, std::string>& segs, const PointerName& pointer) {
    const std::string name = hit.api.empty() ? "?" : hit.api;
    if (!hit.arg_bytes) return lane_common::call(name);
    const std::size_t count = std::min<std::size_t>(hit.args_stack.size(), static_cast<std::size_t>(*hit.arg_bytes) / 2);
    std::vector<std::string> out;
    for (std::size_t i = 0; i < count; ++i) {
        const std::int64_t w = hit.args_stack[i];
        const std::optional<std::int64_t> next = i + 1 < count ? std::optional<std::int64_t>(hit.args_stack[i + 1]) : std::nullopt;
        const Bytes* pointed = nullptr;
        for (const auto& [place, bytes] : hit.pointed)
            if (place == i) pointed = &bytes;
        const auto in_segs = [&](std::int64_t selector) { return segs.find(static_cast<std::uint16_t>(selector & ~std::int64_t{3})); };
        // (where the next two words name a function too, they are the pointer, and this word before its offset only looks like one)
        const bool later = pointer && i + 2 < count && pointer(hit.args_stack[i + 1], hit.args_stack[i + 2]).has_value();
        if (const std::optional<std::string> named = pointer && next && !later ? pointer(w, *next) : std::nullopt) {
            out.push_back("&" + *named);
        } else if (w == entry.ds) {
            out.push_back("DS");
        } else if (!segs.empty() && in_segs(w) != segs.end()) {
            out.push_back(in_segs(w)->second);
        } else if (!segs.empty() && next && in_segs(*next) != segs.end() && pointed != nullptr) {
            out.push_back("&" + w16_hex(*pointed));   // (a far pointer into a code segment: what is there)
        } else if (w == entry.ss) {
            out.push_back("SS");
        } else if ((next && *next == entry.ss) || (next && *next == entry.ds && 0xE000 <= w && w < 0xFFF0) ||
                   (!next && static_cast<std::size_t>(*hit.arg_bytes) / 2 > count && 0xE000 <= w && w < 0xFFF0)) {
            // (or the last word kept of more: the one after it, SS, was not -- SETUPX.13's thirteenth, in SUWIN's 6:68C4)
            // offset part of a far pointer into the stack: SS's, or DS's where a program's stack is in its data segment (SS = DS, as Windows runs an
            // application: CALENDAR's DlgFnOpen passes a local's address with DS, FED7 in the original and FECD in its C, whose frame is its own)
            out.push_back("stack");
        } else {
            lane_common::ArgumentContext context;
            context.inputs.assign(inputs.begin(), inputs.end());
            context.above = 0xFF;
            out.push_back(lane_common::argument(w, context));
        }
    }
    return lane_common::call(name, out);
}

Win16Print win16_fingerprint(w16::Runner& runner, const w16::ProbeOptions& base, const Win16Target& target, const Vector16& v, const Win16Side& side,
                             const emulate::Run* ran, std::shared_ptr<const w16::Trace16>* record) {
    emulate::Run r;
    if (ran != nullptr) {
        r = *ran;
    } else {
        try {
            r = runner.recorded(target.module, win16_run_options(base, target, v, side));
        } catch (const NotFoundError&) {
            throw;   // a module that is missing is not an observation
        } catch (const Error& e) {   // isolation boundary: a run that cannot be made is a run that was not an observation
            Win16Print bad;
            bad.fp.err = std::string(e.kind());
            return bad;
        }
    }
    const auto trace_ptr = std::any_cast<std::shared_ptr<const w16::Trace16>>(&r.raw);
    if (trace_ptr == nullptr || !*trace_ptr) throw InternalError("a 16-bit run without its record");
    const w16::Trace16& t = **trace_ptr;
    if (record != nullptr) *record = *trace_ptr;
    const std::string ex = r.ended();
    const std::optional<std::uint32_t> ds = t.layout.data_base;
    std::map<std::uint64_t, std::pair<std::string, std::int64_t>> frame_places;   // a frame helper's places in the stack: byte -> its own
    if (side.frame)
        for (const auto& [less, size] : *side.frame)
            for (std::uint32_t i = 0; i < size; ++i)
                frame_places[w16::kStackBase + ((kWin16CallerBp - less + i) & 0xFFFF)] = {"F", -static_cast<std::int64_t>(less) + i};
    lane_common::ChangedOptions where;
    where.most = 8;   // (a double)
    where.everything = false;   // a byte left holding what it held on entry is not an effect (one compiler clears a flag with a word write, another with a byte write)
    where.place = [&](std::uint64_t a) -> lane_common::Where {
        if (!frame_places.empty()) {
            bool any = false;
            for (std::uint32_t i = 0; i < where.most; ++i) any |= frame_places.contains(a + i);
            if (any)
                return lane_common::ByteNamer([&frame_places, a](std::size_t i) -> std::optional<lane_common::Place> {
                    const auto it = frame_places.find(a + i);
                    if (it == frame_places.end()) return std::nullopt;
                    return lane_common::Place(lane_common::TaggedPlace{it->second.first, it->second.second});
                });
        }
        if (ds && *ds <= a && a < static_cast<std::uint64_t>(*ds) + 0x10000) {
            const std::uint64_t offset = a - *ds;
            if (base.data_place == w16::DataPlace::Stack && offset >= std::max(w16::kSharedStackLow, base.data_end ? base.data_end->segment_end : 0)) return lane_common::Skip{};   // (its stack)
            return lane_common::Place(lane_common::TaggedPlace{"D", static_cast<std::int64_t>(offset)});
        }
        if (w16::kHeapBase <= a && a < static_cast<std::uint64_t>(w16::kHeapBase) + 64 * w16::kHeapStride)
            return lane_common::Place(lane_common::TaggedPlace{"H", static_cast<std::int64_t>(a - w16::kHeapBase)});
        return lane_common::Skip{};   // the stack, or somewhere wild
    };
    lane_common::State left;
    if (!r.capped) left = lane_common::changed(r, where);
    const std::optional<std::string> writes = r.capped ? std::nullopt : std::optional(lane_common::writes(left));
    const CodeSpan span = target.span.value_or(CodeSpan{target.offset, target.offset});
    const std::uint64_t code_base = t.code_base;
    std::set<std::int64_t> covered;
    for (std::uint64_t a : r.path)
        if (a >= code_base + span.start && a < code_base + span.end) covered.insert(w16_signed(a - code_base - span.start));

    lane_common::FingerprintParts parts;
    gate16::GateResult result;
    if (ex == "ret" && target.wide) {   // nullopt: the function returns nothing
        const auto reg = [&](const char* name) -> std::uint64_t {
            const auto* got = r.results.find(name);
            if (got == nullptr) return 0;
            const auto* n = std::get_if<std::uint64_t>(got);
            return n != nullptr ? *n : 0;
        };
        std::int64_t ret = static_cast<std::int64_t>(*target.wide ? reg("DX:AX") : reg("AX"));
        result = gate16::gate_result(t, *target.wide);
        // An exported function starts `push ds / pop ax`; one that sets no result returns with that still in AX, or with what AX held: a leftover, not a result.
        if (result.kind == gate16::ResultKind::DataSelector || result.kind == gate16::ResultKind::NoResult) ret = kWin16Leftover;
        parts.ret = ret;
    }
    parts.writes = writes;
    static const std::array<std::string, 3> kPreserved = {"SI", "DI", "DS"};
    parts.saved = r.kept(kPreserved);
    parts.cov.assign(covered.begin(), covered.end());
    // The run's effects outside itself, in the order it had them: each Windows call and each access to a device (`out(3fb,83)`, `in(3fd)`). What a function
    // did to the UART is what it is for: a rebuild writing another divisor, or reading the line status of another port, did something else.
    struct Effect {
        std::uint64_t step = 0;
        int order = 0;
        std::size_t index = 0;
        std::string text;
    };
    std::vector<Effect> effects;
    for (std::size_t k = 0; k < r.calls.size(); ++k) {
        const auto* hit = std::get_if<emulate::ImportHit>(&r.calls[k].detail);
        if (hit == nullptr) continue;
        effects.push_back({static_cast<std::uint64_t>(hit->n), 0, k, win16_call_text(*hit, v.args, t.entry_regs, side.segs)});
    }
    for (std::size_t k = 0; k < r.io.size(); ++k) {
        const emulate::IoAccess& io = r.io[k];
        const std::string text = io.kind == "..." ? "..." : io.kind == "in" ? std::format("in({:x})", io.port) : std::format("out({:x},{:x})", io.port, io.value);
        effects.push_back({io.step.value_or(0), 1, k, text});
    }
    std::sort(effects.begin(), effects.end(), [](const Effect& a, const Effect& b) {
        return std::tie(a.step, a.order, a.index, a.text) < std::tie(b.step, b.order, b.index, b.text);
    });
    std::vector<std::string> deps;
    for (Effect& e : effects) deps.push_back(std::move(e.text));
    Win16Print out;
    out.fp = lane_common::fingerprint(r, std::move(deps), std::move(parts));
    out.left = std::move(left);
    out.steps = static_cast<std::int64_t>(r.steps.value_or(0));
    out.result = result;
    if (target.span && side.jumps != nullptr) out.trail = side.jumps->trail(*target.span, r.path);
    return out;
}

// ---- the path explorer ------------------------------------------------------------------------------------------------------------------------

bool win16_concolic_ready(emulate::pcode::LifterSet* lifters) {
    return lifters != nullptr && lane_common::guided_on() && lane_common::concolic_on() && lifters->get(emulate::pcode::Mode::X86Real16) != nullptr;
}

std::vector<Vector16> win16_reach(w16::Runner& runner, const w16::ProbeOptions& base, const Win16Target& target, std::span<const Vector16> from,
                                  const JumpTable::Outputs& outputs, ReachKind kind) {
    const CodeSpan span = target.span.value_or(CodeSpan{target.offset, target.offset});
    std::optional<std::uint32_t> ds = w16_data_base(target.module);
    if (ds && base.data_place != w16::DataPlace::Window) ds = base.data_place == w16::DataPlace::Stack ? w16::kStackBase : w16::kApartBase;
    std::int64_t work = 0;
    // (an input whose calls fill the locals they are handed names how in the explorer's own form of it; what they left is then told word by word, for the
    // build's run is given the same and knows nothing of the original's locals)
    static const std::string kFilled = "filled";
    std::vector<guided::Input> first;
    std::set<guided::Input> filled;   // ... the same
    constexpr std::int64_t kReachSteps = 5000;   // (one that goes round and round says no more than one cut off early, and took the work of the others)
    std::map<guided::Input, std::vector<std::pair<std::string, std::uint32_t>>> handed;
    const guided::Run run = [&](const guided::Input& g) -> std::optional<guided::Observation> {
        // (of the work the inputs it starts from get a third at most: DEFRAG's sub_1_0784 went round a list of 30908 on each, and none aimed at a jump was run)
        if (work > (filled.contains(g) ? lane_common::kReachWork / 3 : lane_common::kReachWork)) return std::nullopt;
        const Vector16 v = w16_from_explorer(g, ds);
        w16::ProbeOptions o = win16_run_options(base, target, v, Win16Side{});
        o.branches = w16::OffsetRange{span.start, span.end};
        o.late_compares = kind == ReachKind::Wide;
        if (kind == ReachKind::Plain) o.byte_locals.clear();   // (with them a call leaves a byte where it left a word: NETDI's 36:1978 went another way)
        if (kind == ReachKind::Wide) o.insn_cap = std::min(o.insn_cap, kReachSteps);
        if (const auto fill = g.extra.find(kFilled); fill != g.extra.end()) {
            o.outputs = outputs;
            o.output_kind = static_cast<w16::Setup::OutputKind>(std::get<std::int64_t>(fill->second));
        }
        try {
            const w16::Trace16 trace = runner.probe(target.module, o);
            if (!o.outputs.empty()) handed[g] = trace.answered;
            work += static_cast<std::int64_t>(trace.observed.path.size());
            return w16_observed(trace, v, kind == ReachKind::Wide);
        } catch (const NotFoundError&) {
            throw;
        } catch (const Error&) {   // isolation boundary: a run that cannot be made is no observation
            return std::nullopt;
        }
    };
    std::vector<guided::Input> seeds;
    for (const Vector16& v : from) seeds.push_back(w16_to_explorer(v, ds));
    if (kind == ReachKind::Wide && !outputs.empty())
        for (const Vector16& v : from) {
            constexpr std::uint32_t kVariedToo = 6;   // (of the varied ones the first few: each is three runs)
            if (v.vary > kVariedToo) continue;
            for (const auto fill : {w16::Setup::OutputKind::Zeros, w16::Setup::OutputKind::Numbers, w16::Setup::OutputKind::Pointers}) {
                first.push_back(w16_to_explorer(v, ds));
                first.back().extra[kFilled] = static_cast<std::int64_t>(fill);
                filled.insert(first.back());
            }
        }
    guided::Options options;
    options.budget = lane_common::kReachBudget + static_cast<int>(first.size());
    options.first = first;
    options.origins = kind == ReachKind::Wide;
    options.keep = lane_common::kReachKept;
    options.seed = target.offset;
    options.machine = {guided::ByteOrder::Little, 2};
    options.answer_values = {0, 1, 0xFFFFFFFF, 2, 0x40, std::uint64_t{w16::kSafeSelector} << 16 | 0x400, std::uint64_t{w16::kOtherSelector} << 16 | 0x800, 0x400, w16::kSafeSelector};
    options.patience = 24;
    std::vector<Vector16> out;
    for (const guided::Input& g : guided::guided_inputs(run, seeds, options)) {
        out.push_back(w16_from_explorer(g, ds));
        out.back().guided = true;
        if (const auto told = handed.find(g); told != handed.end())
            for (const auto& [name, word] : told->second)
                if (name.find('>') != std::string::npos) out.back().answers[name] = word;
    }
    return out;
}

Vector16 win16_in_registers(Vector16 v, const decompile::describe::RegisterArguments& takes) {
    const auto word = [&](std::size_t back) { return v.args.size() < back ? 0u : static_cast<std::uint32_t>(v.args[v.args.size() - back] & 0xFFFF); };
    if (takes.ax != 0) v.answers["=AX"] = word(1);
    if (takes.dx != 0) v.answers["=DX"] = word(2);
    if (takes.bx != 0) v.answers["=BX"] = word(3);
    return v;
}

Win16Explored win16_explore(w16::Runner& runner, emulate::pcode::LifterSet* lifters, const w16::ProbeOptions& base, const Win16Target& target,
                            std::span<const Vector16> seeds_in, const std::map<std::size_t, concolic::Trail>& known) {
    Win16Explored out;
    const CodeSpan span = target.span.value_or(CodeSpan{target.offset, target.offset});
    std::optional<std::uint32_t> ds = w16_data_base(target.module);
    if (ds && base.data_place != w16::DataPlace::Window) ds = base.data_place == w16::DataPlace::Stack ? w16::kStackBase : w16::kApartBase;
    const Win16Side bare;
    // The original run on `v` with its branches logged, no shadow; nullopt when the run is not an observation. Every run is kept in `out.made`.
    auto traced = [&](const Vector16& v, emulate::native_shadow::Shadow* shadow) -> std::optional<w16::Trace16> {
        w16::ProbeOptions o = win16_run_options(base, target, v, bare);
        o.branches = w16::OffsetRange{span.start, span.end};
        o.shadow = shadow;
        try {
            return runner.probe(target.module, o);
        } catch (const NotFoundError&) {
            throw;
        } catch (const Error&) {   // isolation boundary: a run that cannot be made is no observation
            return std::nullopt;
        }
    };
    std::vector<Vector16> seeds(seeds_in.begin(), seeds_in.end());
    emulate::pcode::Lifter* lifter = win16_concolic_ready(lifters) ? lifters->get(emulate::pcode::Mode::X86Real16) : nullptr;

    // What the guessing explorer is given of a run.
    auto plain = [&](const guided::Input& g) -> std::optional<guided::Observation> {
        const Vector16 v = w16_from_explorer(g, ds);
        const std::optional<w16::Trace16> r = traced(v, nullptr);
        if (!r) return std::nullopt;
        out.made.emplace_back(v, w16::record(std::make_shared<const w16::Trace16>(*r)));
        return w16_observed(*r, v);
    };

    if (lifter == nullptr) {   // guessed: branch-guided inputs (verify/guided)
        std::vector<guided::Input> explorer_seeds;
        for (const Vector16& v : seeds) explorer_seeds.push_back(w16_to_explorer(v, ds));
        const guided::Run run = [&](const guided::Input& g) -> std::optional<guided::Observation> {
            const Vector16 v = w16_from_explorer(g, ds);
            const std::optional<w16::Trace16> r = traced(v, nullptr);
            if (!r) return std::nullopt;
            return w16_observed(*r, v);
        };
        for (const guided::Input& g : lane_common::guided(run, explorer_seeds, target.offset, {guided::ByteOrder::Little, 2})) out.inputs.push_back(w16_from_explorer(g, ds));
        return out;
    }

    const std::uint64_t base_address = w16::segment_base(target.segment);
    const std::uint64_t lo = base_address + span.start, hi = base_address + span.end;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> inputs;
    if (ds) inputs.emplace_back(*ds, static_cast<std::uint64_t>(*ds) + 0x10000);
    inputs.emplace_back(w16::kScratchBase, static_cast<std::uint64_t>(w16::kScratchBase) + 0x10000);
    std::vector<std::shared_ptr<const emulate::native_shadow::Run>> kept_runs;   // the conditions' nodes live in these until the exploration ends

    const std::function<std::optional<concolic::Observation>(Vector16&)> run = [&](Vector16& v) -> std::optional<concolic::Observation> {
        emulate::native_shadow::Shadow shadow(emulate::native_shadow::Setup::for_lifter(emulate::native_shadow::Kind::Real16, *lifter, inputs,
                                                                                         std::pair<std::uint64_t, std::uint64_t>(lo, hi)));
        const std::optional<w16::Trace16> r = traced(v, &shadow);
        if (!r) return std::nullopt;
        const auto shared = std::make_shared<const w16::Trace16>(*r);
        out.made.emplace_back(v, w16::record(shared));
        const std::shared_ptr<const emulate::native_shadow::Run> made = shadow.run();
        kept_runs.push_back(made);
        concolic::Observation ob;
        for (const emulate::native_shadow::Step& s : made->trail) ob.trail.push_back({w16_signed(s.site), s.taken});
        for (const emulate::native_shadow::PathEntry& e : made->path) ob.path.push_back(w16_path_entry(e));
        for (const auto& [var_name, var] : made->vars) {
            using Kind = emulate::native_shadow::VarKind;
            concolic::InputVar iv;
            iv.bits = var.bits;
            iv.value = static_cast<std::int64_t>(var.value);
            if (var.kind == Kind::Arg && std::holds_alternative<std::uint64_t>(var.where)) {
                iv.place = concolic::InputVar::Place::Arg;
                iv.where = static_cast<std::int64_t>(std::get<std::uint64_t>(var.where));
            } else if (var.kind == Kind::Mem && std::holds_alternative<std::uint64_t>(var.where)) {
                iv.place = concolic::InputVar::Place::Mem;
                iv.where = static_cast<std::int64_t>(std::get<std::uint64_t>(var.where));
            } else if (var.kind == Kind::Ret) {
                iv.place = concolic::InputVar::Place::Ret;
            } else {
                continue;
            }
            ob.vars[var_name] = iv;
        }
        ob.lost = made->lost;
        ob.cut = r->observed.truncated || r->ending == w16::Ending::Truncated;
        if (ob.cut) ob.lost.insert("truncated");
        return ob;
    };
    const std::function<std::optional<Vector16>(const Vector16&, const concolic::Values&, const concolic::Vars&)> derive =
        [&](const Vector16& v, const concolic::Values& values, const concolic::Vars& names) { return w16_derive(v, values, names, ds); };
    const auto got = std::make_shared<concolic::Exploration<Vector16>>(lane_common::explored<Vector16>(
        run, std::span<Vector16>(seeds), derive,
        [lo, hi](std::int64_t site) { return static_cast<std::int64_t>(lo) <= site && site < static_cast<std::int64_t>(hi); }, known));
    out.inputs = got->kept;
    std::map<std::int64_t, int> ways;
    for (const concolic::Step& e : got->edges) ways[e.site] |= 1 << (e.taken ? 1 : 0);
    const bool one_way = std::any_of(ways.begin(), ways.end(), [](const auto& w) { return w.second != 3; });
    if (!got->complete && one_way && lane_common::kGuidedRest > 0 && !out.made.empty()) {
        // (a condition over what the shadow does not follow is no question for the solver, and guessing still reaches some of them)
        std::vector<guided::Seen> seen;
        for (const auto& [v, record] : out.made) {
            const auto trace = std::any_cast<std::shared_ptr<const w16::Trace16>>(&record.raw);
            if (trace != nullptr && *trace) seen.push_back({w16_to_explorer(v, ds), w16_observed(**trace, v)});
        }
        guided::Options options;
        options.budget = lane_common::kGuidedRest;
        options.keep = lane_common::kMaxGuided;
        options.seed = target.offset;
        options.machine = {guided::ByteOrder::Little, 2};
        options.observed = seen;
        const std::vector<guided::Input> extra = guided::guided_inputs(plain, {}, options);
        for (const guided::Input& g : extra) out.inputs.push_back(w16_from_explorer(g, ds));
        got->guessed = static_cast<int>(extra.size());
    }
    out.exploration = got;
    return out;
}

// ---- the lane --------------------------------------------------------------------------------------------------------------------------------------

struct Win16Lane::State {
    std::mutex lock;
};

Win16Lane::Win16Lane(Win16LaneSpec spec) : state_(std::make_shared<State>()), spec_(std::move(spec)) {}

const std::string& Win16Lane::name() const {
    static const std::string kName = "ne";
    return kName;
}

bool Win16Lane::concolic_ready() const { return win16_concolic_ready(spec_.lifters); }

std::string Win16Lane::key(std::uint32_t segment, std::uint32_t offset) { return std::format("{}:{:04x}", segment, offset); }

Profile Win16Lane::profile(const stdfs::path&) const {
    const bool ready = concolic_ready();
    std::string stamp;
    if (ready) {
        const emulate::pcode::PcodeConfig& config = spec_.lifters->config();
        stamp = base::cache::tool_id(config.exe) + "," + base::cache::tool_id(config.sla(emulate::pcode::Mode::X86Real16));
    }
    std::string inputs;
    for (const Vector16& v : win16_vectors()) {
        for (std::int64_t a : v.args) inputs += std::format("{:x} ", a);
        inputs += "| ";
    }
    const std::string settings = std::format("kind=ne judge={} comparer={} options={} inputs=[{}] guided={},{} paths={},{},{},{}", kRev, compare::kRevision,
                                             spec_.compiler_options, inputs, lane_common::kGuidedBudget, lane_common::kMaxGuided, ready ? concolic::kRevision : 0,
                                             lane_common::kPathBudget, lane_common::kMaxPaths, stamp);
    const Bytes bytes(settings.begin(), settings.end());
    return {crypto::to_hex(crypto::sha1(bytes)).substr(0, 12), settings};
}

std::unique_ptr<Prepared> Win16Lane::prepare(const stdfs::path& module_path, const stdfs::path& work) const {
    if (!spec_.compilable) throw UsageError("the 16-bit lane has no way to make a module compilable");
    auto m = std::make_unique<PreparedWin16>();
    m->module = spec_.compilable(module_path, work);
    const decompile::c_text::Module16& module = *m->module;
    m->header = module.made.header();
    m->order = module.made.order();
    const OrderedMap<std::string, std::string> texts = module.made.texts();
    for (const auto& [name, text] : texts) m->texts[name] = text;
    for (const auto& [va, name] : module.made.by_va()) {
        const auto where = module.where.find(static_cast<std::int64_t>(va));
        if (where != module.where.end()) m->key[name] = key(where->second.seg, where->second.off);
    }
    for (const auto& [name, k] : m->key) m->all_keys.push_back(k);
    std::sort(m->all_keys.begin(), m->all_keys.end());
    std::string whole = m->header;
    for (const std::string& n : m->order)
        if (const auto text = texts.find(n)) whole += *text;
    const Bytes bytes(whole.begin(), whole.end());
    m->sig = crypto::to_hex(crypto::sha1(bytes));
    return m;
}

std::map<std::uint64_t, std::pair<CodeSpan, std::int64_t>> Win16Lane::spans(const formats::ne::Module& module,
                                                                           const std::map<std::uint64_t, core16::SegOff>& where) {
    const std::vector<formats::ne::Segment> segments = module.segments();
    std::map<std::uint32_t, std::vector<std::pair<std::uint32_t, std::uint64_t>>> by_segment;   // segment -> (offset, address), sorted below
    for (const auto& [va, at] : where) by_segment[at.seg].emplace_back(at.off, va);
    platforms::DecoderSet decoders;
    const platforms::Decoder& decoder = decoders.get(platforms::Arch::X86, 16);
    std::map<std::uint64_t, std::pair<CodeSpan, std::int64_t>> out;
    for (auto& [segment, list] : by_segment) {
        std::sort(list.begin(), list.end());
        if (segment == 0 || segment > segments.size()) continue;
        const formats::ne::Segment& s = segments[segment - 1];
        const ByteView file = module.data();
        ByteView code;
        if (s.file_offset < file.size()) code = file.subspan(s.file_offset, std::min<std::uint64_t>(s.length, file.size() - s.file_offset));
        for (std::size_t i = 0; i < list.size(); ++i) {
            const std::uint32_t off = list[i].first;
            const std::uint32_t end = i + 1 < list.size() ? list[i + 1].first : static_cast<std::uint32_t>(code.size());
            std::int64_t count = 0;
            if (off < code.size() && end > off) count = static_cast<std::int64_t>(decoder.disasm(code.subspan(off, std::min<std::size_t>(end - off, code.size() - off)), off).size());
            out[list[i].second] = {CodeSpan{off, end}, std::max<std::int64_t>(count, 1)};
        }
    }
    return out;
}

std::map<std::uint16_t, std::string> Win16Lane::named_segments(const std::vector<std::uint32_t>& original_segments,
                                                               const std::map<std::uint32_t, std::uint32_t>* order) {
    std::map<std::uint16_t, std::string> out;
    if (order != nullptr) {
        for (const auto& [mine, theirs] : *order) out[w16::selector(w16::kModuleSlot + mine - 1)] = std::format("seg{}", theirs);
    } else {
        for (std::uint32_t n : original_segments) out[w16::selector(w16::kModuleSlot + n - 1)] = std::format("seg{}", n);
    }
    return out;
}

std::map<int, Bytes> Win16Lane::code_images(const decompile::c_text::Module16& module, const formats::ne::Module& ne) {
    std::set<int> want;
    if (!env::flag("CB_CODE_DATA", true)) {   // every segment whose C reads through CS
        const OrderedMap<std::string, std::string> texts = module.made.texts();
        for (const auto& [va, name] : module.made.by_va()) {
            const auto where = module.where.find(static_cast<std::int64_t>(va));
            const std::string* fn = texts.find(name);
            if (where != module.where.end() && fn != nullptr && fn->find("codebreaker_cs()") != std::string::npos) want.insert(static_cast<int>(where->second.seg));
        }
    } else {   // what c_text could not name
        for (const auto& [segment, report] : module.code_reads)
            if (!report.left.empty()) want.insert(static_cast<int>(segment));
    }
    const std::vector<formats::ne::Segment> segments = ne.segments();
    std::map<int, Bytes> out;
    for (int sg : want) {
        if (sg < 1 || static_cast<std::size_t>(sg) > segments.size()) continue;
        const formats::ne::Segment& s = segments[static_cast<std::size_t>(sg) - 1];
        if (s.file_offset == 0 || s.file_offset >= ne.data().size()) continue;
        const ByteView bytes = ne.data().subspan(s.file_offset, std::min<std::uint64_t>(s.length, ne.data().size() - s.file_offset));
        out[sg] = Bytes(bytes.begin(), bytes.end());
    }
    return out;
}

Bytes Win16Lane::rebuilt_data(const formats::ne::Module& original, const std::map<core16::SegOff, build::functions::SegmentOffset>& built,
                              const std::map<std::uint32_t, std::uint32_t>& order, std::uint32_t data_segment) {
    const unsigned auto_seg = original.header().autodata_segment;
    const std::vector<formats::ne::Segment> segments = original.segments();
    if (auto_seg == 0 || auto_seg > segments.size()) return {};
    const formats::ne::Segment& s = segments[auto_seg - 1];
    if (s.file_offset == 0 || s.file_offset >= original.data().size()) return {};
    const ByteView file = original.data().subspan(s.file_offset, std::min<std::uint64_t>(s.length, original.data().size() - s.file_offset));
    Bytes out(file.begin(), file.end());
    const auto put = [&](std::size_t at, std::uint32_t value) {
        if (at + 2 > out.size()) return;
        out[at] = static_cast<std::uint8_t>(value);
        out[at + 1] = static_cast<std::uint8_t>(value >> 8);
    };
    std::map<std::uint32_t, std::uint32_t> segment_of;   // the original's segment -> the rebuild's
    for (const auto& [mine, theirs] : order) segment_of.try_emplace(theirs, mine);
    if (data_segment != 0) segment_of[auto_seg] = data_segment;
    for (const formats::ne::InternalPlace& p : original.internal_places(s)) {
        // (a selector alone after a zero word: a pointer to what is first in the segment, or no pointer. The word stays)
        const auto function = built.find(core16::SegOff{p.segment, p.offset});
        const bool to_function = function != built.end() && !(p.source == 2 && p.offset == 0);
        if (to_function || p.source != 2) put(p.site, to_function ? function->second.offset : p.offset);
        if (p.source == 5) continue;
        const auto segment = segment_of.find(p.segment);
        if (to_function) put(p.site + 2, w16::selector(w16::kModuleSlot + function->second.segment - 1u));
        else if (segment != segment_of.end()) put(p.site + 2, w16::selector(w16::kModuleSlot + segment->second - 1));
    }
    std::set<core16::SegOff> starts;   // (and the words of a table of near code pointers, which no relocation marks)
    for (const auto& [at, place] : built) starts.insert(at);
    for (const auto& [site, place] : decompile::describe::near_code_tables(original, starts).sites)
        if (const auto function = built.find(core16::SegOff{place.seg, place.off}); function != built.end()) put(site, function->second.offset);
    return out;
}

namespace {

// A build as its judge needs it: the rebuilt DLL, the data segment it runs on, and where each function is in it and in the original.
std::string handed_over(const Win16Lane::Context& context, const std::map<std::string, Win16Lane::Item>& items) {
    jobs::TokenWriter out;
    out.text(fs::to_text(context.dll)).bytes(context.data_image).integer(static_cast<std::int64_t>(context.order.size()));
    for (const auto& [rebuilt, original] : context.order) out.integer(rebuilt).integer(original);
    out.integer(static_cast<std::int64_t>(items.size()));
    for (const auto& [name, item] : items) {
        out.text(name).text(item.key).integer(item.segment).integer(item.offset).integer(item.near_entry ? 1 : 0)
            .integer(!item.wide ? -1 : *item.wide ? 1 : 0).integer(item.span.start).integer(item.span.end).integer(item.insns)
            .integer(item.built_segment).integer(item.built_offset).integer(item.frame ? static_cast<std::int64_t>(item.frame->size()) : -1);
        if (!item.frame) continue;
        for (const auto& [place, size] : *item.frame) out.integer(place).integer(size);
    }
    return out.str();
}

}  // namespace

Built Win16Lane::build(const Prepared& prepared, const stdfs::path& module_path, const stdfs::path& work) const {
    const auto& m = static_cast<const PreparedWin16&>(prepared);
    const decompile::c_text::Module16& module = *m.module;
    if (!spec_.build_dll) throw UsageError("the 16-bit lane has no way to build the functions");
    const formats::ne::Module nef = formats::ne::Module::open_file(module_path);
    const Win16LaneSpec::Rebuilt rebuilt = spec_.build_dll(module, work, code_images(module, nef));
    Built built;
    std::map<std::string, std::string> dropped(rebuilt.dropped.begin(), rebuilt.dropped.end());
    std::map<std::uint64_t, core16::SegOff> where;
    for (const auto& [va, name] : module.made.by_va()) {
        const auto at = module.where.find(static_cast<std::int64_t>(va));
        if (at != module.where.end()) where[va] = at->second;
    }
    const auto spans_of = spans(nef, where);
    auto items = std::make_shared<std::map<std::string, Item>>();
    const auto has_text = module.made.texts();
    for (const auto& [va, fn] : module.made.by_va()) {
        if (dropped.contains(fn)) continue;
        const auto placed = rebuilt.where.find(fn);
        if (placed == rebuilt.where.end()) {
            dropped[fn] = "not in the build";
            continue;
        }
        const auto at = where.find(va);
        const auto span = spans_of.find(va);
        if (at == where.end() || span == spans_of.end()) continue;
        Item item;
        item.key = key(at->second.seg, at->second.off);
        item.segment = at->second.seg;
        item.offset = at->second.off;
        item.near_entry = module.near.contains(fn);
        item.wide = module.novalue.contains(fn) ? std::nullopt : std::optional<bool>(module.wide.contains(fn));
        item.span = span->second.first;
        item.insns = span->second.second;
        item.built_segment = placed->second.segment;
        item.built_offset = placed->second.offset;
        if (const std::string* text = has_text.find(fn)) item.frame = win16_frame_slots(*text, fn);   // (a caller-frame helper)
        (*items)[fn] = std::move(item);
        built.items.push_back(fn);
    }
    auto context = std::make_shared<Context>();
    context->module = module_path;
    if (rebuilt.dll) context->dll = *rebuilt.dll;
    std::map<core16::SegOff, build::functions::SegmentOffset> places;
    for (const std::string& fn : built.items) {
        const Item& item = items->at(fn);
        context->order.try_emplace(item.built_segment, item.segment);   // rebuilt code segment -> the original's
        places[core16::SegOff{item.segment, item.offset}] = {static_cast<std::uint16_t>(item.built_segment), item.built_offset};
    }
    for (const auto& [original, mine] : rebuilt.segments)   // (and its data segments, but the one it runs on: that is known by DS)
        if (original != nef.header().autodata_segment) context->order.try_emplace(mine, original);
    if (rebuilt.dll && !built.items.empty())
        context->data_image = rebuilt_data(nef, places, context->order, formats::ne::Module::open_file(*rebuilt.dll).header().autodata_segment);
    // (what the module's functions share: the data that is not in any one's object)
    crypto::Hasher shared(crypto::Hasher::Algorithm::Sha1);
    for (const auto& [segment, text] : module.code_data) shared.update(as_bytes(std::format("{}:{}:{}", segment, text.size(), text)));
    for (const auto& [segment, bytes] : module.segments) {
        shared.update(as_bytes(std::format("{}:{}:", segment, bytes.size())));
        shared.update(bytes);
    }
    const std::string shared_data = crypto::to_hex(shared.finish());
    for (const auto& [name, code] : rebuilt.objects) {
        const auto item = items->find(name);
        std::string told;
        if (item != items->end()) {
            told = std::format(" {} {}", item->second.near_entry, !item->second.wide ? -1 : *item->second.wide ? 1 : 0);
            if (item->second.frame)
                for (const auto& [place, size] : *item->second.frame) told += std::format(" {:x}+{}", place, size);
        }
        built.objects[name] = code + " " + shared_data + told;
    }
    built.handed = handed_over(*context, *items);
    complete(*context, *items);
    built.judge = [this, items, context](const std::string& name) { return judge_function(*context, items->at(name)); };
    for (const auto& [fn, why] : dropped) built.missing[fn] = why;
    return built;
}

Built Win16Lane::reopen(const std::string& handed, const stdfs::path& module_path) const {
    jobs::TokenReader in(handed);
    const auto number = [&in] { return static_cast<std::uint32_t>(in.integer()); };
    auto context = std::make_shared<Context>();
    context->module = module_path;
    context->dll = fs::from_text(in.text());
    context->data_image = in.bytes();
    for (std::int64_t n = in.integer(); n > 0; --n) {
        const std::uint32_t rebuilt = number();
        context->order[rebuilt] = number();
    }
    Built built;
    auto items = std::make_shared<std::map<std::string, Item>>();
    for (std::int64_t n = in.integer(); n > 0; --n) {
        std::string name = in.text();
        Item item;
        item.key = in.text();
        item.segment = number();
        item.offset = number();
        item.near_entry = in.integer() != 0;
        if (const std::int64_t wide = in.integer(); wide >= 0) item.wide = wide != 0;
        item.span.start = number();
        item.span.end = number();
        item.insns = in.integer();
        item.built_segment = number();
        item.built_offset = number();
        if (const std::int64_t places = in.integer(); places >= 0) {
            item.frame.emplace();
            for (std::int64_t k = 0; k < places; ++k) {
                const std::uint32_t place = number();
                item.frame->emplace_back(place, number());
            }
        }
        built.items.push_back(name);
        items->emplace(std::move(name), std::move(item));
    }
    built.handed = handed;
    complete(*context, *items);
    built.judge = [this, items, context](const std::string& name) { return judge_function(*context, items->at(name)); };
    return built;
}

void Win16Lane::complete(Context& context, const std::map<std::string, Item>& items) const {
    namespace dsc = decompile::describe;
    const formats::ne::Module module = formats::ne::Module::open_file(context.module);
    const std::vector<formats::ne::Segment> segments = module.segments();
    std::map<std::uint32_t, dsc::Code16> code;
    gate16::IsolatedTables tables;
    for (const auto& [name, item] : items) {
        if (item.segment == 0 || item.segment > segments.size()) continue;
        const formats::ne::Segment& s = segments[item.segment - 1];
        if (s.file_offset == 0 || s.file_offset + s.length > module.data().size()) continue;
        auto at = code.find(item.segment);
        if (at == code.end()) {
            const ByteView bytes = module.data().subspan(s.file_offset, s.length);
            at = code.emplace(item.segment, dsc::Code16(Bytes(bytes.begin(), bytes.end()))).first;
        }
        tables.funcs.insert_or_assign(name, gate16::IsolatedTables::Function{dsc::returns(at->second, item.offset).pops, !item.near_entry});
        tables.place[name] = {item.segment, item.offset};
    }
    const auto places = std::make_shared<Places>();
    for (const auto& [name, item] : items) {
        places->original[{item.segment, item.offset}] = item.key;
        places->rebuilt[{item.built_segment, item.built_offset}] = item.key;
    }
    context.places = places;
    context.pushed = gate16::pushed_sizes(spec_.environment, context.module, tables);
}

// ---- judging one function ----------------------------------------------------------------------------------------------------------------------------

namespace {

// A call's text, "NAME(a,b)", taken apart.
struct CallText {
    std::string_view name;
    std::vector<std::string_view> args;
};
CallText call_parts(std::string_view call) {
    const std::size_t open = call.find('(');
    if (open == std::string_view::npos) return {call, {}};
    return {call.substr(0, open), text::split(call.substr(open + 1, call.size() - open - 1 - (call.ends_with(')') ? 1 : 0)), ',')};
}

// The places in `fp.deps` of the calls of Windows, in order: the rest are accesses to devices.
std::vector<std::size_t> windows_calls(const compare::Fingerprint& fp) {
    std::vector<std::size_t> out;
    for (std::size_t k = 0; k < fp.deps.size(); ++k)
        if (const std::string& call = fp.deps[k]; call != "..." && !call.starts_with("in(") && !call.starts_with("out(")) out.push_back(k);
    return out;
}

// The words of a record that are one of `selectors`, as what that stands for: after an offset, where a far pointer has its segment.
void with_selectors(gate16::HandedRecord& record, const std::map<std::uint16_t, std::uint16_t>& selectors) {
    const std::map<int, std::uint8_t> was = record.stored;
    for (const auto& [at, low] : was) {
        const auto high = was.find(at + 1);
        if (high == was.end() || !was.contains(at - 1) || !was.contains(at - 2)) continue;
        const auto named = selectors.find(static_cast<std::uint16_t>(low | high->second << 8));
        if (named == selectors.end()) continue;
        record.stored[at] = static_cast<std::uint8_t>(named->second & 0xFF);
        record.stored[at + 1] = static_cast<std::uint8_t>(named->second >> 8);
    }
}

// The functions of `places` as far pointers name them in a run: the module's segments have their selectors one after another.
PointerName function_names(const std::map<std::pair<std::uint32_t, std::uint32_t>, std::string>& places) {
    return [&places](std::int64_t offset, std::int64_t selector) -> std::optional<std::string> {
        const std::int64_t segment = (selector >> 3) - static_cast<std::int64_t>(w16::kModuleSlot) + 1;
        if (segment < 1 || offset < 0) return std::nullopt;
        const auto found = places.find({static_cast<std::uint32_t>(segment), static_cast<std::uint32_t>(offset)});
        return found != places.end() ? std::optional(found->second) : std::nullopt;
    };
}

// Whether the calls and the end of `b`, which are not `a`'s, may be put down to what the original found on its stack (see leaves_out).
bool goes_by_leftovers(const compare::Fingerprint& a, const compare::Fingerprint& moved, const compare::Fingerprint& b) {
    std::map<std::string, std::array<std::size_t, 3>, std::less<>> made;
    const std::array<const compare::Fingerprint*, 3> sides{&a, &moved, &b};
    for (std::size_t side = 0; side < sides.size(); ++side)
        for (const std::string& call : sides[side]->deps) ++made[std::string(call_parts(call).name)][side];
    if (b.exit != compare::kExitTruncated)   // (one still going has made fewer calls so far: C takes more instructions)
        for (const auto& [name, count] : made)
            if (count[2] < std::min(count[0], count[1])) return false;   // (a call the original makes either way)
    bool other = false;   // (the original has done something else by now)
    for (std::size_t k = 0; k < a.deps.size() && k < b.deps.size(); ++k) {
        other = other || k >= moved.deps.size() || moved.deps[k] != a.deps[k];
        if (a.deps[k] == b.deps[k]) continue;
        if (!other) return false;
        const CallText mine = call_parts(a.deps[k]), theirs = call_parts(b.deps[k]);
        if (mine.name != theirs.name) return true;
        const CallText again = k < moved.deps.size() ? call_parts(moved.deps[k]) : CallText{};
        if (again.name != mine.name) return true;
        if (theirs.args.size() != mine.args.size() || again.args.size() != mine.args.size()) return false;
        for (std::size_t i = 0; i < mine.args.size(); ++i)
            if (theirs.args[i] != mine.args[i] && again.args[i] == mine.args[i]) return false;
    }
    if (a.exit == b.exit && a.deps.size() == b.deps.size()) return true;
    return other || moved.exit != a.exit || moved.deps.size() != a.deps.size();
}

// Whether an input on which the rebuild (`b`) differs from the original (`a`) is to be left out: the original itself is different in the same where its stack lies
// elsewhere and holds something else (`moved`). It reads what nothing gave, or writes over its own frame through an address the input made up: what it finds or hits
// there each compiler lays out its own way. Each difference counts for itself alone: a byte of the result, a place in memory, an argument of a call.
bool leaves_out(const Win16Print& a, const Win16Print& moved, const Win16Print& b) {
    if (moved.fp.err) return false;
    if (a.fp.exit != b.fp.exit || a.fp.deps != b.fp.deps) return goes_by_leftovers(a.fp, moved.fp, b.fp);
    if (moved.fp.exit != a.fp.exit || a.fp.pop != b.fp.pop || (a.fp.saved.value_or(false) && !b.fp.saved.value_or(false))) return false;
    if (a.fp.ret != b.fp.ret) {
        if (!a.fp.ret || !b.fp.ret || !moved.fp.ret) return false;
        for (int shift = 0; shift < 32; shift += 8) {
            const auto byte = [shift](const Win16Print& p) { return *p.fp.ret >> shift & 0xFF; };
            if (byte(a) != byte(b) && byte(a) == byte(moved)) return false;
        }
    }
    if (a.fp.writes == b.fp.writes) return true;
    if (!a.fp.writes || !b.fp.writes || !moved.fp.writes) return false;
    const auto at = [](const Win16Print& p, const lane_common::Place& place) {
        const auto found = p.left.find(place);
        return found != p.left.end() ? std::optional(found->second) : std::nullopt;
    };
    for (const Win16Print* side : {&a, &b})
        for (const auto& [place, value] : side->left)
            if (at(a, place) != at(b, place) && at(a, place) == at(moved, place)) return false;
    return true;
}

}  // namespace

store::Judgement Win16Lane::judge_function(const Context& c, const Item& item) const {
    using Said = store::Judgement;
    const Said made = lane_common::judged([&]() -> Said {
        emulate::native_trace::Governor governor;
        w16::Environment env = spec_.environment ? spec_.environment(governor, c.module) : w16::Environment{};
        env.governor = &governor;
        w16::Runner runner(env);
        w16::ProbeOptions base = win16_judge_base();
        base.pushed = c.pushed;
        const formats::ne::Module nef = formats::ne::Module::open_file(c.module);
        const std::vector<formats::ne::Segment> segments = nef.segments();
        const std::uint32_t own_data = nef.header().autodata_segment;
        constexpr std::uint16_t kLibrary = 0x8000;
        if (own_data != 0 && own_data <= segments.size() && (nef.header().flags & kLibrary) == 0) {
            // (a program: a near address of a local is good through DS too. CALENDAR's 3:343E writes what 3:1333 hands it so)
            const formats::ne::Segment& s = segments[own_data - 1];
            const std::uint32_t end = std::max(s.length, s.min_alloc);
            if (end != 0 && end <= kWin16ProgramData) {
                base.data_end = w16::DataEnd{s.length, end};
                base.data_place = w16::DataPlace::Stack;
            }
        }
        const auto code_in = [](const formats::ne::Module& module, std::uint32_t segment) {
            const std::vector<formats::ne::Segment> all = module.segments();
            Bytes code;
            if (segment >= 1 && segment <= all.size() && all[segment - 1].file_offset < module.data().size()) {
                const formats::ne::Segment& s = all[segment - 1];
                const ByteView bytes = module.data().subspan(s.file_offset, std::min<std::uint64_t>(s.length, module.data().size() - s.file_offset));
                code.assign(bytes.begin(), bytes.end());
            }
            return code;
        };
        const Bytes original_code = code_in(nef, item.segment), rebuilt_code = code_in(formats::ne::Module::open_file(c.dll), item.built_segment);
        JumpTable jumps(original_code, item.segment);
        // What either takes the address of, for the records its calls are handed (gate16/handed16). The rebuild's function ends where its next one begins.
        const Places places = c.places ? *c.places : Places{};
        std::uint32_t built_end = static_cast<std::uint32_t>(rebuilt_code.size());
        if (const auto next = places.rebuilt.upper_bound({item.built_segment, item.built_offset}); next != places.rebuilt.end() && next->first.first == item.built_segment)
            built_end = std::min(built_end, next->first.second);
        const auto part = [](const Bytes& code, std::uint32_t start, std::uint32_t end) {
            return start < end && end <= code.size() ? ByteView(code).subspan(start, end - start) : ByteView();
        };
        const gate16::FrameUse original_use = gate16::frame_use(part(original_code, item.span.start, std::min<std::uint32_t>(item.span.end, static_cast<std::uint32_t>(original_code.size()))));
        const gate16::FrameUse rebuilt_use = gate16::frame_use(part(rebuilt_code, item.built_offset, built_end));
        const PointerName name_original = function_names(places.original), name_rebuilt = function_names(places.rebuilt);
        const std::size_t data_length = own_data != 0 && own_data <= segments.size() ? std::max(segments[own_data - 1].length, segments[own_data - 1].min_alloc) : 0;
        std::vector<std::uint32_t> original_segments;
        for (const auto& [mine, theirs] : c.order) original_segments.push_back(theirs);
        const std::map<std::uint16_t, std::string> original_names = named_segments(original_segments);
        const std::map<std::uint16_t, std::string> rebuilt_names = named_segments({}, &c.order);

        Win16Target original_target{c.module, item.segment, item.offset, item.near_entry, item.wide, item.span};
        Win16Target rebuilt_target{c.dll, item.built_segment, item.built_offset, item.near_entry, item.wide, std::nullopt};
        Win16Side original_side;
        original_side.frame = item.frame;
        original_side.segs = original_names;
        original_side.jumps = &jumps;
        Win16Side rebuilt_side;
        rebuilt_side.data_image = c.data_image;
        rebuilt_side.frame = item.frame;
        rebuilt_side.segs = rebuilt_names;

        // the original's run depends only on the original: it is kept within this judgement (the path explorer's runs too)
        struct OriginalRun {
            Win16Print print;
            std::vector<gate16::HandedRecord> handed;
            std::uint16_t ds = 0;
            bool faults_on_selector = false;
        };
        std::map<std::string, OriginalRun> runs;
        std::optional<OriginalRun> held;   // the original's last run
        std::size_t left_out = 0;
        std::optional<Bytes> plain_data;   // the original's data as it is loaded, its pointers its own
        const auto run_key = [](const Vector16& v) {
            std::string k;
            for (std::int64_t a : v.args) k += std::format("{:x},", a);
            k += v.stub_ret ? std::format("r{:x}", *v.stub_ret) : "-";
            for (const w16::MemoryInit& m : v.mem) {
                k += std::holds_alternative<std::uint32_t>(m.where) ? std::format(";{:x}=", std::get<std::uint32_t>(m.where))
                                                                    : std::format(";D{:x}=", std::get<w16::DataOffset>(m.where).offset);
                k += w16_hex(m.data);
            }
            if (v.vary != 0) k += std::format(";v{:x}", v.vary);
            if (v.registers) k += std::format(";a{:x}d{:x}b{:x}", (*v.registers)[0], (*v.registers)[1], (*v.registers)[2]);
            for (const auto& [call, answer] : v.answers) k += std::format(";{}={:x}", call, answer);
            return k;
        };
        const auto original = [&](const Vector16& v, const emulate::Run* ran = nullptr) -> Win16Print {
            const std::string k = run_key(v);
            auto it = runs.find(k);
            if (it == runs.end()) {   // (a run the explorer made is the original's run of that input: no other is made)
                std::shared_ptr<const w16::Trace16> record;
                OriginalRun made{win16_fingerprint(runner, base, original_target, v, original_side, ran, &record), {}, 0, false};
                if (record) {
                    made.faults_on_selector = record->fault && record->fault->insn && gate16::loads_segment(*record->fault->insn);
                    made.handed = gate16::handed_records(*record, original_use, data_length);
                    made.ds = record->entry_regs.ds;
                }
                it = runs.emplace(k, std::move(made)).first;
            }
            held = it->second;
            return it->second.print;
        };
        const auto rebuilt = [&](const Vector16& input) -> compare::Fingerprint {
            Vector16 v = input;
            if (item.frame) v.args = w16_frame_arguments(*item.frame);   // (pointers to the places, not the input's words)
            const std::int64_t roomy = kWin16Retry * emulate::emulator::kMaxInsns;
            std::shared_ptr<const w16::Trace16> record;   // of the last run
            std::map<std::uint16_t, std::uint16_t> selectors;   // the rebuild's -> the original's
            for (const auto& [mine, theirs] : c.order) selectors[w16::selector(w16::kModuleSlot + mine - 1)] = w16::selector(w16::kModuleSlot + theirs - 1);
            const auto run_with = [&](const Win16Target& target, const Vector16& given, Win16Side side, std::optional<std::int64_t> most, Win16Side::Stack stack = Win16Side::Stack::Usual) {
                side.steps = most;
                side.stack = stack;
                return win16_fingerprint(runner, base, target, given, side, nullptr, &record);
            };
            Win16Print ran = run_with(rebuilt_target, v, rebuilt_side, std::nullopt);
            compare::Fingerprint& fp = ran.fp;
            if (!held) return fp;
            if (record) selectors[record->entry_regs.ds] = held->ds;
            Win16Print first = held->print;   // what the rebuild is held against
            const bool cut = first.fp.exit == compare::kExitTruncated;
            // (its C was still going: C takes more instructions than the code it was made from. Given RETRY times the steps; one still going then does not end)
            if (fp.exit == compare::kExitTruncated && first.fp.exit != compare::kExitWildCall) ran = run_with(rebuilt_target, v, rebuilt_side, roomy);
            const auto match_result = [](const Win16Print& a, Win16Print& b) {   // the original returned no value here, or a byte
                if (a.fp.ret && b.fp.ret && !b.fp.err && gate16::same_result(a.result, b.result)) b.fp.ret = a.fp.ret;
            };
            match_result(first, ran);
            if (fp.err) return fp;
            const auto same_so_far = [](const compare::Fingerprint& a, const compare::Fingerprint& b) {
                const auto both = static_cast<std::ptrdiff_t>(std::min(a.deps.size(), b.deps.size()));
                return std::equal(b.deps.begin(), b.deps.begin() + both, a.deps.begin());
            };
            // (a selector no caller would pass, loaded at once: SUWIN's 4:363E, with nothing to copy. Its C loads it only to use it. What the original did before is compared)
            if (held->faults_on_selector && fp.exit != compare::kExitWildCall && fp.exit != compare::kExitTruncated && fp.exit != first.fp.exit && fp.deps.size() >= first.fp.deps.size() &&
                same_so_far(first.fp, fp)) {
                fp.err = kWin16LeftOut;
                ++left_out;
                return fp;
            }
            std::optional<std::int64_t> steps;
            if (cut && fp.exit != compare::kExitWildCall) {   // (the original was still going: it gets as many steps as its C)
                steps = roomy;
                first = run_with(original_target, input, original_side, steps);
                if (first.fp.err) return fp;
                match_result(first, ran);
                if (first.fp.exit == compare::kExitTruncated) {
                    // The original does not end. As far as both got, the calls have to be the same.
                    const bool alike = same_so_far(first.fp, fp);
                    if (alike && fp.exit == compare::kExitTruncated) return fp;
                    // (neither end is known to be the original's; C that ended within the steps the original began with ended early)
                    if (alike && ran.steps > emulate::emulator::kMaxInsns) {
                        fp.err = compare::kNoEnd;
                        return fp;
                    }
                }
            }
            // (the original took longer than its first run had, and its C is still going after all it is given: a loop of 400h rounds in SETUPX's 6:53B6, its shifts made by
            // calls. On an input the original is done with sooner C that never ends is found)
            if (cut && first.fp.exit != compare::kExitTruncated && fp.exit == compare::kExitTruncated && same_so_far(first.fp, fp)) {
                fp.err = compare::kNoEnd;
                return fp;
            }
            const auto with_plain_data = [&] {
                if (!plain_data) {
                    std::map<std::uint32_t, std::uint32_t> same;
                    for (const formats::ne::Segment& s : segments) same[s.index] = s.index;
                    plain_data = rebuilt_data(nef, {}, same, own_data);
                }
                Win16Side plain = rebuilt_side;
                plain.data_image = *plain_data;
                return plain;
            };
            const auto differs = [&] {
                return first.fp.exit == compare::kExitTruncated || compare::first_difference(first.fp, fp) != compare::Difference::None;
            };
            bool different = differs();
            // The same calls with the same arguments, one of them the address of something in the frame: what the function put there has to be the same too.
            if (!different && !cut && record) {
                const std::vector<std::size_t> calls = windows_calls(first.fp);
                const auto of_rebuilt = [&] {   // (the data and the code segments have other selectors in the rebuild: a far pointer in a record is told with the original's)
                    std::vector<gate16::HandedRecord> records = gate16::handed_records(*record, rebuilt_use, data_length);
                    for (gate16::HandedRecord& one : records) with_selectors(one, selectors);
                    return records;
                };
                const std::vector<gate16::HandedRecord> mine = of_rebuilt();
                std::set<gate16::HandedByte> unsaid;
                const auto difference = [&](const std::vector<gate16::HandedRecord>& ours, const PointerName& name_ours) {
                    return gate16::handed_difference(held->handed, name_original, ours, name_ours, calls.size(), unsaid);
                };
                auto other = difference(mine, name_rebuilt);
                if (other) {   // (a byte that is another one where the frame lies elsewhere, over something else, was set by nothing)
                    for (const Win16Side::Stack stack : {Win16Side::Stack::LowerJunk, Win16Side::Stack::LowerZeros}) {
                        const Win16Print moved = run_with(original_target, input, original_side, steps, stack);
                        if (moved.fp.err || !record) continue;
                        const std::vector<std::size_t> there = windows_calls(moved.fp);
                        gate16::add_unsaid(unsaid, held->handed, gate16::handed_records(*record, original_use, data_length), [&](std::size_t call) {
                            return call < there.size() && call < calls.size() && moved.fp.deps[there[call]] == first.fp.deps[calls[call]];
                        });
                    }
                    other = difference(mine, name_rebuilt);
                }
                if (other && !c.data_image.empty()) {   // (a pointer of its data, copied a byte at a time: as below)
                    const Win16Print so = run_with(rebuilt_target, v, with_plain_data(), roomy);
                    if (!so.fp.err && record && !difference(of_rebuilt(), name_original)) other.reset();
                }
                if (other) {
                    const std::size_t call = std::get<0>(other->first);
                    if (call < calls.size() && calls[call] < fp.deps.size()) fp.deps[calls[call]] += " -- " + other->second;
                    return fp;
                }
            }
            std::optional<Win16Print> with_plain;   // (and what it did with them, when that is not the same yet)
            if (different && !c.data_image.empty()) {
                // (a pointer of its data copied byte by byte, or a word off, is not seen to be one -- GDI's 11:0885: with the original's own pointers in its data the
                // rebuild has to do all the original does)
                Win16Print so = run_with(rebuilt_target, v, with_plain_data(), roomy);
                match_result(first, so);
                if (!so.fp.err && first.fp.exit == compare::kExitTruncated && so.fp.exit == compare::kExitTruncated && same_so_far(first.fp, so.fp)) return so.fp;
                if (!so.fp.err && first.fp.exit != compare::kExitTruncated && compare::first_difference(first.fp, so.fp) == compare::Difference::None) {
                    ran = std::move(so);
                    different = false;
                } else if (!so.fp.err) {
                    with_plain = std::move(so);
                }
            }
            // Is it the input's doing? The original tells, run again with its stack elsewhere: it differs from itself in the same, or it does something else there and the
            // rebuild, moved as far, does just that (each then wrote over its own frame, and only in the usual place did the two frames' layouts show).
            const auto by_the_stack = [&](Win16Side::Stack stack) {
                const Win16Print moved = run_with(original_target, input, original_side, steps, stack);
                if (moved.fp.err || compare::first_difference(first.fp, moved.fp) == compare::Difference::None) return false;
                // (CALENDAR's 3:4799 takes a pointer of its data for a handle, and later what lies in its stack: two causes in one run)
                if (leaves_out(first, moved, ran) || (with_plain && leaves_out(first, moved, *with_plain))) return true;
                if (moved.fp.exit != compare::kExitReturned) return false;
                Win16Print so = run_with(rebuilt_target, v, rebuilt_side, roomy, stack);
                match_result(moved, so);
                return !so.fp.err && compare::first_difference(moved.fp, so.fp) == compare::Difference::None;
            };
            if (different && (by_the_stack(Win16Side::Stack::LowerJunk) || by_the_stack(Win16Side::Stack::LowerZeros))) {
                fp.err = kWin16LeftOut;
                ++left_out;
                return fp;
            }
            // (past the limit: said of the end, for the run the comparer has of the original ended there)
            if (different && cut && fp.exit == compare::kExitTruncated) fp.exit = "other calls past the limit";
            return cut && !different ? held->print.fp : fp;   // (as far as the original's first run got, they are the same)
        };
        std::shared_ptr<concolic::Exploration<Vector16>> found;
        const std::vector<Vector16> fixed = win16_vectors();
        const auto aimed = [&](const std::set<std::int64_t>&, const std::set<std::int64_t>&) -> std::vector<Vector16> {
            // the directed inputs, then those found path by path (or guessed) seeded with every input -- of the fixed ones the paths they took are known:
            // one per path is run again
            const std::vector<Vector16> directed = win16_directed(nef, item.segment, item.span);
            std::vector<Vector16> seeds = fixed;
            seeds.insert(seeds.end(), directed.begin(), directed.end());
            std::map<std::size_t, concolic::Trail> known;
            for (std::size_t i = 0; i < fixed.size(); ++i) {
                const Win16Print p = original(fixed[i]);
                if (!p.fp.err) known[i] = p.trail;
            }
            Win16Explored got = win16_explore(runner, spec_.lifters, base, original_target, seeds, known);
            if (!item.frame)   // (the explorer ran the original as the judge does)
                for (const auto& [v, record] : got.made) original(v, &record);
            found = got.exploration;
            std::vector<Vector16> out = directed;
            out.insert(out.end(), got.inputs.begin(), got.inputs.end());
            return out;
        };
        const std::function<compare::Fingerprint(const Vector16&)> run_original = [&](const Vector16& v) { return original(v).fp; };
        const std::function<compare::Fingerprint(const Vector16&)> run_rebuilt = rebuilt;
        compare::Options options;
        options.insns = item.insns;
        const compare::Outcome outcome = compare::compare<Vector16>(run_original, run_rebuilt, fixed, {}, options, aimed);
        Said j;
        j.verdict = outcome.verdict;
        j.reason = outcome.reason;
        j.limits = outcome.limit_codes();
        if (left_out != 0) j.limits.push_back(std::format("{}={}", kWin16LeftOutInputs, left_out));
        if (outcome.verdict != store::Verdict::Divergent) {
            const std::vector<std::string> paths = lane_common::path_limits(found.get());
            j.limits.insert(j.limits.end(), paths.begin(), paths.end());
        }
        j.detail = outcome.detail;
        return j;
    });
    return made;
}

}  // namespace cb::verify::lanes
