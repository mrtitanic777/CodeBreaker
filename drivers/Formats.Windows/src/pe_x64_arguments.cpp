#include "formats/pe_x64_arguments.hpp"

#include <algorithm>
#include <bit>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/capstone_api.hpp"
#include "formats/pe_x64_flow.hpp"

namespace cb::formats::pe_x64_arguments {

namespace {

namespace cs = cb::disasm::capstone;

constexpr int kRegisters = 6;                  // those of either convention: RCX, RDX, R8, R9, RDI, RSI, in this order here
constexpr int kWindows = 4;                    // ... the first of them Windows'
constexpr std::uint8_t kRdx = 1 << 1;
constexpr std::array<std::size_t, 6> kSystemV = {4, 5, 1, 0, 2, 3};   // System V's arguments among them
constexpr int kFloating = 8;
constexpr int kSlots = 12;                     // stack arguments followed: the fifth to the sixteenth
constexpr std::size_t kMostInstructions = 200'000;

// An argument register as an operand names it: which one, and which of its bytes.
struct Named {
    int index = -1;
    bool floating = false;
    std::uint8_t bytes = 0;   // a bit for each byte of the 64-bit register
};

// A register a compiler keeps a result in until it returns it (RBX, R12 to R15): a bit for it, and how many of its bytes the name writes. Nothing for another.
struct Kept {
    std::uint8_t bit = 0;
    int bytes = 0;
};
Kept kept(unsigned reg) {
    static constexpr std::array<std::array<unsigned, 4>, 5> kNames = {{{X86_REG_BL, X86_REG_BX, X86_REG_EBX, X86_REG_RBX}, {X86_REG_R12B, X86_REG_R12W, X86_REG_R12D, X86_REG_R12},
                                                                       {X86_REG_R13B, X86_REG_R13W, X86_REG_R13D, X86_REG_R13}, {X86_REG_R14B, X86_REG_R14W, X86_REG_R14D, X86_REG_R14},
                                                                       {X86_REG_R15B, X86_REG_R15W, X86_REG_R15D, X86_REG_R15}}};
    for (std::size_t k = 0; k < kNames.size(); ++k)
        for (std::size_t n = 0; n < kNames[k].size(); ++n)
            if (kNames[k][n] == reg) return {static_cast<std::uint8_t>(1u << k), 1 << n};
    return {};
}

Named named(unsigned reg) {
    switch (reg) {
    case X86_REG_RCX: return {0, false, 0xFF};
    case X86_REG_ECX: return {0, false, 0x0F};
    case X86_REG_CX: return {0, false, 0x03};
    case X86_REG_CL: return {0, false, 0x01};
    case X86_REG_CH: return {0, false, 0x02};
    case X86_REG_RDX: return {1, false, 0xFF};
    case X86_REG_EDX: return {1, false, 0x0F};
    case X86_REG_DX: return {1, false, 0x03};
    case X86_REG_DL: return {1, false, 0x01};
    case X86_REG_DH: return {1, false, 0x02};
    case X86_REG_R8: return {2, false, 0xFF};
    case X86_REG_R8D: return {2, false, 0x0F};
    case X86_REG_R8W: return {2, false, 0x03};
    case X86_REG_R8B: return {2, false, 0x01};
    case X86_REG_R9: return {3, false, 0xFF};
    case X86_REG_R9D: return {3, false, 0x0F};
    case X86_REG_R9W: return {3, false, 0x03};
    case X86_REG_R9B: return {3, false, 0x01};
    case X86_REG_RDI: return {4, false, 0xFF};
    case X86_REG_EDI: return {4, false, 0x0F};
    case X86_REG_DI: return {4, false, 0x03};
    case X86_REG_DIL: return {4, false, 0x01};
    case X86_REG_RSI: return {5, false, 0xFF};
    case X86_REG_ESI: return {5, false, 0x0F};
    case X86_REG_SI: return {5, false, 0x03};
    case X86_REG_SIL: return {5, false, 0x01};
    default: break;
    }
    if (reg >= X86_REG_XMM0 && reg <= X86_REG_XMM7) return {static_cast<int>(reg - X86_REG_XMM0), true, 0xFF};
    if (reg >= X86_REG_YMM0 && reg <= X86_REG_YMM7) return {static_cast<int>(reg - X86_REG_YMM0), true, 0xFF};
    return {};
}

// RAX, R10 and R11, which pass nothing between C functions: a bit each, 0 for any other register.
std::uint8_t scratch_bit(unsigned reg) {
    switch (reg) {
    case X86_REG_RAX: case X86_REG_EAX: case X86_REG_AX: case X86_REG_AL: return 1;
    case X86_REG_R10: case X86_REG_R10D: case X86_REG_R10W: case X86_REG_R10B: return 2;
    case X86_REG_R11: case X86_REG_R11D: case X86_REG_R11W: case X86_REG_R11B: return 4;
    default: return 0;
    }
}

// The size that holds the highest byte of `bytes`.
std::uint8_t width_of(std::uint8_t bytes) {
    const int n = std::bit_width(static_cast<unsigned>(bytes));
    return static_cast<std::uint8_t>(n == 0 ? 0 : n <= 1 ? 1 : n <= 2 ? 2 : n <= 4 ? 4 : 8);
}

constexpr std::size_t kMostCalls = 8;
constexpr std::uint8_t kRax = 1;   // (of scratch_bit())

// What is known before an instruction. Paths that meet are joined: a register may still hold the caller's value if it does on one of them.
struct State {
    std::array<std::uint8_t, kRegisters> integer{};   // the bytes that may still be the caller's
    std::uint8_t floating = 0;                        // a bit for each of XMM0 to XMM7
    std::uint16_t stack = 0;                          // a bit for each stack argument not written over
    std::uint8_t scratch = 0;                         // RAX, R10, R11: a bit for each not written yet
    std::uint8_t spent = 0;                           // a bit for each integer register that may hold what a call left there
    std::uint8_t spent_floating = 0;                  // ... and for each of XMM0 to XMM7
    std::uint8_t written = 0;                         // a bit for each integer register written over on some path
    std::uint8_t consumed = 0;                        // a bit for each integer register read here since it was last written, on every path
    std::uint8_t consumed_floating = 0;               // ... and for each of XMM0 to XMM7
    std::uint16_t handed = 0;                         // a bit for each stack argument of the next call stored since the last one, on every path
    std::uint8_t result = 0;                          // the low bytes of RAX set so far
    bool zero_above = false;                          // RAX was last written as EAX, on every path
    std::uint8_t low_only = 0;                        // a bit for each Kept of which only the low byte was given a value last, on some path
    std::uint8_t cleared = 0;                         // ... and for each that was 0 before its low byte was written, on every path
    bool high = false;                                // RDX was set by an instruction that names it, and not read since, on every path
    std::vector<std::uint32_t> calls;                 // the calls that may have left what RDX holds (while `spent` says one did)
    std::vector<std::uint32_t> gave;                  // ... and those whose result RAX may still hold
    std::vector<std::uint32_t> gave_float;            // ... and XMM0
    bool first = true;                                // no jump yet: still the instructions the function begins with
    bool value = false;                               // XMM0 was given something here that was not stored whole since, on some path
    std::optional<std::int64_t> rsp, rbp, rax;        // less the value of RSP at the entry, where known (RAX: `mov rax, rsp` before the prologue)

