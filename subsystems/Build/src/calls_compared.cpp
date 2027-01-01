// calls_compared.cpp -- see calls_compared.hpp.
#include "build/calls_compared.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <tuple>

#include "core/capstone_api.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "decompile/describe.hpp"

namespace cb::build::calls_compared {

namespace {

namespace desc = decompile::describe;
namespace ne = formats::ne;
using core16::SegOff;
using desc::Insn;
using desc::OperandKind;

constexpr std::uint8_t kSelector = 2, kFarPointer = 3, kOffset = 5;   // what a fix-up fixes
constexpr std::string_view kStart = "its start", kEnd = "its end", kThroughPointer = "a call through a pointer";

// --- one image ------------------------------------------------------------------------------------------------------

struct Fixup {
    std::uint8_t source = 0;
    std::string import;   // "KERNEL.88"; empty: a place in the module
    SegOff place;
};

struct Segment {
    desc::Code16 code;
    std::map<std::uint32_t, Fixup> fixups;   // by where they are
    explicit Segment(Bytes bytes) : code(std::move(bytes)) {}

    // The instruction at `at` with its operands; null when there is none.
    const Insn* at(std::uint32_t at) {
        const auto [place, is_new] = read_.try_emplace(at);
        if (is_new) {
            std::vector<Insn> one = code.decode(at, at + 16, true, 1);
            if (!one.empty()) place->second = std::move(one.front());
        }
        return place->second ? &*place->second : nullptr;
    }

private:
    std::map<std::uint32_t, std::optional<Insn>> read_;
};

class Image {
public:
    explicit Image(const ne::Module& module) : module_(module), segments_(decompile::describe::segments_read(module)), modules_(module.module_refs()) {
        for (const ne::Entry& e : module.entries())
            if (e.kind != ne::Entry::Kind::Unused) entries_[e.ordinal] = {e.segment, e.offset};
    }

    void name(const SegOff& at, const std::string& name) {
        names_.emplace(at, name);
        starts_[at.seg].insert(at.off);
    }
    const std::string* name_at(const SegOff& at) const {
        const auto known = names_.find(at);
        return known == names_.end() ? nullptr : &known->second;
    }
    // Where the function after the one at `at` begins.
    std::uint32_t end_of(const SegOff& at) {
        const Segment* s = segment(at.seg);
        const std::set<std::uint32_t>& starts = starts_[at.seg];
        const auto next = starts.upper_bound(at.off);
        return next != starts.end() ? *next : static_cast<std::uint32_t>(s == nullptr ? 0 : s->code.size());
    }

    Segment* segment(std::uint32_t number) {
        if (const auto known = read_.find(number); known != read_.end()) return known->second.get();
        std::unique_ptr<Segment>& made = read_[number];
        if (number == 0 || number > segments_.size()) return nullptr;
        const ne::Segment& s = segments_[number - 1];
        const ByteView all = module_.data();
        if (s.is_data() || s.file_offset == 0 || s.file_offset + s.length > all.size()) return nullptr;
        const ByteView bytes = all.subspan(s.file_offset, s.length);
        made = std::make_unique<Segment>(Bytes(bytes.begin(), bytes.end()));
        for (const ne::Relocation& r : module_.relocations(s)) add(*made, r);
        return made.get();
    }

private:
    void add(Segment& s, const ne::Relocation& r) {
        Fixup f;
        f.source = r.source & 0x0F;
        if (const auto* inside = std::get_if<ne::InternalRef>(&r.target)) {
            if (inside->segment != 0xFF) {
                f.place = {inside->segment, inside->entry};
            } else {
                const auto entry = entries_.find(inside->entry);
                if (entry == entries_.end()) return;
                f.place = entry->second;
            }
        } else if (const auto* number = std::get_if<ne::ImportOrdinalRef>(&r.target)) {
            f.import = std::format("{}.{}", module_name(number->module), number->ordinal);
        } else if (const auto* named = std::get_if<ne::ImportNameRef>(&r.target)) {
            f.import = std::format("{}.{}", module_name(named->module), module_.imported_name(named->name_offset));
        } else {
            return;   // (an instruction of the coprocessor)
        }
        // A record that does not add is a chain: each place holds where the next one is.
        const ByteView bytes = s.code.bytes();
        for (std::uint32_t at = r.offset; at + 1 < bytes.size() && s.fixups.emplace(at, f).second;) {
            if (r.additive()) break;
            at = bytes[at] | bytes[at + 1] << 8;
        }
    }
    std::string module_name(std::uint16_t number) const { return number == 0 || number > modules_.size() ? "?" : modules_[number - 1]; }