    bool join(const State& o) {
        const State before = *this;
        for (int k = 0; k < kRegisters; ++k) integer[static_cast<std::size_t>(k)] |= o.integer[static_cast<std::size_t>(k)];
        floating |= o.floating;
        stack |= o.stack;
        scratch |= o.scratch;
        result = std::min(result, o.result);
        spent |= o.spent;
        spent_floating |= o.spent_floating;
        written |= o.written;
        consumed &= o.consumed;
        consumed_floating &= o.consumed_floating;
        handed &= o.handed;
        high = high && o.high;
        low_only |= o.low_only;
        cleared &= o.cleared;
        zero_above = zero_above && o.zero_above;
        const auto add = [](std::vector<std::uint32_t>& to, const std::vector<std::uint32_t>& from) {
            for (const std::uint32_t c : from)
                if (std::ranges::find(to, c) == to.end() && to.size() < kMostCalls) to.push_back(c);
        };
        add(calls, o.calls);
        add(gave, o.gave);
        add(gave_float, o.gave_float);
        value = value || o.value;
        first = first && o.first;
        if (rsp != o.rsp) rsp.reset();
        if (rbp != o.rbp) rbp.reset();
        if (rax != o.rax) rax.reset();
        return !(before == *this);
    }
    friend bool operator==(const State&, const State&) = default;
};

// A call of another function, or a jump to one: what may still be this function's own arguments there.
struct Site {
    std::uint32_t callee = 0;
    std::array<std::uint8_t, kRegisters> integer{};
    std::uint8_t floating = 0;
    std::uint8_t spent = 0;
    std::uint8_t written = 0;
    std::uint16_t handed = 0;
    bool jump = false;
    std::uint16_t stack = 0;      // (a jump with the stack as the caller left it: its stack arguments are the callee's)
    std::uint32_t at = 0;         // the call's own address
    std::uint8_t spent_floating = 0;
    std::uint8_t consumed = 0;
    std::uint8_t consumed_floating = 0;
    std::vector<std::uint32_t> high_of;   // the calls one of which left what is in RDX here
    bool second_word = false;     // ... and RDX is the second word of their result: as good an argument as any (find_pairs)
};

// An argument of a Windows function is in one register of two, by its number: where it reads the integer one, what the floating-point one of that number holds
// is nobody's (a vector register partly set, then worked with whole).
void one_of_each_number(Arguments& a) {
    if (a.convention != Convention::Windows) return;
    for (std::size_t k = 0; k < kWindows; ++k)
        if (a.integer[k] != 0) a.floating[k] = 0, a.maybe_floating &= static_cast<std::uint8_t>(~(1u << k));
}

struct Function {
    Arguments own;                // (its `integer` in this file's order until read() gives it out)
    bool system_call = false;
    bool saves = false;           // it pushes RDI or RSI as its caller left it: they are its caller's to have back, as Windows' convention says
    std::uint8_t unlikely = 0, unlikely_floating = 0;   // registers most of its calls leave out: none of its arguments, unless it is seen to read them
    std::vector<Site> sites;
    std::set<std::uint32_t> through_pointers;   // the calls it makes of what no instruction names
    std::set<std::uint32_t> high_read;          // the calls after which it reads what they left in RDX
    std::set<std::uint32_t> high_returned;      // ... and those whose RDX it may return with
    std::optional<bool> zero_above;             // RAX was last written as EAX at every return seen so far
    std::set<std::uint32_t> result_read;        // the calls whose result (RAX) it reads
    std::set<std::uint32_t> result_kept;        // ... and those after which it only puts RAX by, on its own stack
    std::set<std::uint32_t> result_returned;    // ... and those whose result it may return with
    std::map<std::uint32_t, std::uint8_t> float_read;   // the same of XMM0, with the fewest bytes it reads at once
    std::set<std::uint32_t> float_returned;
    std::size_t dropped = 0;                    // how many calls of it nothing looks at a result after (find_results)
    std::set<std::uint32_t> left_over;          // the calls whose RAX it may return with, with nothing of its own in XMM0
    bool bare = false;                          // a `ret` is reached with RAX as the caller left it, and nothing in XMM0
    bool in_xmm0 = false;                       // ... or with something in XMM0
    bool floats = false, doubles = false;       // it has instructions that give XMM0 a `float`, a `double`
    bool x87 = false;                           // it has instructions of the x87, whose results are on its own stack
    bool comes_back = false;                    // it has a `ret` (or a jump nobody can follow) on some path
    bool writes_high = false;                   // it, or something it calls, writes RDX
    bool sets_high = false;                     // RDX is set last, for nothing but the caller, where it returns,
    bool leaves_high = false;                   // ... or anything else is in it there
};

// An instruction that leaves what its first operand held in its upper part, or takes it over whole: it does not read it as a value.
bool merges(std::string_view name) {
    for (const std::string_view p : {"cvt", "sqrts", "rcps", "rsqrts", "rounds", "movs", "movh", "movl", "pinsr", "insert"})
        if (name.starts_with(p)) return true;
    return false;
}

// The same register twice, and the result does not depend on it.
bool clears(std::string_view name, const cs_x86& x) {
    if (x.op_count < 2 || x.operands[0].type != X86_OP_REG || x.operands[1].type != X86_OP_REG || x.operands[0].reg != x.operands[1].reg) return false;
    if (x.op_count == 3) return name.starts_with("vxorp") || name.starts_with("vpxor");
    return name == "xor" || name == "sub" || name == "sbb" || name.starts_with("xorp") || name == "pxor" || name.starts_with("pcmpeq") || name.starts_with("psub");
}

class Reader {
public:
    Reader(const pe::Image& image, const std::set<std::uint32_t>& starts) : starts_(starts) {
        for (const pe::Section& s : image.sections())
            if (s.is_code()) code_.emplace_back(static_cast<std::uint32_t>(s.virtual_address), image.section_data(s));
        tables_ = pe_x64_flow::tables(image, starts);
    }

    // Which functions have the System V convention, once that is known: the others hand RDI, RSI, XMM6 and XMM7 back as they got them, as Windows' convention says.
    void know_system_v(std::set<std::uint32_t> which) { system_v_ = std::move(which); }

    // `never`: the functions that do not return.
    Function function(std::uint32_t start, Convention convention, const std::set<std::uint32_t>& never = {}) {
        Function f;
        f.own.convention = convention;
        const std::int64_t kFirstSlot = first_on_stack(convention);
        const std::uint32_t first_number = convention == Convention::SystemV ? 6 : 4;
        std::unordered_map<std::uint32_t, State> before;
        std::vector<std::uint32_t> work;
        const auto reach = [&](std::uint64_t at, const State& s) {
            const auto here = static_cast<std::uint32_t>(at);
            const auto [it, fresh] = before.try_emplace(here, s);
            if (fresh || it->second.join(s)) work.push_back(here);
        };
        State first;
        first.integer.fill(0xFF);
        first.floating = 0xFF;
        first.scratch = 7;
        first.stack = static_cast<std::uint16_t>((1u << kSlots) - 1);
        first.rsp = 0;
        reach(start, first);
        std::array<bool, kRegisters> homed{};      // stored where the caller keeps room for it
        std::array<bool, kRegisters> used{};       // read in another way
        std::optional<std::int64_t> address_taken; // the lowest place in that room (or past it) whose address the code takes
        // System V's `va_start`: all the XMM registers stored whole, if AL says any holds an argument, and where the first unnamed one is among the stored
        std::uint8_t stored_whole = 0;
        std::optional<std::size_t> named_here;
        std::optional<std::int64_t> number_stored;
        std::size_t done = 0;
        while (!work.empty() && ++done < kMostInstructions) {
            const std::uint32_t at = work.back();
            work.pop_back();
            State s = before.at(at);
            const cs_insn* i = instruction(at);
            if (i == nullptr) {
                f.comes_back = true;   // (what is not code says nothing of whether it returns)
                continue;
            }
            const std::string_view name = i->mnemonic;
            const cs_x86& x = i->detail->x86;
            const std::uint64_t next = static_cast<std::uint64_t>(at) + i->size;
            if (name == "syscall") f.system_call = true;
            if (name.starts_with('f')) f.x87 = true;

            // (`__rust_probestack` takes its argument in RAX, and reads it at once. Further on, a copy of a Rust enum moves what R10 and R11 happen to hold)
            const bool own_way = convention != Convention::SystemV || s.first;
            const auto reads = [&](const Named& r, std::uint8_t float_bytes, bool home = false) {
                const auto k = static_cast<std::size_t>(r.index);
                if (r.floating) s.consumed_floating |= static_cast<std::uint8_t>(1u << r.index);
                else s.consumed |= static_cast<std::uint8_t>(1u << r.index);
                if (r.floating) {
                    if (r.index == 0)
                        for (const std::uint32_t call : s.gave_float)
                            if (const auto [it, first] = f.float_read.emplace(call, float_bytes); !first) it->second = std::min(it->second, float_bytes);
                    if ((s.floating >> r.index & 1) != 0) f.own.floating[k] = std::max(f.own.floating[k], float_bytes);
                    return;
                }
                if (r.index == 1) {
                    s.high = false;
                    if ((s.spent & kRdx) != 0) f.high_read.insert(s.calls.begin(), s.calls.end());
                }
                const auto given = static_cast<std::uint8_t>(s.integer[k] & r.bytes);
                if (given == 0) return;
                f.own.integer[k] = std::max(f.own.integer[k], width_of(given));
                (home ? homed : used)[k] = true;
            };
            // the place an operand names, less RSP at the entry
            const auto place = [&](const cs_x86_op& op) -> std::optional<std::int64_t> {
                if (op.type != X86_OP_MEM || op.mem.index != X86_REG_INVALID) return std::nullopt;
                const std::optional<std::int64_t>& base = op.mem.base == X86_REG_RSP   ? s.rsp
                                                          : op.mem.base == X86_REG_RBP ? s.rbp
                                                          : op.mem.base == X86_REG_RAX ? s.rax
                                                                                       : std::optional<std::int64_t>{};
                if (!base) return std::nullopt;
                return *base + op.mem.disp;
            };

            if (convention == Convention::SystemV && x.op_count == 2) {
                const cs_x86_op &to = x.operands[0], &from = x.operands[1];
                if (from.type == X86_OP_REG && to.type == X86_OP_MEM && (name == "movaps" || name == "movups" || name == "vmovaps" || name == "vmovups"))
                    if (const Named r = named(from.reg); r.index >= 0 && r.floating && (s.floating >> r.index & 1) != 0) stored_whole |= static_cast<std::uint8_t>(1u << r.index);
                if (from.type == X86_OP_IMM) {   // (the first two fields of a `va_list`: 8 for each named integer argument, 30h for no floating-point one; at once or each for itself)
                    const auto both = static_cast<std::uint64_t>(from.imm);
                    const bool counts = (both & 0xFFFFFFFF) <= 0x30 && both % 8 == 0;
                    if (both >> 32 == 0x30 && counts) named_here = static_cast<std::size_t>((both & 0xFF) / 8);
                    if (to.type == X86_OP_MEM && to.size == 4) {
                        if (both == 0x30 && number_stored) named_here = static_cast<std::size_t>(*number_stored / 8);
                        number_stored = counts ? std::optional(from.imm) : std::nullopt;
                    }
                }
            }

            // ---- what it reads
            const bool cleared = clears(name, x);
            const bool pushes_scratch = name == "push";   // (`push rcx` makes room on the stack; what it stores there is not read)
            if (pushes_scratch && x.op_count == 1 && x.operands[0].type == X86_OP_REG)
                if (const Named r = named(x.operands[0].reg); r.index >= kWindows && !r.floating && s.integer[static_cast<std::size_t>(r.index)] == 0xFF) f.saves = true;
            if (!cleared && !pushes_scratch && name != "nop") {
                for (std::size_t k = 0; k < x.op_count; ++k) {
                    const cs_x86_op& op = x.operands[k];
                    if (op.type == X86_OP_REG) {
                        if ((op.access & CS_AC_READ) != 0 && (scratch_bit(op.reg) & s.scratch) != 0 && own_way) f.own.own_convention = true;
                        if ((op.access & CS_AC_READ) != 0 && scratch_bit(op.reg) == kRax)
                            (k == 1 && name == "mov" && place(x.operands[0]) ? f.result_kept : f.result_read).insert(s.gave.begin(), s.gave.end());
                        const Named r = named(op.reg);
                        if (r.index < 0 || (op.access & CS_AC_READ) == 0) continue;
                        if (r.floating && k == 0 && merges(name) && x.op_count >= 2 && x.operands[1].reg != op.reg) continue;
                        // (`and ecx, 0`, `or ecx, -1`: the result is the same whatever it held)
                        if (k == 0 && x.op_count == 2 && x.operands[1].type == X86_OP_IMM &&
                            ((name == "and" && x.operands[1].imm == 0) || (name == "or" && x.operands[1].imm == -1)))
                            continue;
                        const std::optional<std::int64_t> to = k == 1 && name == "mov" ? place(x.operands[0]) : std::nullopt;
                        const std::uint8_t bytes = name.ends_with("ss") ? 4 : name.ends_with("sd") || name == "movq" || name == "movlpd" ? 8 : name == "movd" ? 4 : 16;
                        reads(r, bytes, convention == Convention::Windows && to && *to == 8 + 8 * r.index);
                    } else if (op.type == X86_OP_MEM) {
                        for (const unsigned reg : {static_cast<unsigned>(op.mem.base), static_cast<unsigned>(op.mem.index)}) {
                            if (const Named r = named(reg); r.index >= 0) reads(r, 0);
                            if ((scratch_bit(reg) & s.scratch) != 0 && own_way) f.own.own_convention = true;
                            if (scratch_bit(reg) == kRax) f.result_read.insert(s.gave.begin(), s.gave.end());
                        }
                        const std::optional<std::int64_t> from = place(op);
                        if (!from) continue;
                        if (name == "lea") {
                            if (*from >= 8 && (!address_taken || *from < *address_taken)) address_taken = *from;
                        } else if ((op.access & CS_AC_READ) != 0 && *from >= kFirstSlot && (*from - kFirstSlot) / 8 < kSlots) {
                            const auto slot = static_cast<std::uint32_t>((*from - kFirstSlot) / 8);
                            if ((s.stack >> slot & 1) != 0) {
                                std::uint8_t& w = f.own.stack[first_number + slot];
                                w = std::max(w, static_cast<std::uint8_t>(std::min<int>(op.size + static_cast<int>((*from - kFirstSlot) % 8), 8)));
                            }
                        }
                    }
                }
                for (std::size_t k = 0; k < i->detail->regs_read_count; ++k)
                    if (scratch_bit(i->detail->regs_read[k]) == kRax) f.result_read.insert(s.gave.begin(), s.gave.end());
                for (std::size_t k = 0; k < i->detail->regs_read_count; ++k)   // (a shift by CL, a string instruction's RCX, a division's RDX)
                    if (const Named r = named(i->detail->regs_read[k]); r.index >= 0) reads(r, 0);
            }

            // ---- where it goes, with what
            std::optional<std::uint64_t> target;
            if (x.op_count == 1 && x.operands[0].type == X86_OP_IMM) target = static_cast<std::uint64_t>(x.operands[0].imm);
            const auto hands_over = [&](std::uint32_t to, bool jump) {
                f.own.calls = true;
                f.writes_high = true;
                f.sites.push_back({to, s.integer, s.floating, s.spent, s.written, s.handed, jump, jump && s.rsp == 0 ? s.stack : std::uint16_t{0}, at, s.spent_floating, s.consumed, s.consumed_floating,
                                   (s.spent & kRdx) != 0 ? s.calls : std::vector<std::uint32_t>{}});
                if (jump) f.high_returned.insert(at), f.result_returned.insert(at), f.float_returned.insert(at), f.left_over.insert(at), f.zero_above = false;
            };
            const auto goes_anywhere = [&] {   // (through a pointer, with these registers as the caller left them)
                for (std::size_t k = 0; k < kRegisters; ++k)
                    if (s.integer[k] != 0) f.own.maybe_integer |= static_cast<std::uint8_t>(1u << k);
                f.own.maybe_floating |= s.floating;
            };
            if (name == "call") {
                f.own.calls = f.writes_high = true;
                if (target && *target != next) hands_over(static_cast<std::uint32_t>(*target), false);
                if (!target) f.through_pointers.insert(at), goes_anywhere();
                if (target && never.contains(static_cast<std::uint32_t>(*target))) continue;
                const bool hands_back = convention == Convention::SystemV && target && starts_.contains(static_cast<std::uint32_t>(*target)) && !system_v_.contains(static_cast<std::uint32_t>(*target));
                for (std::size_t k = 0; k < kRegisters; ++k)   // (the callee's to use, from here on)
                    if (!hands_back || k < kWindows) s.integer[k] = 0, s.spent |= static_cast<std::uint8_t>(1u << k);
                s.floating = hands_back ? s.floating & 0xC0 : 0;
                s.spent_floating |= hands_back ? 0x3F : 0xFF;
                s.scratch = 0;
                s.handed = 0;
                s.result = 8;
                s.zero_above = false;
                s.high = false;
                s.calls.assign(1, at);
                s.gave.assign(1, at);
                s.gave_float.assign(1, at);
                s.value = false;
                s.rax.reset();
                if (!starts_.contains(static_cast<std::uint32_t>(next))) reach(next, s);
                continue;
            }
            if (name == "jmp") {
                s.first = false;
                if (const auto table = tables_.find(at); !target && table != tables_.end()) {   // (a switch: each of its cases)
                    for (const std::uint32_t to : table->second) reach(to, s);
                    continue;
                }
                if (!target) goes_anywhere();
                if (!target) f.own.calls = f.own.calls || x.operands[0].type == X86_OP_MEM || x.operands[0].type == X86_OP_REG;
                if (!target) f.comes_back = true;
                if (!target) continue;   // (through a pointer: where it goes is not known here)
                if (*target != start && starts_.contains(static_cast<std::uint32_t>(*target))) hands_over(static_cast<std::uint32_t>(*target), true);
                else reach(*target, s);
                continue;
            }
            if (name.starts_with("ret") || name.starts_with("iret") || name == "sysret") f.comes_back = true;
            if (name.starts_with("ret")) {
                f.own.result = std::min(f.own.result, s.result);
                f.zero_above = f.zero_above.value_or(true) && s.zero_above;
                f.result_returned.insert(s.gave.begin(), s.gave.end());
                f.float_returned.insert(s.gave_float.begin(), s.gave_float.end());
                if (s.value) f.in_xmm0 = true;
                else f.left_over.insert(s.gave.begin(), s.gave.end());
                if (!s.value && (s.scratch & kRax) != 0) f.bare = true;
                if (s.high) f.sets_high = true;
                else if ((s.spent & kRdx) != 0) f.high_returned.insert(s.calls.begin(), s.calls.end());
                if (!s.high && ((s.spent & kRdx) == 0 || s.integer[1] != 0)) f.leaves_high = true;
            }
            if (name.starts_with("ret") || name.starts_with("iret") || name == "ud2" || name == "int3" || name == "hlt") continue;

            // ---- what it writes
            const auto writes = [&](unsigned reg) {
                s.scratch &= static_cast<std::uint8_t>(~scratch_bit(reg));
                // (`mov al, 1` after a call: above it is still what that left, so this is a `bool`'s result)
                const bool left_over = reg == X86_REG_AL && !s.gave.empty() && (name.starts_with("mov") || name.starts_with("set"));
                if (scratch_bit(reg) == kRax) s.gave.clear();
                if (reg == X86_REG_RAX) s.zero_above = false;
                if (reg == X86_REG_EAX) s.zero_above = true;
                if (const Kept in = kept(reg); in.bit != 0) {
                    if (in.bytes >= 4) {
                        s.low_only &= static_cast<std::uint8_t>(~in.bit);
                        s.cleared = static_cast<std::uint8_t>(name == "xor" && x.op_count == 2 && x.operands[1].type == X86_OP_REG && static_cast<unsigned>(x.operands[1].reg) == reg ? s.cleared | in.bit : s.cleared & ~in.bit);
                    } else if (in.bytes == 1 && (s.cleared & in.bit) == 0 && (name.starts_with("mov") || name.starts_with("set"))) {
                        s.low_only |= in.bit;
                    }
                }
                // (`mov r12b, 1`, and later `mov eax, r12d`: the same kept elsewhere for a while)
                const bool of_low = scratch_bit(reg) == kRax && name == "mov" && x.op_count == 2 && x.operands[1].type == X86_OP_REG && (kept(x.operands[1].reg).bit & s.low_only) != 0;
                if (left_over || of_low) s.result = 1;
                else s.result = std::max<std::uint8_t>(s.result, reg == X86_REG_RAX || reg == X86_REG_EAX ? 8 : reg == X86_REG_AX ? 2 : reg == X86_REG_AL ? 1 : 0);   // (EAX: the rest is cleared)
                if (const Named r = named(reg); r.index >= 0) {
                    const auto k = static_cast<std::size_t>(r.index);
                    if (r.floating && r.index == 0) {
                        s.gave_float.clear(), s.value = true;
                        if (name.ends_with("ss")) f.floats = true;
                        if (name.ends_with("sd") || name.ends_with("pd")) f.doubles = true;
                    }
                    (r.floating ? s.consumed_floating : s.consumed) &= static_cast<std::uint8_t>(~(1u << r.index));
                    if (!r.floating) s.written |= static_cast<std::uint8_t>(1u << r.index);
                    if (!r.floating) s.spent &= static_cast<std::uint8_t>(~(1u << r.index));
                    if (r.index == 1 && !r.floating) s.calls.clear();   // (what the call left in RDX is gone: where another path joins this one, it is that one's call that is read)
                    if (r.floating) s.floating &= static_cast<std::uint8_t>(~(1u << r.index)), s.spent_floating &= static_cast<std::uint8_t>(~(1u << r.index));
                    // (sixteen bytes from any address are on their way to another: what is in the register at a later call is given to nobody)
                    if (r.floating && x.op_count == 2 && x.operands[1].type == X86_OP_MEM && (name.ends_with("movups") || name.ends_with("movdqu")))
                        s.spent_floating |= static_cast<std::uint8_t>(1u << r.index);
                    if (!r.floating) s.integer[k] = r.bytes >= 0x0F ? 0 : static_cast<std::uint8_t>(s.integer[k] & ~r.bytes);   // (a 32-bit write clears the rest)
                }
            };
            // (`movups [rdi], xmm0`: what was in it was being copied)
            if (x.op_count == 2 && x.operands[0].type == X86_OP_MEM && x.operands[1].type == X86_OP_REG && (name.ends_with("movups") || name.ends_with("movaps") || name.ends_with("movdqu") || name.ends_with("movdqa")))
                if (const Named r = named(x.operands[1].reg); r.floating && r.index == 0) s.value = false;
            std::optional<std::int64_t> rsp = s.rsp, rbp = s.rbp, rax = s.rax;
            for (std::size_t k = 0; k < x.op_count; ++k) {
                const cs_x86_op& op = x.operands[k];
                if ((op.access & CS_AC_WRITE) == 0) continue;
                if (op.type == X86_OP_REG) {
                    writes(op.reg);
                    if (op.reg == X86_REG_RDX || op.reg == X86_REG_EDX) s.high = f.writes_high = true;
                    if (op.reg == X86_REG_RSP) rsp.reset();
                    if (op.reg == X86_REG_RBP || op.reg == X86_REG_EBP) rbp.reset();
                    if (op.reg == X86_REG_RAX || op.reg == X86_REG_EAX || op.reg == X86_REG_AX || op.reg == X86_REG_AL) rax.reset();
                } else if (const std::optional<std::int64_t> to = place(op)) {
                    if (*to >= kFirstSlot && (*to - kFirstSlot) / 8 < kSlots) s.stack &= static_cast<std::uint16_t>(~(1u << ((*to - kFirstSlot) / 8)));
                    // (above the room for the four registers, where RSP is: a call's fifth argument and on)
                    if (const std::int64_t out = s.rsp ? *to - *s.rsp - (kFirstSlot - 8) : -1; out >= 0 && out / 8 < kSlots) s.handed |= static_cast<std::uint16_t>(1u << (out / 8));
                }
            }
            for (std::size_t k = 0; k < i->detail->regs_write_count; ++k) {
                writes(i->detail->regs_write[k]);
                if (i->detail->regs_write[k] == X86_REG_RDX || i->detail->regs_write[k] == X86_REG_EDX) s.high = false, f.writes_high = true;   // (a product's or a remainder's)
                if (i->detail->regs_write[k] == X86_REG_RAX || i->detail->regs_write[k] == X86_REG_EAX) rax.reset();
            }
            // ---- and where that leaves the stack
            if (name == "push") {
                if (s.rsp) rsp = *s.rsp - 8;
            } else if (name == "pop") {
                if (s.rsp && !(x.op_count == 1 && x.operands[0].type == X86_OP_REG && x.operands[0].reg == X86_REG_RSP)) rsp = *s.rsp + 8;
            } else if (x.op_count == 2 && x.operands[0].type == X86_OP_REG) {
                const unsigned to = x.operands[0].reg;
                std::optional<std::int64_t> value;
                if (name == "lea") {
                    value = place(x.operands[1]);
                } else if (name == "mov" && x.operands[1].type == X86_OP_REG) {
                    value = x.operands[1].reg == X86_REG_RSP ? s.rsp : x.operands[1].reg == X86_REG_RBP ? s.rbp : std::optional<std::int64_t>{};
                } else if ((name == "add" || name == "sub") && x.operands[1].type == X86_OP_IMM) {
                    const std::optional<std::int64_t> held = to == X86_REG_RSP ? s.rsp : to == X86_REG_RBP ? s.rbp : std::optional<std::int64_t>{};
                    if (held) value = name == "add" ? *held + x.operands[1].imm : *held - x.operands[1].imm;
                }
                if (value) {
                    if (to == X86_REG_RSP) rsp = value;
                    else if (to == X86_REG_RBP) rbp = value;
                    else if (to == X86_REG_RAX) rax = value;
                }
            }
            s.rsp = rsp;
            s.rbp = rbp;
            s.rax = rax;
            if (name.starts_with('j') || name.starts_with("loop")) {
                s.first = false;
                if (target) {
                    if (*target != start && starts_.contains(static_cast<std::uint32_t>(*target))) hands_over(static_cast<std::uint32_t>(*target), true);
                    else reach(*target, s);
                }
            }
            if (!starts_.contains(static_cast<std::uint32_t>(next))) reach(next, s);
            else hands_over(static_cast<std::uint32_t>(next), true);   // (it runs on into the next one)
        }
        if (!work.empty()) f.comes_back = true, f.own.maybe_integer = f.own.maybe_floating = 0xFF;
        f.own.zero_above = f.zero_above.value_or(false) && work.empty();
        if (stored_whole == 0xFF && named_here) {
            f.own.variadic = true;
            f.own.named = static_cast<std::uint8_t>(*named_here);
            f.own.own_convention = false;   // (AL is the caller's count of them)
            for (std::size_t k = *named_here; k < kSystemV.size(); ++k) f.own.integer[kSystemV[k]] = 0;
            f.own.floating.fill(0);
            f.own.stack.clear();
        }
        // `va_start`: the registers from one on are stored in the room kept for them, and the address of the next place taken
        if (convention == Convention::Windows && address_taken && *address_taken <= 8 + 8 * kWindows) {
            const auto named_arguments = static_cast<std::size_t>((*address_taken - 8) / 8);
            bool all = true;
            for (std::size_t k = named_arguments; k < kWindows; ++k) all = all && homed[k] && !used[k];
            if (all && named_arguments != 0) {
                f.own.variadic = true;
                f.own.named = static_cast<std::uint8_t>(named_arguments);
                for (std::size_t k = named_arguments; k < kWindows; ++k) f.own.integer[k] = 0;
                f.own.floating.fill(0);
                f.own.stack.clear();
            }
        }
        one_of_each_number(f.own);
        return f;
    }

private:
    const cs_insn* instruction(std::uint32_t rva) {
        for (const auto& [start, bytes] : code_) {
            if (rva < start || rva - start >= bytes.size()) continue;
            const std::uint8_t* p = bytes.data() + (rva - start);
            std::size_t left = bytes.size() - (rva - start);
            std::uint64_t address = rva;
            return cs::api().cs_disasm_iter(engine_.handle(), &p, &left, &address, engine_.slot()) ? engine_.slot() : nullptr;
        }
        return nullptr;
    }