    const ne::Module& module_;
    std::vector<ne::Segment> segments_;
    std::vector<std::string> modules_;
    std::map<std::uint32_t, SegOff> entries_;
    std::map<SegOff, std::string> names_;
    std::map<std::uint32_t, std::set<std::uint32_t>> starts_;
    std::map<std::uint32_t, std::unique_ptr<Segment>> read_;
};

// --- one function ---------------------------------------------------------------------------------------------------

// An instruction, and where it goes on.
struct Step {
    const Insn* insn = nullptr;
    std::vector<std::uint32_t> next;   // in the function; what is after it first, then where it jumps
    bool is_branch = false;            // both: the second when its condition holds
    bool leaves = false;               // or it returns, or jumps out of the function
    std::string calls;                 // what it calls, "?" for a place without a name
};

constexpr std::uint32_t kBeyond = 0x10000;   // the steps that are no instructions

struct Code {
    std::map<std::uint32_t, Step> steps;
    std::uint32_t start = 0;
    bool is_followed = true;
};

std::string_view plain_mnemonic(const Insn& i) {
    std::string_view m = i.mn;
    if (m.starts_with("notrack ")) m.remove_prefix(8);   // (Open Watcom's call with a prefix that changes nothing)
    return m;
}

// The bytes before the operation's own.
std::uint32_t prefixes(const Insn& i) {
    std::uint32_t n = 0;
    while (n < i.bytes.size() && (i.bytes[n] == 0x66 || i.bytes[n] == 0x67 || i.bytes[n] == 0x2E || i.bytes[n] == 0x3E || i.bytes[n] == 0x26 || i.bytes[n] == 0x36)) ++n;
    return n;
}

// Where a far call or jump with its address in it goes.
std::string far_target(Image& image, const Segment& s, const Insn& i) {
    const std::uint32_t at = static_cast<std::uint32_t>(i.address) + prefixes(i) + 1;
    const auto whole = s.fixups.find(at), selector = s.fixups.find(at + 2);
    if (whole == s.fixups.end() && selector == s.fixups.end()) return "?";
    const Fixup& f = whole != s.fixups.end() ? whole->second : selector->second;
    if (!f.import.empty()) return f.import;
    SegOff to = f.place;
    if (f.source == kSelector) to.off = static_cast<std::uint32_t>(s.code.bytes()[at] | s.code.bytes()[at + 1] << 8);
    const std::string* name = image.name_at(to);
    return name == nullptr ? "?" : *name;
}

// The places a switch's table at `table` names: as long as they are in the function, and up to where code is known to be.
std::vector<std::uint32_t> table_of(const Segment& s, std::uint32_t table, std::uint32_t start, std::uint32_t end, const std::map<std::uint32_t, Step>& steps) {
    std::vector<std::uint32_t> out;
    const ByteView bytes = s.code.bytes();
    std::uint32_t code_from = end;
    for (std::uint32_t at = table; at + 1 < bytes.size() && at < std::max(code_from, table); at += 2) {
        const std::uint32_t to = bytes[at] | bytes[at + 1] << 8;
        if (to < start || to >= end || steps.contains(at)) break;
        if (to > table) code_from = std::min(code_from, to);
        out.push_back(to);
    }
    return out;
}

// Whether the call at `call` is the one that looks whether the stack has room: it follows the size of the locals in AX, before anything else is done.
bool is_stack_check(Segment& s, std::uint32_t start, std::uint32_t call) {
    std::string_view last;
    for (std::uint32_t at = start; at < call;) {
        const Insn* const i = s.at(at);
        if (i == nullptr) return false;
        last = plain_mnemonic(*i);
        const bool is_ax = !i->operands.empty() && i->operands[0].kind == OperandKind::Register && i->operands[0].reg == X86_REG_AX;
        const bool is_frame = last == "push" || last == "pop" || last == "mov" || last == "nop" || last == "inc" || (last == "xor" && is_ax);
        if (!is_frame || (last == "push" && i->operands[0].kind != OperandKind::Register)) return false;
        if (last == "mov" && (i->operands[0].kind != OperandKind::Register || i->operands[1].kind == OperandKind::Memory)) return false;
        at = static_cast<std::uint32_t>(i->end());
        if (at == call) return (last == "xor" || (last == "mov" && i->operands[1].kind == OperandKind::Immediate)) && is_ax;
    }
    return false;
}

Code code_of(Image& image, const SegOff& at) {
    Code out;
    out.start = at.off;
    Segment* const s = image.segment(at.seg);
    if (s == nullptr) {
        out.is_followed = false;
        return out;
    }
    const std::uint32_t end = image.end_of(at);
    const auto is_inside = [&](std::int64_t to) { return to >= at.off && to < end; };
    std::vector<std::uint32_t> left = {at.off};
    while (!left.empty()) {
        std::uint32_t p = left.back();
        left.pop_back();
        while (!out.steps.contains(p)) {
            const Insn* const i = is_inside(p) ? s->at(p) : nullptr;
            Step& step = out.steps[p];
            if (i == nullptr) {
                step.leaves = true;   // (into the function after it, or what is no instruction)
                break;
            }
            step.insn = i;
            const std::string_view m = plain_mnemonic(*i);
            const auto after = static_cast<std::uint32_t>(i->end());
            const auto near_name = [&](std::int64_t to) {
                const std::string* name = image.name_at({at.seg, static_cast<std::uint32_t>(to & 0xFFFF)});
                return name == nullptr ? std::string("?") : *name;
            };
            if (m == "ret" || m == "retf" || m == "iret" || m == "iretd" || m == "hlt") {
                step.leaves = true;
                break;
            }
            if (m == "call" || m == "lcall") {
                if (!is_stack_check(*s, at.off, p)) step.calls = !i->imm_first() ? std::string(kThroughPointer) : m == "call" ? near_name(i->first_imm()) : far_target(image, *s, *i);
            } else if (m == "jmp" || m == "ljmp" || i->in_group(desc::kGroupJump)) {
                const bool is_always = m == "jmp" || m == "ljmp";
                if (!is_always) step.next.push_back(after);
                if (m == "ljmp" || (i->imm_first() && !is_inside(i->first_imm() & 0xFFFF))) {
                    // (a function that ends by going to another one)
                    std::string to = m == "ljmp" ? (i->imm_first() ? far_target(image, *s, *i) : std::string(kThroughPointer)) : near_name(i->first_imm());
                    if (is_always) {
                        if (to != "?") step.calls = std::move(to);
                        step.leaves = true;
                    } else {
                        // (by a condition: a step of its own for what is done when it holds)
                        step.is_branch = true;
                        step.next.push_back(kBeyond + p);
                        Step& gone = out.steps[kBeyond + p];
                        if (to != "?") gone.calls = std::move(to);
                        gone.leaves = true;
                    }
                } else if (i->imm_first()) {
                    step.is_branch = !is_always;
                    step.next.push_back(static_cast<std::uint32_t>(i->first_imm() & 0xFFFF));
                } else {
                    const desc::Operand& o = i->operands.front();
                    if (o.kind == OperandKind::Memory && o.segment == X86_REG_CS) step.next = table_of(*s, static_cast<std::uint32_t>(o.disp & 0xFFFF), at.off, end, out.steps);
                    if (step.next.empty()) {
                        step.leaves = true;
                        out.is_followed = false;
                    }
                }
                left.insert(left.end(), step.next.begin(), step.next.end());
                break;
            }
            step.next.push_back(after);
            p = after;
        }
    }
    return out;
}

// --- what a function knows of its registers and locals ----------------------------------------------------------------

// 16 bits: a number, or a number more than one that is not known. Each of those has a number of its own as `base`.
struct Value {
    std::uint32_t base = 0;   // 0: `number` is all of it
    std::uint16_t number = 0;
    bool is_number() const { return base == 0; }
    auto operator<=>(const Value&) const = default;
};
constexpr Value number_of(std::int64_t n) { return {0, static_cast<std::uint16_t>(n)}; }
// (one of 8 bits as it would be with its sign: the order of two is the same then, taken with their signs and without)
constexpr Value byte_of(std::int64_t n) { return number_of(static_cast<std::int8_t>(n)); }

// A register (Capstone's number), the upper half of one of 32 bits, or a word or a byte of the frame (and its distance from BP).
using Place = std::int64_t;
constexpr Place kUpper = 1 << 12, kFrame = 1 << 20, kFrameBytes = 1 << 21;

// A word or a byte of other memory: the values of its segment, base and index, what is added to them, and how many bytes.
using Where = std::tuple<Value, Value, Value, std::int64_t, int>;

struct Known {
    std::map<Place, Value> values;
    std::map<Where, Value> memory;                         // what was put there, as long as nothing else was written
    std::map<std::uint32_t, std::uint16_t> bits;           // of a base: the bits it can have
    std::set<std::uint32_t> from_carry;                    // bases that are 0 or -1
    std::set<std::pair<std::uint32_t, std::uint16_t>> is_not;   // a base, and a number it is not
    std::set<std::pair<Value, Value>> one_not_zero;        // two of which one is not 0
    std::set<Place> pointed_to;                            // locals whose address was taken: a call can change what is there
    // The flags: of a comparison of `left` with `right`; or of whether both are 0, and so `both`.
    enum class Flags { Unknown, Compared, BothZero } flags = Flags::Unknown;
    Value left, right, both;
    auto operator<=>(const Known&) const = default;

    Value at(Place p) const {
        const auto known = values.find(p);
        return known != values.end() ? known->second : Value{static_cast<std::uint32_t>(p) | 0x80000000u, 0};
    }
    std::optional<Value> at(const Where& w) const {
        const auto known = memory.find(w);
        return known != memory.end() ? std::optional<Value>(known->second) : std::nullopt;
    }

    // A value that is not known, made by the instruction at `address`: what it was called the last time round is another.
    Value fresh(std::uint32_t address, std::uint32_t which = 0) { return made_again(address << 3 | which); }
    void put(Place p, const Value& v) {
        if (p > kFrame / 2 && p < kFrame + kFrame / 2)
            for (Place byte = p - kFrame + kFrameBytes; byte < p - kFrame + kFrameBytes + 2; ++byte) values[byte] = made_again(static_cast<std::uint32_t>(byte) | 0x10000000u);
        values[p] = v;
    }
    // Something was written to the word `p` of the frame.
    void lose(Place p) { put(p, made_again(static_cast<std::uint32_t>(p) | 0x10000000u)); }
    // A word that has one byte in common with what was written; its bytes are still what they were, each for itself.
    void lose_word(Place p) { values[p] = made_again(static_cast<std::uint32_t>(p) | 0x10000000u); }
    void lose_pointed() {
        memory.clear();
        for (const Place from : pointed_to)
            for (Place p = from; p < from + 4; ++p) lose(p);
    }
    // Only what is the same in `other` stays known: the counter of a loop is another number each time round.
    void keep_common(const Known& other) {
        std::vector<std::uint32_t> never_zero;
        for (auto& [place, value] : values) {
            const Value there = other.at(place);
            if (there == value) continue;
            const bool is_never_zero = same(value, {}) == false && other.same(there, {}) == false;
            value = {static_cast<std::uint32_t>(place) | 0x20000000u, 0};
            forget(value.base);
            if (is_never_zero) never_zero.push_back(value.base);
        }
        flags = Flags::Unknown;
        memory.clear();
        std::erase_if(is_not, [&](const auto& fact) { return other.same({fact.first, 0}, number_of(fact.second)) != false; });
        std::erase_if(bits, [&](const auto& fact) {
            const auto there = other.bits.find(fact.first);
            return there == other.bits.end() || there->second != fact.second;
        });
        std::erase_if(from_carry, [&](std::uint32_t base) { return !other.from_carry.contains(base); });
        std::erase_if(one_not_zero, [&](const auto& two) { return other.both_zero(two.first, two.second) != false; });
        pointed_to.insert(other.pointed_to.begin(), other.pointed_to.end());
        for (const std::uint32_t base : never_zero) is_not.insert({base, std::uint16_t{0}});
    }