    const std::set<std::uint32_t>& starts_;
    std::set<std::uint32_t> system_v_;
    std::vector<std::pair<std::uint32_t, ByteView>> code_;
    std::map<std::uint32_t, std::vector<std::uint32_t>> tables_;   // the switches' jumps, and where each leads
    cs::Engine engine_{CS_ARCH_X86, CS_MODE_64, {.detail = true, .slot = true}};
};

// What `site`'s callee reads that is still the caller's own there.
bool take_over(Arguments& own, const Site& site, const Arguments& callee) {
    bool changed = false;
    const auto at_least = [&](std::uint8_t& have, std::uint8_t want) {
        if (want > have) have = want, changed = true;
    };
    for (std::size_t k = 0; k < kRegisters; ++k) {
        const auto read = static_cast<std::uint8_t>(callee.integer[k] >= 8 ? 0xFF : (1u << callee.integer[k]) - 1);
        at_least(own.integer[k], width_of(static_cast<std::uint8_t>(read & site.integer[k])));
    }
    for (std::size_t k = 0; k < kFloating; ++k)
        if ((site.floating >> k & 1) != 0 && !(own.convention == Convention::Windows && k < kWindows && own.integer[k] != 0)) at_least(own.floating[k], callee.floating[k]);
    std::uint8_t integer = own.maybe_integer;
    for (std::size_t k = 0; k < kRegisters; ++k)
        if (site.integer[k] != 0) integer |= static_cast<std::uint8_t>(callee.maybe_integer & 1u << k);
    at_least(own.maybe_integer, integer);
    at_least(own.maybe_floating, static_cast<std::uint8_t>(own.maybe_floating | (callee.maybe_floating & site.floating)));
    const std::uint32_t first = callee.convention == Convention::SystemV ? 6 : 4;
    for (const auto& [number, bytes] : callee.stack)
        if (own.convention == callee.convention && number >= first && number - first < static_cast<std::uint32_t>(kSlots) && (site.stack >> (number - first) & 1) != 0)
            at_least(own.stack[number], bytes);
    return changed;
}

// A register a System V function reads on some way only, and none of its calls puts anything in (each has what the last call left there, or what its own caller
// never gave it either), is no argument: compilers read one of no value where the source says none matters (a Rust enum's fields, moved without asking which
// it is). One nothing here calls keeps them all.
void drop_what_nobody_gives(std::map<std::uint32_t, Function>& functions) {
    struct Given {
        std::uint8_t integer = 0xFF, floating = 0xFF;
        bool operator==(const Given&) const = default;
    };
    std::map<std::uint32_t, Given> given;
    std::set<std::uint32_t> called;
    for (const auto& [start, f] : functions) {
        given[start] = {};
        for (const Site& s : f.sites) called.insert(s.callee);
    }
    for (bool changed = true; changed;) {
        changed = false;
        std::map<std::uint32_t, Given> now;
        for (const auto& [caller, f] : functions) {
            const Given mine = given.at(caller);
            for (const Site& s : f.sites) {
                Given& to = now.try_emplace(s.callee, Given{0, 0}).first->second;
                for (std::size_t k = 0; k < kRegisters; ++k)
                    if (((s.spent >> k & 1) == 0 || (k == 1 && s.second_word)) && (s.integer[k] == 0 || (mine.integer >> k & 1) != 0)) to.integer |= static_cast<std::uint8_t>(1u << k);
                to.floating |= static_cast<std::uint8_t>(~s.spent_floating & (~s.floating | mine.floating));
            }
        }
        for (auto& [start, g] : given)
            if (const auto n = now.find(start); n != now.end() && !(n->second == g)) g = n->second, changed = true;
    }
    // Of several registers at once most calls may say nothing while one has something of its own left in some: no source has three arguments or more that
    // most of its calls leave out (a single one it has: the value beside the tag of a Rust `None`).
    struct Left {
        int calls = 0;
        std::array<int, kRegisters> integer{};
        std::array<int, kFloating> floating{};
        // ... and those where the caller wrote it for itself, and read it: what is left of its own work
        std::array<int, kRegisters> worn{};
        std::array<int, kFloating> worn_floating{};
    };
    std::map<std::uint32_t, Left> left;
    for (const auto& [caller, f] : functions) {
        const Given mine = given.at(caller);
        for (const Site& s : f.sites) {
            Left& to = left[s.callee];
            ++to.calls;
            for (std::size_t k = 0; k < kRegisters; ++k)
                if (((s.spent >> k & 1) != 0 && !(k == 1 && s.second_word)) || (s.integer[k] != 0 && (mine.integer >> k & 1) == 0)) ++to.integer[k];
                else if (s.integer[k] == 0 && (s.consumed >> k & 1) != 0) ++to.worn[k];
            for (std::size_t k = 0; k < kFloating; ++k)
                if ((s.spent_floating >> k & 1) != 0 || ((s.floating >> k & 1) != 0 && (mine.floating >> k & 1) == 0)) ++to.floating[k];
                else if ((s.floating >> k & 1) == 0 && (s.consumed_floating >> k & 1) != 0) ++to.worn_floating[k];
        }
    }
    for (auto& [start, g] : given) {
        const auto l = left.find(start);
        const auto f = functions.find(start);
        if (l == left.end() || f == functions.end()) continue;
        Given less = g;
        int dropped = 0;
        // (one behind a register the function never reads may be worn in some calls and left out in others: together most of them)
        const auto most = [&](int out, int worn, bool behind) { return 2 * out >= l->second.calls || (behind && out > 0 && 2 * (out + worn) >= l->second.calls); };
        bool behind = false;
        std::array<bool, kRegisters> after{};
        if (f->second.own.convention == Convention::SystemV)
            for (const std::size_t k : {4, 5, 1, 0, 2, 3}) {   // (RDI, RSI, RDX, RCX, R8, R9)
                after[k] = behind;
                behind = behind || f->second.own.integer[k] == 0;
            }
        for (std::size_t k = 0; k < kRegisters; ++k)
            if (f->second.own.integer[k] != 0 && most(l->second.integer[k], l->second.worn[k], after[k])) less.integer &= static_cast<std::uint8_t>(~(1u << k)), ++dropped;
        for (std::size_t k = 0; k < kFloating; ++k)
            if (f->second.own.floating[k] != 0 && most(l->second.floating[k], l->second.worn_floating[k], true)) less.floating &= static_cast<std::uint8_t>(~(1u << k)), ++dropped;
        if (dropped >= 3) g = less;
        // One it only may read (it is still the caller's where the function calls through a pointer), and most calls leave out, is none -- but where a function
        // it calls does read it, it is one: that is known later.
        for (std::size_t k = 0; k < kRegisters; ++k)
            if (2 * l->second.integer[k] >= l->second.calls) f->second.unlikely |= static_cast<std::uint8_t>(1u << k);
        for (std::size_t k = 0; k < kFloating; ++k)
            if (2 * l->second.floating[k] >= l->second.calls) f->second.unlikely_floating |= static_cast<std::uint8_t>(1u << k);
    }
    for (auto& [start, f] : functions) {
        if (f.own.convention != Convention::SystemV || !called.contains(start)) continue;
        Given g = given.at(start);
        // (one in front of an argument every call gives stays one: the numbers of those after it are their registers')
        const Left& out = left[start];
        bool kept = false;
        for (const std::size_t k : {3, 2, 0, 1, 5, 4}) {   // (R9, R8, RCX, RDX, RSI, RDI)
            if (kept) g.integer |= static_cast<std::uint8_t>(1u << k);
            if (f.own.integer[k] != 0 && (g.integer >> k & 1) != 0 && out.integer[k] == 0) kept = true;
        }
        kept = false;
        for (std::size_t k = kFloating; k-- > 0;) {
            if (kept) g.floating |= static_cast<std::uint8_t>(1u << k);
            if (f.own.floating[k] != 0 && (g.floating >> k & 1) != 0 && out.floating[k] == 0) kept = true;
        }
        for (std::size_t k = 0; k < kRegisters; ++k) {
            if ((g.integer >> k & 1) != 0) continue;
            f.own.integer[k] = 0;
            for (Site& s : f.sites) s.integer[k] = 0;
        }
        f.own.maybe_integer &= g.integer;
        f.own.maybe_floating &= g.floating;
        for (std::size_t k = 0; k < kFloating; ++k)
            if ((g.floating >> k & 1) == 0) f.own.floating[k] = 0;
        for (Site& s : f.sites) s.floating &= g.floating;
    }
}

// What the calls of each system call's stub give it, as its arguments: an argument every one of them has put in place (a register a call has used since, or
// one the caller itself was never given, is none), the first that is not ending them.
void hand_to_system_calls(std::map<std::uint32_t, Function>& functions) {
    constexpr int kAll = kWindows + kSlots;   // (a stub takes its arguments as Windows' functions do, whatever calls it)
    std::map<std::uint32_t, std::uint32_t> given;   // by function: a bit for each argument its callers may give it
    for (const auto& [start, f] : functions) given[start] = (1u << kAll) - 1;
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& [caller, f] : functions) {
            const std::uint32_t mine = given.at(caller);
            for (const Site& s : f.sites) {
                const auto to = given.find(s.callee);
                if (to == given.end()) continue;
                std::uint32_t here = 0;
                for (int k = 0; k < kAll; ++k) {
                    const bool had = (mine >> k & 1) != 0;
                    // (a register still the function's own on one path and used for something else on another is no argument)
                    const bool put = k < kWindows ? (s.spent >> k & 1) == 0 && (s.integer[static_cast<std::size_t>(k)] == 0 || (had && (s.written >> k & 1) == 0))
                                     : s.jump       ? had || (s.stack >> (k - kWindows) & 1) == 0
                                                    : (s.handed >> (k - kWindows) & 1) != 0;
                    if (put) here |= 1u << k;
                }
                if ((to->second & here) != to->second) to->second &= here, changed = true;
            }
        }
    }
    std::set<std::uint32_t> called;
    for (const auto& [caller, f] : functions)
        for (const Site& s : f.sites) called.insert(s.callee);
    for (auto& [start, f] : functions) {
        if (!f.system_call || !f.sites.empty() || !called.contains(start)) continue;
        f.own.handed = true;
        const int count = std::countr_one(given.at(start));
        for (int k = 0; k < kAll; ++k) {
            if (k < kWindows) f.own.integer[static_cast<std::size_t>(k)] = k < count ? 8 : 0;
            else if (k < count) f.own.stack[static_cast<std::uint32_t>(k)] = 8;
        }
    }
}