    std::optional<bool> same(const Value& a, const Value& b) const {
        if (a.base == b.base) return a.number == b.number;
        if (a.is_number()) return same(b, a);
        if (!b.is_number()) return std::nullopt;
        const auto n = static_cast<std::uint16_t>(b.number - a.number);
        if (is_not.contains({a.base, n})) return false;
        if (const auto can = bits.find(a.base); can != bits.end() && (n & ~can->second) != 0) return false;
        return std::nullopt;
    }
    std::optional<bool> both_zero(const Value& a, const Value& b) const {
        const std::optional<bool> x = same(a, {}), y = same(b, {});
        if (x == false || y == false || one_not_zero.contains(std::minmax(a, b))) return false;
        return x && y ? std::optional<bool>(true) : std::nullopt;
    }
    void learn_same(const Value& a, const Value& b) {
        if (a.is_number() && !b.is_number()) return learn_same(b, a);
        if (a.is_number() || !b.is_number()) return;
        const std::uint32_t base = a.base;
        const auto n = static_cast<std::uint16_t>(b.number - a.number);
        const auto now = [&](const Value& v) { return v.base == base ? number_of(v.number + n) : v; };
        for (auto& [place, value] : values) value = now(value);
        // (a place that was not written yet is not in the list)
        if ((base & 0x80000000u) != 0) values.emplace(static_cast<Place>(base & 0x7FFFFFFFu), number_of(n));
        std::map<Where, Value> there;
        for (const auto& [where, value] : memory) {
            const auto& [segment, first, second, disp, size] = where;
            there[{now(segment), now(first), now(second), disp, size}] = now(value);
        }
        memory = std::move(there);
        left = now(left), right = now(right), both = now(both);
        std::vector<Value> not_zero;
        std::set<std::pair<Value, Value>> pairs;
        for (const auto& [x, y] : one_not_zero) {
            const Value v = now(x), w = now(y);
            if (v == Value{}) not_zero.push_back(w);
            else if (w == Value{}) not_zero.push_back(v);
            else if (!v.is_number() && !w.is_number()) pairs.insert(std::minmax(v, w));
        }
        one_not_zero = std::move(pairs);
        for (const Value& v : not_zero) learn_other(v, {});
    }
    void learn_other(const Value& a, const Value& b) {
        if (a.is_number() && !b.is_number()) return learn_other(b, a);
        if (!a.is_number() && b.is_number()) is_not.insert({a.base, static_cast<std::uint16_t>(b.number - a.number)});
    }

private:
    Value made_again(std::uint32_t base) {
        for (auto& [place, value] : values)
            if (value.base == base) {
                value = {static_cast<std::uint32_t>(place) | 0x40000000u, 0};
                forget(value.base);
            }
        forget(base);
        return {base, 0};
    }
    void forget(std::uint32_t base) {
        std::erase_if(memory, [&](const auto& known) {
            const auto& [segment, first, second, disp, size] = known.first;
            return known.second.base == base || segment.base == base || first.base == base || second.base == base;
        });
        std::erase_if(is_not, [&](const auto& fact) { return fact.first == base; });
        std::erase_if(one_not_zero, [&](const auto& two) { return two.first.base == base || two.second.base == base; });
        bits.erase(base);
        from_carry.erase(base);
        if (left.base == base || right.base == base || both.base == base) flags = Flags::Unknown;
    }
};

// The register of 16 bits that `reg` is, or is a part of, or has as its lower half; 0: none whose value is followed.
std::uint32_t word_register(std::uint32_t reg) {
    switch (reg) {
        case X86_REG_AX: case X86_REG_AL: case X86_REG_AH: case X86_REG_EAX: return X86_REG_AX;
        case X86_REG_BX: case X86_REG_BL: case X86_REG_BH: case X86_REG_EBX: return X86_REG_BX;
        case X86_REG_CX: case X86_REG_CL: case X86_REG_CH: case X86_REG_ECX: return X86_REG_CX;
        case X86_REG_DX: case X86_REG_DL: case X86_REG_DH: case X86_REG_EDX: return X86_REG_DX;
        case X86_REG_SI: case X86_REG_ESI: return X86_REG_SI;
        case X86_REG_DI: case X86_REG_EDI: return X86_REG_DI;
        case X86_REG_ES: return X86_REG_ES;
        case X86_REG_DS: return X86_REG_DS;
        default: return 0;
    }
}
bool is_high_byte(std::uint32_t reg) { return reg == X86_REG_AH || reg == X86_REG_BH || reg == X86_REG_CH || reg == X86_REG_DH; }
bool is_register(const desc::Operand& o) { return o.kind == OperandKind::Register; }

// One instruction, carried out on what is known.
class Doing {
public:
    Doing(const Insn& i, const Segment& s, Known& k) : i_(i), k_(k), m_(plain_mnemonic(i)), address_(static_cast<std::uint32_t>(i.address)), n_(i.operands.size()) {
        const auto f = s.fixups.lower_bound(address_);
        is_fixed_up_ = f != s.fixups.end() && f->first < i.end();
    }

    void run() {
        if (i_.in_group(desc::kGroupJump) || m_ == "push" || m_ == "nop") return;
        if (i_.in_group(desc::kGroupCall) || i_.in_group(desc::kGroupInt)) {
            for (const std::uint32_t reg : {X86_REG_AX, X86_REG_BX, X86_REG_CX, X86_REG_DX, X86_REG_ES}) lose_register(reg);
            k_.lose_pointed();
            k_.flags = Known::Flags::Unknown;
            return;
        }
        if (n_ == 2 ? two() : one()) return;
        // Any other: what it writes is not known, nor are the flags.
        if (m_ != "pop" && m_ != "les" && m_ != "lds" && m_ != "cwde" && m_ != "cwd" && m_ != "cdq" && m_ != "cbw" && !m_.starts_with("mov") && m_ != "xchg" && m_ != "enter" && m_ != "leave" && m_ != "not")
            k_.flags = Known::Flags::Unknown;
        for (const std::uint16_t reg : i_.regs_write) lose_register(reg);
        for (std::size_t o = 0; o < n_; ++o)
            if (o == 0 || m_ == "xchg") write(i_.operands[o], std::nullopt);
    }

private:
    static std::optional<Place> frame(const desc::Operand& o) {
        if (o.kind != OperandKind::Memory || o.base != X86_REG_BP || o.index != X86_REG_INVALID || (o.segment != X86_REG_INVALID && o.segment != X86_REG_SS)) return std::nullopt;
        return (o.size == 1 ? kFrameBytes : kFrame) + o.disp;
    }
    // A byte of the frame that is known, as itself or as a half of a word.
    std::optional<std::uint8_t> byte_in_frame(const desc::Operand& o) const {
        const std::optional<Place> p = frame(o);
        if (!p) return std::nullopt;
        const Place word = *p - kFrameBytes + kFrame;
        const Value itself = k_.at(*p), lower = k_.at(word), upper = k_.at(word - 1);
        if (itself.is_number()) return static_cast<std::uint8_t>(itself.number);
        if (lower.is_number()) return static_cast<std::uint8_t>(lower.number);
        if (upper.is_number()) return static_cast<std::uint8_t>(upper.number >> 8);
        return std::nullopt;
    }
    Where where(const desc::Operand& o, std::int64_t more) const {
        const auto value = [&](std::uint32_t reg) { return reg == X86_REG_INVALID ? Value{} : k_.at(static_cast<Place>(word_register(reg) != 0 ? word_register(reg) : reg)); };
        const std::uint32_t segment = o.segment != X86_REG_INVALID ? o.segment : o.base == X86_REG_BP ? X86_REG_SS : X86_REG_DS;
        return {value(segment), value(o.base), value(o.index), o.disp + more, o.size == 1 ? 1 : 2};
    }
    // The value of an operand of 8 or 16 bits, or of the lower (0) or upper (1) half of one of 32; nullopt: nothing is known of it.
    std::optional<Value> read(const desc::Operand& o, int half = 0) const {
        if (o.kind == OperandKind::Immediate) return i_.operands[0].size == 1 ? byte_of(o.imm) : number_of(o.imm >> 16 * half);
        if (is_register(o)) {
            const std::uint32_t reg = word_register(o.reg);
            return reg != 0 && o.size != 1 ? std::optional<Value>(k_.at(half * kUpper + reg)) : std::nullopt;
        }
        if (const std::optional<Place> p = frame(o)) return k_.at(*p + 2 * half);
        return o.kind == OperandKind::Memory ? k_.at(where(o, 2 * half)) : std::nullopt;
    }
    void lose_register(std::uint32_t reg) {
        const std::uint32_t word = word_register(reg);
        if (word == 0) return;
        k_.put(word, k_.fresh(address_, ++made_ & 7));
        if (reg != word) k_.put(kUpper + word, k_.fresh(address_, ++made_ & 7));
    }
    // Puts `v` (and `upper`) in the operand; nullopt: a value that is not known.
    void write(const desc::Operand& o, std::optional<Value> v, std::optional<Value> upper = std::nullopt) {
        if (is_register(o)) {
            const std::uint32_t word = word_register(o.reg);
            if (word == 0) return;
            if (o.size == 1) return k_.put(word, k_.fresh(address_, ++made_ & 7));
            const Value low = v ? *v : k_.fresh(address_, ++made_ & 7);
            k_.put(word, low);
            if (o.size == 4) k_.put(kUpper + word, upper ? *upper : k_.fresh(address_, ++made_ & 7));
        } else if (const std::optional<Place> p = frame(o)) {
            if (o.size == 1) {
                k_.lose(*p - kFrameBytes + kFrame - 1);
                k_.lose(*p - kFrameBytes + kFrame);
                if (v) k_.put(*p, *v);
                return;
            }
            for (Place part = 0; part < static_cast<Place>(o.size); part += 2) k_.lose(*p + part);
            k_.lose_word(*p - 1);
            k_.lose_word(*p + static_cast<Place>(o.size) - 1);
            if (v) k_.put(*p, *v);
            if (upper) k_.put(*p + 2, *upper);
        } else if (o.kind == OperandKind::Memory) {
            // (it may be any other place that was known, and any local a pointer goes to)
            const Where low = where(o, 0), high = where(o, 2);
            k_.lose_pointed();
            if (v) k_.memory[low] = *v;
            if (upper) k_.memory[high] = *upper;
        }
    }
    void compared(const Value& a, const Value& b) {
        k_.flags = Known::Flags::Compared;
        k_.left = a, k_.right = b;
    }
    void zero_when(const Value& a, const Value& b, const Value& both) {
        k_.flags = Known::Flags::BothZero;
        k_.left = a, k_.right = b, k_.both = both;
    }
    Value with_bits(std::uint16_t bits) {
        const Value made = k_.fresh(address_, ++made_ & 7);
        k_.bits[made.base] = bits;
        return made;
    }
    std::uint16_t bits_of(const Value& v) const {
        if (v.is_number()) return v.number;
        const auto known = v.number == 0 ? k_.bits.find(v.base) : k_.bits.end();
        return known != k_.bits.end() ? known->second : std::uint16_t{0xFFFF};
    }