// The functions that take their arguments as System V has them: those that read RDI or RSI as their caller left it. One that saves these for its caller, or
// has an argument in RCX and none in them, is Windows' -- and one that says nothing is as most of those it calls and is called by. None in an image where
// only a stray function looks so.
std::set<std::uint32_t> of_system_v(const std::map<std::uint32_t, Function>& functions) {
    enum class Side : std::uint8_t { Unknown, Windows, SystemV };
    std::map<std::uint32_t, Side> side;
    std::size_t unix_like = 0, saving = 0;
    for (const auto& [start, f] : functions) {
        const bool reads = f.own.integer[4] != 0 || f.own.integer[5] != 0;
        unix_like += reads && !f.saves;
        saving += f.saves;
        side[start] = f.system_call && f.sites.empty() ? Side::Windows : reads && !f.saves ? Side::SystemV : f.saves ? Side::Windows : Side::Unknown;
    }
    std::set<std::uint32_t> out;
    if (unix_like < 3 || unix_like * 10 < functions.size()) return out;
    const bool mixed = saving * 100 > functions.size();
    if (mixed)
        for (const auto& [start, f] : functions)
            if (Side& s = side.at(start); s == Side::Unknown && f.own.integer[0] != 0) s = Side::Windows;
    std::map<std::uint32_t, std::set<std::uint32_t>> near;
    for (const auto& [start, f] : functions)
        for (const Site& s : f.sites)
            if (side.contains(s.callee)) near[start].insert(s.callee), near[s.callee].insert(start);
    for (bool changed = mixed; changed;) {
        changed = false;
        std::map<std::uint32_t, Side> found;
        for (const auto& [start, s] : side) {
            if (s != Side::Unknown) continue;
            int windows = 0, system_v = 0;
            for (const std::uint32_t other : near[start]) {
                if (functions.at(other).system_call) continue;   // (a system call's stub says nothing of its callers)
                windows += side.at(other) == Side::Windows;
                system_v += side.at(other) == Side::SystemV;
            }
            if (windows != system_v) found[start] = windows > system_v ? Side::Windows : Side::SystemV;
        }
        for (const auto& [start, s] : found) side[start] = s, changed = true;
    }
    for (const auto& [start, s] : side)
        if (s != Side::Windows) out.insert(start);
    return out;
}

// The functions that never return: those with no `ret` in reach, and no way out but a jump to another of them.
// Their callers are read again without what stands after such a call.
void find_endless(Reader& reader, std::map<std::uint32_t, Function>& functions) {
    std::set<std::uint32_t> never;
    const auto endless = [&](const Function& f) {
        return !f.comes_back && !f.system_call && std::ranges::none_of(f.sites, [&](const Site& s) { return s.jump && !never.contains(s.callee); });
    };
    std::map<std::uint32_t, std::vector<std::uint32_t>> callers;
    for (const auto& [start, f] : functions)
        for (const Site& s : f.sites) callers[s.callee].push_back(start);
    std::set<std::uint32_t> work;
    const auto found = [&](std::uint32_t start) {
        if (!never.insert(start).second) return;
        work.insert(callers[start].begin(), callers[start].end());
    };
    for (const auto& [start, f] : functions)
        if (endless(f)) found(start);
    while (!work.empty()) {
        const std::uint32_t start = *work.begin();
        work.erase(work.begin());
        Function& f = functions.at(start);
        f = reader.function(start, f.own.convention, never);
        if (endless(f)) found(start);
    }
    for (const std::uint32_t start : never) functions.at(start).own.returns = false;
}

// Which results are read: by a caller, or by a caller's caller to which it hands the result on.
//
// A variable that has no value yet where paths meet is put by, or handed on, or even reckoned with, with whatever the register has: once in a while that is what a
// function that gives nothing left there. So each such use is weighed against the calls nothing looks at RAX after.
constexpr std::size_t kRead = 256, kKept = 16;
void find_results(std::map<std::uint32_t, Function>& functions) {
    struct Seen {
        std::set<std::uint32_t> dropped, kept, read;
    };
    std::map<std::uint32_t, Seen> seen;   // the calls of each
    std::set<std::uint32_t> work;
    const auto weigh = [&](std::uint32_t at, const Seen& of) {
        if (kRead * of.read.size() + kKept * of.kept.size() <= of.dropped.size()) return;
        if (const auto f = functions.find(at); f != functions.end() && !std::exchange(f->second.own.result_read, true)) work.insert(at);
    };
    for (const auto& [start, f] : functions)
        for (const Site& s : f.sites) {
            Seen& of = seen[s.callee];
            if (f.result_read.contains(s.at)) of.read.insert(s.at);
            else if (f.result_kept.contains(s.at)) of.kept.insert(s.at);
            else if (!s.jump && !f.result_returned.contains(s.at)) of.dropped.insert(s.at);
        }
    for (const auto& [at, of] : seen) weigh(at, of);
    while (!work.empty()) {
        const Function& f = functions.at(*work.begin());
        work.erase(work.begin());
        for (const Site& s : f.sites)
            if (f.result_returned.contains(s.at)) {
                Seen& of = seen[s.callee];
                of.kept.insert(s.at);
                weigh(s.callee, of);
            }
    }
    // (what is in XMM0 after a call, the same)
    std::map<std::uint32_t, std::set<std::uint32_t>> floats;
    for (const auto& [start, f] : functions)
        for (const Site& s : f.sites)
            if (f.float_read.contains(s.at)) floats[s.callee].insert(s.at), seen[s.callee].dropped.erase(s.at);
    for (auto& [start, f] : functions)
        for (const Site& s : f.sites)
            if (const auto of = floats.find(s.callee); of != floats.end() && kKept * of->second.size() <= seen[s.callee].dropped.size()) f.float_read.erase(s.at);
    for (const auto& [at, of] : seen)
        if (const auto f = functions.find(at); f != functions.end()) f->second.dropped = of.dropped.size();
}