    // Those that are understood: true.
    bool one() {
        if (m_ == "cwd") {
            const Value v = k_.at(X86_REG_AX);
            if (!v.is_number()) return false;
            k_.put(X86_REG_DX, number_of((v.number & 0x8000) != 0 ? -1 : 0));
            return true;
        }
        if (n_ != 1 || i_.operands[0].size != 2) return false;
        const desc::Operand& o = i_.operands[0];
        const std::optional<Value> v = read(o);
        if ((m_ == "inc" || m_ == "dec") && v) {
            const Value made{v->base, static_cast<std::uint16_t>(v->number + (m_ == "inc" ? 1 : -1))};
            write(o, made);
            zero_when(made, made, made);
            return true;
        }
        if (m_ == "neg" && v && v->number == 0 && k_.from_carry.contains(v->base)) {
            const Value made = with_bits(1);
            write(o, made);
            compared(made, {});
            return true;
        }
        return false;
    }

    bool two() {
        const desc::Operand &to = i_.operands[0], &from = i_.operands[1];
        const bool is_same = is_register(to) && is_register(from) && to.reg == from.reg;
        const bool is_wide = to.size == 4;
        if (m_ == "mov" && to.size == from.size) {
            // (a number the loader puts there: a segment, which is never 0, or a place in one)
            if (is_fixed_up_ && from.kind == OperandKind::Immediate) {
                const Value made = k_.fresh(address_, ++made_ & 7);
                k_.is_not.insert({made.base, std::uint16_t{0}});
                write(to, to.size == 2 ? std::optional<Value>(made) : std::nullopt);
            } else {
                const std::optional<Value> low = read(from), high = is_wide ? read(from, 1) : std::nullopt;
                write(to, low, high);
            }
            return true;
        }
        if (m_ == "mov" && from.kind == OperandKind::Immediate) {
            write(to, is_fixed_up_ ? std::nullopt : read(from), is_wide && !is_fixed_up_ ? read(from, 1) : std::nullopt);
            return true;
        }
        if ((m_ == "les" || m_ == "lds") && frame(from)) {
            const Place p = kFrame + from.disp;
            const Value offset = k_.at(p), segment = k_.at(p + 2);
            write(to, offset);
            k_.put(m_ == "les" ? X86_REG_ES : X86_REG_DS, segment);
            return true;
        }
        if (m_ == "lea") {
            if (const std::optional<Place> p = frame(from)) k_.pointed_to.insert(kFrame + from.disp);
            return false;
        }
        if (m_ == "movzx" && is_register(to) && from.size == 1) {
            write(to, with_bits(0xFF), Value{});
            return true;
        }
        const std::optional<Value> a = read(to), b = read(from);
        if (m_ == "cmp") {
            k_.flags = Known::Flags::Unknown;
            const std::optional<Value> high = is_wide ? read(to, 1) : std::nullopt;
            if (!is_wide && a && b) compared(*a, *b);
            else if (is_wide && a && high && from.kind == OperandKind::Immediate && from.imm == 0) zero_when(*a, *high, k_.fresh(address_));
            return true;
        }
        const bool is_or_itself = is_same && (m_ == "or" || m_ == "test" || m_ == "and");
        if (is_or_itself && to.size != 1) {
            if (!a) return false;
            if (is_wide) zero_when(*a, *read(to, 1), k_.fresh(address_));
            else compared(*a, {});
            return true;
        }
        if (is_same && (m_ == "xor" || m_ == "sub")) {
            if (to.size != 1) {
                write(to, Value{}, Value{});
            } else {
                const std::uint32_t reg = word_register(to.reg);
                const Value was = k_.at(static_cast<Place>(reg));
                const std::uint16_t stays = is_high_byte(to.reg) ? 0x00FF : 0xFF00;
                k_.put(reg, was.is_number() ? number_of(was.number & stays) : with_bits(bits_of(was) & stays));
            }
            compared({}, {});
            return true;
        }
        if (is_same && m_ == "sbb" && to.size == 2) {
            const Value made = k_.fresh(address_, ++made_ & 7);
            k_.from_carry.insert(made.base);
            write(to, made);
            k_.flags = Known::Flags::Unknown;
            return true;
        }
        if (m_ == "test" || m_ == "and") {
            if (from.kind != OperandKind::Immediate || is_wide) return m_ == "test" ? forget_flags() : false;
            if (to.size == 1 && !is_register(to)) {
                if (m_ != "test") return false;
                if (const std::optional<std::uint8_t> byte = byte_in_frame(to)) compared(number_of(*byte & from.imm), {});
                else forget_flags();
                return true;
            }
            std::optional<Value> v = a;
            auto mask = static_cast<std::uint16_t>(from.imm);
            if (to.size == 1) {
                const std::uint32_t reg = word_register(to.reg);
                if (reg == 0) return false;
                v = k_.at(static_cast<Place>(reg));
                mask = static_cast<std::uint16_t>(is_high_byte(to.reg) ? (from.imm & 0xFF) << 8 : from.imm & 0xFF);
            }
            const std::uint16_t can = v ? bits_of(*v) : std::uint16_t{0xFFFF};
            if (m_ == "test") {
                if (v && v->is_number()) compared(number_of(v->number & mask), {});
                else if ((can & mask) == 0) compared({}, {});
                else forget_flags();
                return true;
            }
            const auto stays = static_cast<std::uint16_t>(to.size == 2 ? mask : mask | (is_high_byte(to.reg) ? 0x00FF : 0xFF00));
            const Value made = v && v->is_number() ? number_of(v->number & stays) : (can & stays) == 0 ? Value{} : with_bits(can & stays);
            if (to.size == 2) write(to, made);
            else k_.put(word_register(to.reg), made);
            if (to.size == 2) compared(made, {});
            else forget_flags();
            return true;
        }
        if (to.size != 2 || !a || !b) return false;
        if (m_ == "or") {
            if (a->is_number() && b->is_number()) {
                const Value made = number_of(a->number | b->number);
                write(to, made);
                compared(made, {});
            } else if (*a == *b) {
                compared(*a, {});
            } else {
                const Value made = k_.fresh(address_, ++made_ & 7);
                write(to, made);
                zero_when(*a, *b, made);
            }
            return true;
        }
        if ((m_ == "add" || m_ == "sub") && b->is_number()) {
            const Value made{a->base, static_cast<std::uint16_t>(m_ == "add" ? a->number + b->number : a->number - b->number)};
            write(to, made);
            if (m_ == "sub") compared(*a, *b);
            else zero_when(made, made, made);
            return true;
        }
        return false;
    }
    bool forget_flags() {
        k_.flags = Known::Flags::Unknown;
        return true;
    }

    const Insn& i_;
    Known& k_;
    std::string_view m_;
    std::uint32_t address_;
    std::size_t n_;
    bool is_fixed_up_ = false;
    std::uint32_t made_ = 0;
};

// Whether the jump is taken, when that is known.
std::optional<bool> is_taken(std::string_view m, const Known& k) {
    if (k.flags == Known::Flags::Unknown) return std::nullopt;
    if (m == "je" || m == "jne") {
        const std::optional<bool> same = k.flags == Known::Flags::Compared ? k.same(k.left, k.right) : k.both_zero(k.left, k.right);
        return same ? std::optional<bool>(*same == (m == "je")) : std::nullopt;
    }
    if (k.flags != Known::Flags::Compared || !k.left.is_number() || !k.right.is_number()) return std::nullopt;
    const std::uint16_t a = k.left.number, b = k.right.number;
    const auto x = static_cast<std::int16_t>(a), y = static_cast<std::int16_t>(b);
    if (m == "jb") return a < b;
    if (m == "jae") return a >= b;
    if (m == "jbe") return a <= b;
    if (m == "ja") return a > b;
    if (m == "jl") return x < y;
    if (m == "jge") return x >= y;
    if (m == "jle") return x <= y;
    if (m == "jg") return x > y;
    return std::nullopt;
}

// What is known once the jump was taken or not.
void learn(std::string_view m, bool is_taken_now, Known& k) {
    if ((m != "je" && m != "jne") || k.flags == Known::Flags::Unknown) return;
    const bool is_same = (m == "je") == is_taken_now;
    if (k.flags == Known::Flags::Compared) {
        if (is_same) k.learn_same(k.left, k.right);
        else k.learn_other(k.left, k.right);
        return;
    }
    if (is_same) {
        // (each may be told by what the one before it was)
        k.learn_same(k.left, {});
        k.learn_same(k.right, {});
        k.learn_same(k.both, {});
        return;
    }
    k.learn_other(k.both, {});
    if (k.left == k.right || k.right == Value{}) k.learn_other(k.left, {});
    else if (k.left == Value{}) k.learn_other(k.right, {});
    else if (!k.left.is_number() && !k.right.is_number()) k.one_not_zero.insert(std::minmax(k.left, k.right));
}

// --- the orders -----------------------------------------------------------------------------------------------------

using Order = std::pair<std::string, std::string>;

struct Orders {
    std::set<Order> orders;
    std::set<std::string> calls;
};

// Which call can come directly after which. Calls that `counts` does not take are gone past. `s`: with what the function knows of its values.
template <class Counts>
Orders orders_of(const Code& code, const Segment* s, const Counts& counts) {
    struct At {
        std::uint32_t place;
        std::string last;
        Known known;
        auto operator<=>(const At&) const = default;
    };
    constexpr std::size_t kStates = 24;   // of one place after one call: with more, only what all of them have is known there
    struct States {
        std::size_t many = 0;
        Known common;
    };
    Orders out;
    std::set<At> seen;
    std::map<std::pair<std::uint32_t, std::string>, States> states;
    std::deque<At> left = {{code.start, std::string(kStart), {}}};
    while (!left.empty()) {
        At at = std::move(left.front());
        left.pop_front();
        for (;;) {
            const auto found = code.steps.find(at.place);
            if (found == code.steps.end()) break;
            const Step& step = found->second;
            if (!step.calls.empty() && step.calls != "?" && counts(step.calls)) {
                out.orders.insert({at.last, step.calls});
                out.calls.insert(step.calls);
                at.last = step.calls;
            }
            if (step.leaves) out.orders.insert({at.last, std::string(kEnd)});
            if (step.next.empty()) break;
            if (s != nullptr && step.insn != nullptr) Doing(*step.insn, *s, at.known).run();
            if (step.next.size() == 1 && !step.is_branch && !step.insn->in_group(desc::kGroupJump)) {
                at.place = step.next.front();
                continue;
            }
            const std::string_view m = step.insn == nullptr ? std::string_view() : plain_mnemonic(*step.insn);
            const std::optional<bool> taken = s != nullptr && step.is_branch ? is_taken(m, at.known) : std::nullopt;
            for (std::size_t j = 0; j < step.next.size(); ++j) {
                if (taken && *taken != (j == 1)) continue;
                At there{step.next[j], at.last, at.known};
                if (s != nullptr && step.is_branch) learn(m, j == 1, there.known);
                States& known_there = states[{there.place, there.last}];
                if (known_there.many == 0) {
                    known_there.common = there.known;
                } else if (!seen.contains(there)) {
                    known_there.common.keep_common(there.known);
                    if (known_there.many >= kStates) there.known = known_there.common;
                }
                if (!seen.insert(there).second) continue;
                ++known_there.many;
                left.push_back(std::move(there));
            }
            break;
        }
    }
    return out;
}

// How often it calls `name`.
std::size_t calls_to(const Code& code, const std::string& name) {
    return static_cast<std::size_t>(std::ranges::count_if(code.steps, [&](const auto& step) { return step.second.calls == name; }));
}

std::set<std::string> calls_of(const Code& code) {
    std::set<std::string> out;
    for (const auto& [at, step] : code.steps)
        if (!step.calls.empty() && step.calls != "?") out.insert(step.calls);
    return out;
}

// The first instruction from which neither a way out nor a call is reached.
std::optional<std::uint32_t> without_a_way_out(const Code& code) {
    std::map<std::uint32_t, std::vector<std::uint32_t>> before;
    std::set<std::uint32_t> good;
    std::vector<std::uint32_t> left;
    for (const auto& [at, step] : code.steps) {
        for (const std::uint32_t to : step.next) before[to].push_back(at);
        const bool ends = step.leaves || !step.calls.empty() || (step.insn != nullptr && step.insn->in_group(desc::kGroupInt));
        if (ends && good.insert(at).second) left.push_back(at);
    }
    while (!left.empty()) {
        const std::uint32_t at = left.back();
        left.pop_back();
        for (const std::uint32_t from : before[at])
            if (good.insert(from).second) left.push_back(from);
    }
    for (const auto& [at, step] : code.steps)
        if (!good.contains(at)) return at;
    return std::nullopt;
}

}  // namespace

Compared compare(const ne::Module& original, const ne::Module& ours, std::span<const Function> functions) {
    Image was(original), is(ours);
    for (const Function& f : functions) {
        was.name(f.original, f.name);
        is.name(f.ours, *was.name_at(f.original));   // (two names of one function are one)
    }
    Compared out;
    for (const Function& f : functions) {
        if (!f.is_compared) continue;
        ++out.functions;
        const Code a = code_of(was, f.original), b = code_of(is, f.ours);
        if (const std::optional<std::uint32_t> at = without_a_way_out(b); at && !without_a_way_out(a))
            out.findings.push_back({f.name, Finding::Kind::NoWayOut, std::format("goes round for ever at {}:{:04X}, and calls nothing there", f.ours.seg, *at)});
        if (!a.is_followed || !b.is_followed) {
            out.not_followed.push_back(f.name);
            continue;
        }
        const auto all = [](const std::string&) { return true; };
        const std::set<std::string> there = calls_of(b);
        std::set<std::string> here = calls_of(a);
        // (what a function knows of its values is worked out only where the instructions alone show a difference: it takes a hundred times as long)
        const Segment* const s = was.segment(f.original.seg);
        if (!std::ranges::includes(there, here)) {
            here = orders_of(a, s, all).calls;
            for (const std::string& call : here)
                if (!there.contains(call) && call != *was.name_at(f.original))   // (itself: a last call to itself is a jump to its start)
                    out.findings.push_back({f.name, Finding::Kind::LostCall, "never calls " + call});
        }
        // (a last call to itself is a jump to its start in ours: what comes after what is another)
        if (calls_to(a, *was.name_at(f.original)) > calls_to(b, *was.name_at(f.original))) continue;
        // (by the calls both have: another way to do the same, a helper's call for instructions, is no other order)
        const auto both = [&](const std::string& call) { return here.contains(call) && there.contains(call); };
        const std::set<Order> can = orders_of(b, nullptr, both).orders;
        if (std::ranges::includes(can, orders_of(a, nullptr, both).orders)) continue;
        std::vector<std::string> lost;
        for (const Order& order : orders_of(a, s, both).orders)
            if (!can.contains(order)) lost.push_back(std::format("{} after {}", order.second, order.first));
        if (!lost.empty()) out.findings.push_back({f.name, Finding::Kind::LostOrder, "never " + text::join(lost, ", or ")});
    }
    return out;
}

std::string text_of(const Finding& finding) { return finding.function + ": " + finding.what; }

std::map<std::string, SegOff> places_in_map(std::string_view map_text) {
    // 0005:0b0c*     _sub_5_6E34      (a star or a plus: only its object uses it, or none does)
    static const Regex line(R"(^([0-9a-fA-F]{4}):([0-9a-fA-F]{4})[*+]?[ \t]+(\S+)[ \t\r]*$)", RegexFlags::Multiline);
    std::map<std::string, SegOff> out;
    line.for_each_match(map_text, [&](const RegexMatch& m) {
        const SegOff at{text::parse_int<std::uint32_t>(m.group(1), 16).value_or(0), text::parse_int<std::uint32_t>(m.group(2), 16).value_or(0)};
        if (at.seg != 0) out.emplace(m.group(3), at);
        return true;
    });
    return out;
}

std::vector<std::string> report_lines(const Compared& compared) {
    std::vector<std::string> out;
    if (!compared.error.empty()) out.push_back("  calls       NOT COMPARED: " + compared.error);
    if (!compared.findings.empty()) {
        constexpr std::size_t kNamed = 40;
        std::set<std::string> functions;
        for (const Finding& f : compared.findings) functions.insert(f.function);
        std::string text = std::format("  calls       {} functions from C NOT WHOLLY CHECKED: read whole, and not only where they were run, they cannot call what the original calls, or not in "
                                       "its order", functions.size());
        for (std::size_t i = 0; i < std::min(kNamed, compared.findings.size()); ++i) text += "\n              " + text_of(compared.findings[i]).substr(0, 200);
        if (compared.findings.size() > kNamed) text += std::format("\n              and {} more", compared.findings.size() - kNamed);
        out.push_back(std::move(text));
    }
    if (!compared.not_followed.empty())
        out.push_back(std::format("  calls       of {} functions from C not compared (a jump through a table or a pointer that is not followed): {}", compared.not_followed.size(),
                                  text::join(compared.not_followed, ", ")));
    return out;
}

}  // namespace cb::build::calls_compared