// Which functions give nothing back. RAX always holds something, so it is what shows that it means nothing: a path that returns with what the caller had in it, or
// with what a function of this kind left; and callers, several and none of which reads it.
void find_no_results(std::map<std::uint32_t, Function>& functions) {
    constexpr int kSeveral = 8;
    std::set<std::uint32_t> read, work;   // whose XMM0 is read
    std::map<std::uint32_t, std::set<std::uint32_t>> handed;
    const auto read_after = [&](const Function& f, const std::set<std::uint32_t>& calls) {
        for (const Site& s : f.sites) {
            if (!calls.contains(s.at)) continue;
            handed[s.callee].insert(s.at);
            if (const auto callee = functions.find(s.callee); callee != functions.end() && kKept * handed[s.callee].size() <= callee->second.dropped) continue;
            if (read.insert(s.callee).second) work.insert(s.callee);
        }
    };
    std::map<std::uint32_t, int> dropped;   // the calls after which nothing is done with the result
    for (const auto& [start, f] : functions) {
        for (const Site& s : f.sites)
            if (f.float_read.contains(s.at) && read.insert(s.callee).second) work.insert(s.callee);
        for (const Site& s : f.sites)
            if (!s.jump && !f.result_read.contains(s.at) && !f.result_returned.contains(s.at)) ++dropped[s.callee];
    }
    while (!work.empty()) {
        const auto f = functions.find(*work.begin());
        work.erase(work.begin());
        if (f != functions.end()) read_after(f->second, f->second.float_returned);
    }
    std::map<std::uint32_t, std::vector<std::uint32_t>> handing_on;   // the functions that may return with what this one left
    for (const auto& [start, f] : functions)
        for (const Site& s : f.sites)
            if (f.left_over.contains(s.at)) handing_on[s.callee].push_back(start);
    const auto none = [&](std::uint32_t at) {
        Function& f = functions.at(at);
        if (f.own.no_result || f.own.result_read || read.contains(at) || f.system_call || f.x87 || !f.own.returns) return;
        f.own.no_result = true;
        f.own.pair = false;
        work.insert(at);
    };
    for (const auto& [start, f] : functions)
        if ((f.bare && f.own.floating[0] == 0) || (!f.in_xmm0 && dropped[start] >= kSeveral)) none(start);
    while (!work.empty()) {
        const std::uint32_t at = *work.begin();
        work.erase(work.begin());
        if (const auto to = handing_on.find(at); to != handing_on.end())
            for (const std::uint32_t f : to->second) none(f);
    }
}

// Which results are a floating-point number: where a caller reads what the call left in XMM0, and none what it left in RAX. One that is may hand on that of what
// it calls. (Callers that only ever copy the register whole do not say which size it is: its own
// instructions do.)
void find_floats(std::map<std::uint32_t, Function>& functions) {
    std::map<std::uint32_t, std::uint8_t> bytes;
    for (const auto& [start, f] : functions)
        for (const Site& s : f.sites)
            if (const auto read = f.float_read.find(s.at); read != f.float_read.end() && read->second != 0)
                if (const auto [it, first] = bytes.emplace(s.callee, read->second); !first) it->second = std::min(it->second, read->second);
    std::set<std::uint32_t> work;
    const auto is_float = [&](std::uint32_t at, std::uint8_t size) {
        const auto f = functions.find(at);
        if (f == functions.end() || (size != 4 && size != 8) || f->second.own.float_result != 0 || f->second.own.result_read || f->second.system_call || f->second.x87) return;
        f->second.own.float_result = size;
        f->second.own.pair = false;
        work.insert(at);
    };
    for (const auto& [at, size] : bytes) {
        const auto f = functions.find(at);
        is_float(at, size != 16 || f == functions.end() || f->second.floats == f->second.doubles ? size : f->second.doubles ? 8 : 4);
    }
    std::map<std::uint32_t, std::set<std::uint32_t>> handed;
    while (!work.empty()) {
        const Function& f = functions.at(*work.begin());
        work.erase(work.begin());
        for (const Site& s : f.sites) {
            if (!f.float_returned.contains(s.at)) continue;
            handed[s.callee].insert(s.at);
            if (const auto callee = functions.find(s.callee); callee != functions.end() && kKept * handed[s.callee].size() > callee->second.dropped) is_float(s.callee, f.own.float_result);
        }
    }
}

// Which results are two words: where a caller reads what the call left in RDX, and where a function sets RDX last of all though nothing in it reads that.
// A function whose own result is two words may hand on that of one it calls.
void find_pairs(std::map<std::uint32_t, Function>& functions) {
    std::set<std::uint32_t> work;
    const auto is_pair = [&](std::uint32_t at) {
        const auto f = functions.find(at);
        if (f == functions.end() || f->second.own.convention != Convention::SystemV || f->second.own.pair || !f->second.writes_high) return;
        f->second.own.pair = true;
        work.insert(at);
    };
    const auto read_after = [&](Function& f, const std::set<std::uint32_t>& calls) {
        for (const Site& s : f.sites)
            if (calls.contains(s.at)) is_pair(s.callee);
        for (const std::uint32_t at : calls)
            if (f.through_pointers.contains(at)) f.own.pair_calls.insert(at);
    };
    for (auto& [start, f] : functions) {
        if (f.own.convention != Convention::SystemV) continue;
        read_after(f, f.high_read);
        if (f.sets_high && !f.leaves_high) is_pair(start);
    }
    while (!work.empty()) {
        Function& f = functions.at(*work.begin());
        work.erase(work.begin());
        read_after(f, f.high_returned);
    }
    // (`f(out, name(x))`, where the two words of a name are two arguments: nothing between the calls writes RDX)
    for (auto& [start, f] : functions) {
        std::map<std::uint32_t, std::uint32_t> callee_of;
        for (const Site& s : f.sites) callee_of.emplace(s.at, s.callee);
        for (Site& s : f.sites)
            s.second_word = !s.high_of.empty() && std::ranges::all_of(s.high_of, [&](std::uint32_t at) {
                const auto to = callee_of.find(at);
                if (to == callee_of.end()) return f.own.pair_calls.contains(at);
                const auto callee = functions.find(to->second);
                return callee != functions.end() && callee->second.own.pair;
            });
    }
}

}  // namespace

std::span<const std::string_view> integer_registers(Convention convention) {
    static constexpr std::array<std::string_view, 4> kOfWindows = {"RCX", "RDX", "R8", "R9"};
    static constexpr std::array<std::string_view, 6> kOfSystemV = {"RDI", "RSI", "RDX", "RCX", "R8", "R9"};
    if (convention == Convention::SystemV) return kOfSystemV;
    return kOfWindows;
}

bool Arguments::none() const {
    return stack.empty() && std::ranges::all_of(integer, [](std::uint8_t n) { return n == 0; }) && std::ranges::all_of(floating, [](std::uint8_t n) { return n == 0; });
}

std::map<std::uint32_t, Arguments> read(const pe::Image& image, const std::set<std::uint32_t>& starts) {
    Reader reader(image, starts);
    std::map<std::uint32_t, Function> functions;
    std::map<std::uint32_t, std::vector<std::uint32_t>> callers;
    for (const std::uint32_t start : starts) functions.emplace(start, reader.function(start, Convention::Windows));
    // (Windows' own programs say where each function's frame is: they have one convention)
    constexpr std::size_t kExceptionDirectory = 3;
    if (image.directory(kExceptionDirectory).size == 0) {
        const std::set<std::uint32_t> system_v = of_system_v(functions);
        reader.know_system_v(system_v);
        for (const std::uint32_t start : system_v) functions.at(start) = reader.function(start, Convention::SystemV);
    }
    find_endless(reader, functions);
    for (const auto& [start, f] : functions)
        for (const Site& s : f.sites) callers[s.callee].push_back(start);
    // (only the fourth argument stored, and its address taken: `f(a, b, c, ...)`, or `f(a, b, c, d)` with a `&d`. The first is given a fifth somewhere)
    for (auto& [start, f] : functions) {
        if (f.own.convention != Convention::Windows || !f.own.variadic || f.own.named != kWindows - 1) continue;
        const auto from = callers.find(start);
        const bool more = from != callers.end() && std::ranges::any_of(from->second, [&, to = start](std::uint32_t caller) {
            return std::ranges::any_of(functions.at(caller).sites, [&](const Site& s) { return s.callee == to && !s.jump && (s.handed & 1) != 0; });
        });
        if (!more) f.own.variadic = false, f.own.named = 0, f.own.integer[kWindows - 1] = 8;
    }
    find_pairs(functions);
    drop_what_nobody_gives(functions);
    find_results(functions);
    for (auto& [start, f] : functions) one_of_each_number(f.own);
    find_no_results(functions);
    find_floats(functions);
    hand_to_system_calls(functions);
    for (auto& [start, f] : functions)   // (what is called and is no function here, as what is called through a pointer)
        for (const Site& s : f.sites)
            if (!functions.contains(s.callee)) {
                for (std::size_t k = 0; k < kRegisters; ++k)
                    if (s.integer[k] != 0) f.own.maybe_integer |= static_cast<std::uint8_t>(1u << k);
                f.own.maybe_floating |= s.floating;
            }
    std::set<std::uint32_t> work(starts);
    while (!work.empty()) {
        const std::uint32_t callee = *work.begin();
        work.erase(work.begin());
        const auto from = callers.find(callee);
        const auto what = functions.find(callee);
        if (from == callers.end() || what == functions.end()) continue;
        Arguments reads = what->second.own;
        if (reads.convention == Convention::SystemV) reads.maybe_integer &= static_cast<std::uint8_t>(~what->second.unlikely), reads.maybe_floating &= static_cast<std::uint8_t>(~what->second.unlikely_floating);
        for (const std::uint32_t caller : from->second) {
            Function& f = functions.at(caller);
            for (const Site& s : f.sites)
                if (s.callee == callee && take_over(f.own, s, reads)) work.insert(caller);
        }
    }
    std::map<std::uint32_t, Arguments> out;
    for (auto& [start, f] : functions) {
        const std::array<std::uint8_t, kRegisters> here = f.own.integer;
        const std::uint8_t maybe = f.own.convention == Convention::SystemV ? static_cast<std::uint8_t>(f.own.maybe_integer & ~f.unlikely) : f.own.maybe_integer;
        if (f.own.convention == Convention::SystemV) f.own.maybe_floating &= static_cast<std::uint8_t>(~f.unlikely_floating);
        f.own.integer.fill(0);
        if (f.own.convention == Convention::SystemV) {
            f.own.maybe_integer = 0;
            for (std::size_t k = 0; k < kSystemV.size(); ++k) {
                f.own.integer[k] = here[kSystemV[k]];
                if ((maybe >> kSystemV[k] & 1) != 0) f.own.maybe_integer |= static_cast<std::uint8_t>(1u << k);
            }
        } else {
            std::copy_n(here.begin(), kWindows, f.own.integer.begin());
            f.own.maybe_integer = static_cast<std::uint8_t>(maybe & 0xF);
        }
        if (f.own.convention == Convention::Windows) std::fill(f.own.floating.begin() + kWindows, f.own.floating.end(), std::uint8_t{0});
        out.emplace(start, std::move(f.own));
    }
    return out;
}

}  // namespace cb::formats::pe_x64_arguments
