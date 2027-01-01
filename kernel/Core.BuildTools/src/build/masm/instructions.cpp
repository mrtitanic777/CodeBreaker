// Instructions: their operands as Core.Assembler's encoder takes them, the jumps, and the places that the linker fills in.
#include "build/masm/instructions.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "build/masm/assembler.hpp"
#include "build/masm/registers.hpp"
#include "toolchain/x86asm/encode.hpp"
#include "toolchain/x86asm/floats.hpp"

namespace cb::build::own_masm {

namespace {

using Kind = Value::Kind;
using Part = Value::Part;
using namespace x86asm;                     // NOLINT: the encoder's registers, flags and prefixes

// What the encoder writes, kept.
class Kept final : public OutputFormat {
public:
    InstructionEncoder::Encoded out;

    std::string_view fullname() const override { return "kept"; }
    std::string_view shortname() const override { return "bin"; }
    std::string_view extension() const override { return ""; }
    unsigned flags() const override { return OFMT_KEEP_ADDR; }      // (numbers come as such, not as bytes)
    int maxbits() const override { return 32; }
    const std::vector<std::string>& stdmac() const override {
        static const std::vector<std::string> kNone;
        return kNone;
    }
    void init() override {}
    void output(const OutData& d) override {
        if (d.type == OUT_RAWDATA) {
            const auto* const bytes = static_cast<const std::uint8_t*>(d.data);
            out.bytes.insert(out.bytes.end(), bytes, bytes + d.size);
            return;
        }
        const InstructionEncoder::Reference one{static_cast<std::uint32_t>(out.bytes.size()), static_cast<std::uint32_t>(d.size), static_cast<int>(d.tsegment)};
        const bool is_relative = d.type == OUT_RELADDR;
        out.numbers.push_back(one);
        if ((d.type == OUT_ADDRESS && d.tsegment == NO_SEG) || (is_relative && d.tsegment == d.loc.segment)) {
            const std::uint64_t number = d.toffset - (is_relative ? static_cast<std::uint64_t>(d.relbase) : 0);
            for (std::uint64_t i = 0; i < d.size; ++i) out.bytes.push_back(static_cast<std::uint8_t>(i < 8 ? number >> (8 * i) : 0));
            return;
        }
        if (d.type == OUT_ADDRESS || d.type == OUT_SEGMENT || is_relative) out.references.push_back(one);
        out.bytes.insert(out.bytes.end(), d.size, 0);
    }
    void symdef(std::string_view, std::int32_t, std::int64_t, int, std::string_view) override {}
    std::int32_t section(std::optional<std::string_view>, int&) override { return 0; }
    void cleanup() override {}
};

bool is_prefix_byte(std::uint8_t b) { return b == 0x26 || b == 0x2E || b == 0x36 || b == 0x3E || (b >= 0x64 && b <= 0x67) || b == 0xF0 || b == 0xF2 || b == 0xF3; }

// The order of the prefixes: repetition and LOCK, then the address's size, the operand's, the segment.
int order_of(std::uint8_t b) { return b >= 0xF0 ? 0 : b == 0x67 ? 1 : b == 0x66 ? 2 : 3; }

}  // namespace

struct InstructionEncoder::State {
    Assembly assembly;
    Kept kept;
    Encoder encoder{assembly, kept};
    std::string processor;
};

InstructionEncoder::InstructionEncoder() : state_(std::make_unique<State>()) {
    Assembly& as = state_->assembly;
    as.cmd_sb = 16;
    as.masm_mode = true;
    as.error_init();
    for (int i = 0; i < 4; ++i) {           // to the pass that writes
        as.begin_pass();
        if (i < 3) as.error_pass_end();
    }
    as.reset_global_defaults(16);
    as.location.segment = 0;
    as.location.offset = 0;
    as.location.known = true;
}

InstructionEncoder::~InstructionEncoder() = default;

void InstructionEncoder::set_processor(int level, bool) {
    constexpr std::string_view kNames[] = {"8086", "186", "286", "386", "486", "586", "686"};
    const std::string name(kNames[std::clamp(level, 0, 6)]);
    if (name == state_->processor) return;
    state_->processor = name;
    state_->assembly.set_cpu(name);
    state_->assembly.set_cpu("+fpu");
}

void InstructionEncoder::set_width(bool is_32) { is_32_ = is_32; }

InstructionEncoder::Encoded InstructionEncoder::encode(Insn ins) {
    State& s = *state_;
    s.kept.out = {};
    s.assembly.clear_diagnostics();
    s.assembly.erropt.worst = 0;
    ins.bits = static_cast<std::uint8_t>(is_32_ ? 32 : 16);
    ins.times = 1;
    ins.opt = OPTIM_LEVEL_1;
    ins.evex_brerop = -1;
    ins.loc = s.assembly.location;
    Insn sizing = ins;
    const std::int64_t size = s.encoder.insn_size(sizing);
    if (size >= 0) s.encoder.assemble(ins);
    if (size < 0 || s.assembly.erropt.worst >= ERR_NONFATAL) {
        s.kept.out.refusal = "invalid instruction operands";
        for (const Diagnostic& d : s.assembly.diagnostics())
            if (d.severity >= ERR_NONFATAL) s.kept.out.refusal = d.text;
    }
    Encoded out = std::move(s.kept.out);
    const auto end = std::ranges::find_if_not(out.bytes, is_prefix_byte);
    std::stable_sort(out.bytes.begin(), end, [](std::uint8_t a, std::uint8_t b) { return order_of(a) < order_of(b); });
    return out;
}

std::vector<std::uint8_t> InstructionEncoder::real(std::string_view text, bool is_negative, std::uint32_t size) {
    FloatBytes bytes{};
    const Floats floats(state_->assembly);
    if (!floats.float_const(text, is_negative ? -1 : 1, bytes, Floats::float_deffmt(static_cast<int>(size)))) throw Fault{2104, std::string(text)};
    return {bytes.begin(), bytes.begin() + size};
}

void InstructionEncoder::fill(std::uint32_t size, const std::function<void(std::span<const std::uint8_t>)>& put) const {
    // In 32 bits: lea esp,[esp] in its lengths, mov edi,edi, nop; in 16 bits mov ax,ax-like ones are not needed: nop.
    static constexpr std::uint8_t k7[] = {0x8D, 0xA4, 0x24, 0, 0, 0, 0}, k6[] = {0x8D, 0x9B, 0, 0, 0, 0}, k5[] = {5, 0, 0, 0, 0}, k4[] = {0x8D, 0x64, 0x24, 0}, k3[] = {0x8D, 0x49, 0},
                                  k2[] = {0x8B, 0xFF}, k1[] = {0x90};
    static constexpr std::span<const std::uint8_t> kAll[] = {k1, k2, k3, k4, k5, k6, k7};
    static constexpr std::uint8_t k87C0[] = {0x87, 0xDB};
    while (size > 0) {
        const std::span<const std::uint8_t> one = is_32_ ? kAll[std::min(size, 7u) - 1] : size >= 2 ? std::span<const std::uint8_t>(k87C0) : std::span<const std::uint8_t>(k1);
        put(one);
        size -= static_cast<std::uint32_t>(one.size());
    }
}

// ---- Places for the linker

Fixup Assembler::fixup_of(const Value& v, std::uint32_t at, Fixup::Kind kind, bool is_relative) {
    Fixup f;
    f.at = at;
    f.kind = kind;
    f.is_relative = is_relative;
    f.plus = static_cast<std::uint32_t>(v.number);
    f.origin = static_cast<std::uint32_t>(v.origin);
    f.external = v.external;
    f.group = v.group;
    f.segment = v.segment;
    f.is_to_segment = v.is_segment_itself || (v.part == Part::Frame && v.segment != nullptr);
    if (v.is_segment_itself) f.origin = 0;
    f.frame_group = v.frame_group;
    f.frame_segment = v.frame_segment;
    // An offset is counted from what is flat, or from the group its segment is in; a call of another file's name from that name's own.
    const Segment* const in = v.segment != nullptr ? v.segment : v.external != nullptr ? v.external->segment : nullptr;
    if (is_relative && v.external != nullptr) return f;
    if (v.external != nullptr && v.external->type == nullptr && !settings_.is_for_builds) return f;      // (a number of another file)
    if (kind != Fixup::Kind::Segment && (v.is_flat || model_ == Model::Flat || are_offsets_flat_ || (in != nullptr && in->is_flat))) {
        const auto flat = std::ranges::find_if(groups_, [](const auto& g) { return g->is_flat; });
        if (flat != groups_.end()) f.frame_group = flat->get();
    } else if (f.frame_group == nullptr && f.frame_segment == nullptr && !offsets_of_segment_ && in != nullptr && !v.is_segment_itself) {
        f.frame_group = in->group;
    }
    return f;
}

// Where there is no coprocessor, the emulator's library makes interrupts of its instructions: the linker adds the value that it gives these names to
// the first two bytes, and with a segment register written out to the two behind the first, too.
void Assembler::mark_for_emulator(std::string_view name, std::uint32_t from) {
    constexpr std::string_view kMarks[] = {"FIARQQ", "FICRQQ", "FIDRQQ", "FIERQQ", "FISRQQ", "FIWRQQ", "FJARQQ", "FJCRQQ", "FJSRQQ"};
    for (const std::string_view mark : kMarks) {        // (all of them, also when this instruction needs none)
        Symbol& s = symbol(mark);
        if (s.pass == pass_ && s.kind == Symbol::Kind::External && !s.is_soft) continue;
        if (s.pass == pass_ && s.kind != Symbol::Kind::None && !s.is_soft) throw Fault{2005, std::string(mark)};
        s = {.name = std::string(mark), .kind = Symbol::Kind::External, .pass = pass_};
        externals_.push_back(&s);
    }
    if (name.starts_with("fn") && name != "fnop") return;
    Segment& s = here();
    const auto mark = [&](std::string_view with, std::uint32_t at) {
        // (added to what stands there)
        s.fixups.push_back({.at = at, .external = &symbol(with), .plus = s.bytes[at] | std::uint32_t{s.bytes[at + 1]} << 8});
        keep_whole(at, at + 2);
    };
    if (name == "fwait") return mark("FIWRQQ", from);
    for (std::uint32_t at = from + 1; at < std::min(from + 4, s.at); ++at) {
        const std::uint8_t b = s.bytes[at];
        if (b == 0x26 || b == 0x64 || b == 0x65) return mark("FIERQQ", from);
        if (b != 0x2E && b != 0x36 && b != 0x3E) {
            if (b == 0x67) continue;
            break;
        }
        mark(b == 0x2E ? "FICRQQ" : b == 0x36 ? "FISRQQ" : "FIARQQ", from);
        return mark(b == 0x2E ? "FJCRQQ" : b == 0x36 ? "FJSRQQ" : "FJARQQ", from + 1);
    }
    mark("FIDRQQ", from);
}

void Assembler::refer(const Value& v, std::uint32_t at, Fixup::Kind kind, bool is_relative) {
    Segment& s = here();
    if (settings_.is_coff && kind != Fixup::Kind::Offset16 && kind != Fixup::Kind::Offset32) throw Fault{2004, ""};
    if (!settings_.is_for_builds) {
        // (half of a place of 32 bits has to be asked for)
        const Segment* const in = v.segment != nullptr ? v.segment : v.external != nullptr ? v.external->segment : &s;
        if (kind == Fixup::Kind::Offset16 && !is_relative && v.part != Part::LowWord && (in != nullptr ? in->is_32 : s.is_32)) throw Fault{2071, ""};
    }
    s.fixups.push_back(fixup_of(v, at, kind, is_relative));
    list_reference(s.fixups.back());
    keep_whole(at, at + s.fixups.back().width());
    if (v.external != nullptr) use_external(const_cast<Symbol&>(*v.external));
}

// ---- Jumps

namespace {

struct Jump {
    std::string_view name;
    std::uint8_t code;                      // its short form
};
constexpr Jump kJumps[] = {{"jo", 0x70},  {"jno", 0x71}, {"jb", 0x72},  {"jc", 0x72},  {"jnae", 0x72}, {"jae", 0x73}, {"jnb", 0x73}, {"jnc", 0x73}, {"je", 0x74},  {"jz", 0x74},
                           {"jne", 0x75}, {"jnz", 0x75}, {"jbe", 0x76}, {"jna", 0x76}, {"ja", 0x77},   {"jnbe", 0x77}, {"js", 0x78}, {"jns", 0x79}, {"jp", 0x7A},  {"jpe", 0x7A},
                           {"jnp", 0x7B}, {"jpo", 0x7B}, {"jl", 0x7C},  {"jnge", 0x7C}, {"jge", 0x7D},  {"jnl", 0x7D}, {"jle", 0x7E}, {"jng", 0x7E}, {"jg", 0x7F},  {"jnle", 0x7F},
                           {"loopne", 0xE0}, {"loopnz", 0xE0}, {"loope", 0xE1}, {"loopz", 0xE1}, {"loop", 0xE2}, {"jcxz", 0xE3}, {"jecxz", 0xE3},
                           {"loopw", 0xE2},  {"loopd", 0xE2},  {"loopnew", 0xE0}, {"loopned", 0xE0}, {"loopew", 0xE1}, {"looped", 0xE1}};

const Jump* jump_named(std::string_view name) {
    const auto known = std::ranges::find(kJumps, name, &Jump::name);
    return known != std::ranges::end(kJumps) ? known : nullptr;
}

}  // namespace

// CALL, JMP and the conditional ones to a name. False: the operand is a register or a place in memory that holds the address.
bool Assembler::jump_to_name(const std::string& name, const Value& to) {
    const Jump* const conditional = jump_named(name);
    const bool is_call = name == "call", is_jmp = name == "jmp";
    if (conditional == nullptr && !is_call && !is_jmp) return false;
    if (to.kind == Kind::Register || to.has_registers()) return false;
    const bool is_code = to.type != nullptr && to.type->kind == Type::Kind::Code;
    if (to.is_memory && !is_code) return false;
    if (to.frame_register != 0 && !is_code) return false;
    if (to.kind != Kind::Address && !to.is_unknown) throw Fault{2032, ""};

    Segment& s = here();
    const std::uint32_t start = s.at;
    const bool wide = s.is_32;
    const bool is_here = to.segment == &s && to.external == nullptr;
    const auto put = [&](std::initializer_list<std::uint8_t> bytes) { put_bytes(std::vector<std::uint8_t>(bytes)); };

    // Far ones: the name is far or said to be, or it stands in a segment of its own.
    bool is_far_place = to.type != nullptr && is_far(to.type->distance);
    if (conditional == nullptr && is_far_place && !to.is_short) {
        const bool is_wide_place = to.type->distance == Distance::Far32 || (to.type->name == "far" && wide);
        // (a far call within the segment is PUSH CS and a near one)
        if (is_call && is_here && !to.has_own_type && !is_wide_place) {
            put({0x0E});
            const std::uint32_t end = s.at + 3;
            const std::int64_t by = to.number - end;
            put({0xE8, static_cast<std::uint8_t>(by), static_cast<std::uint8_t>(by >> 8)});
            return true;
        }
        if (is_jmp && is_here && !to.has_own_type) {
            is_far_place = false;
        } else {
            if (is_wide_place != wide) put({0x66});
            put({static_cast<std::uint8_t>(is_call ? 0x9A : 0xEA)});
            const std::uint32_t at = s.at;
            put_number(0, is_wide_place ? 6 : 4);
            refer(to, at, is_wide_place ? Fixup::Kind::Far32 : Fixup::Kind::Far16, false);
            return true;
        }
    }

    // A near one: how many bytes its distance takes grows from pass to pass and never shrinks.
    const bool is_loop = conditional != nullptr && conditional->code >= 0xE0;
    const bool is_said_near = to.has_own_type && is_code && !to.is_short;
    const std::uint32_t near_size = wide ? 4 : 2;
    bool is_short = false;
    if (!is_call) {
        const std::size_t number = jumps_++;
        if (jump_sizes_.size() <= number) jump_sizes_.resize(number + 1, 0);
        if (to.is_short || is_loop) {
            is_short = true;
        } else if (!is_said_near && is_here) {
            const std::int64_t by = to.number - (static_cast<std::int64_t>(start) + 2);
            // (a name not seen yet: short until it is known; one that comes later moves with what stands between)
            const bool fits = to.is_unknown || (by >= -128 && by <= 127);
            if (!fits && pass_ > 1) jump_sizes_[number] = 1;
            is_short = jump_sizes_[number] == 0;
        } else if (to.is_unknown && !is_said_near) {
            is_short = jump_sizes_[number] == 0;
        }
    }
    if (is_loop) {
        const bool needs_width = (name == "jcxz" && wide) || (name == "jecxz" && !wide) || (name.starts_with("loop") && name.ends_with('w') && wide) ||
                                 (name.starts_with("loop") && name.ends_with('d') && !wide);
        if (needs_width) put({0x67});
    }
    if (is_short) {
        put({conditional != nullptr ? conditional->code : std::uint8_t{0xEB}, 0});
        const std::int64_t by = to.number - static_cast<std::int64_t>(s.at);
        if (is_here || to.is_unknown) {
            if ((by < -128 || by > 127) && !to.is_unknown && !has_moved_) throw Fault{2075, std::to_string(by > 0 ? by - 127 : -128 - by)};
            s.bytes[s.at - 1] = static_cast<std::uint8_t>(by);
            if (listing_) listing_->correct(s.at - 1, s.bytes[s.at - 1]);
        } else {
            refer(to, s.at - 1, Fixup::Kind::Low8, true);
        }
        return true;
    }
    if (conditional != nullptr && cpu_ < 3) {
        // (no far-reaching conditional jumps before the 386: the opposite one over a JMP)
        if (!has_ljmp_) throw Fault{2075, ""};
        put({static_cast<std::uint8_t>(conditional->code ^ 1), static_cast<std::uint8_t>(1 + near_size), 0xE9});
    } else if (conditional != nullptr) {
        put({0x0F, static_cast<std::uint8_t>(conditional->code + 0x10)});
    } else {
        put({static_cast<std::uint8_t>(is_call ? 0xE8 : 0xE9)});
    }
    const std::uint32_t at = s.at;
    const std::int64_t by = to.number - (static_cast<std::int64_t>(at) + near_size);
    if (is_here) {
        put_number(by, near_size);
    } else {
        put_number(0, near_size);
        if (!to.is_unknown) refer(to, at, wide ? Fixup::Kind::Offset32 : Fixup::Kind::Offset16, true);
    }
    return true;
}

// ---- Instructions

namespace {

constexpr std::pair<std::string_view, std::pair<int, int>> kPrefixes[] = {
    {"rep", {PPS_REP, P_REP}},     {"repe", {PPS_REP, P_REPE}},   {"repz", {PPS_REP, P_REPZ}},   {"repne", {PPS_REP, P_REPNE}},
    {"repnz", {PPS_REP, P_REPNZ}}, {"lock", {PPS_LOCK, P_LOCK}},
};

// The string instructions that can be written with operands: those say only how wide they are, and which segment is read.
constexpr std::string_view kStrings[] = {"movs", "cmps", "stos", "lods", "scas", "ins", "outs", "xlat"};

// How many operands a string instruction has when they are written, and what each may be. `own_size` is that of MOVSW and the like, 0 for MOVS.
// (wasm lets sizes that differ and any port pass, and builds made for it stay as they are)
void check_string_operands(std::string_view name, std::uint32_t own_size, const std::vector<Value>& values, bool is_for_builds) {
    if (name == "xlat") {
        if (values.size() > 1) throw Fault{2070, ""};
        if (!values.empty() && values[0].kind != Kind::Address) throw Fault{2150, ""};
        return;
    }
    const bool has_port = name == "ins" || name == "outs";
    const std::size_t count = has_port || name == "movs" || name == "cmps" ? 2 : 1;
    if (values.size() > count) throw own_size != 0 ? Fault{2141, ""} : Fault{2008, ","};
    if (values.size() < count) throw own_size != 0 ? Fault{2009, ""} : Fault{2008, "in instruction"};
    std::uint32_t size = own_size;
    for (std::size_t i = 0; i < count; ++i) {
        const Value& v = values[i];
        if (has_port && i == (name == "ins" ? 1U : 0U)) {
            if (v.kind != Kind::Register || (v.reg != R_DX && !is_for_builds)) throw Fault{2070, ""};
            continue;
        }
        if (v.kind != Kind::Address) throw Fault{2070, ""};
        if (is_for_builds || v.type == nullptr || v.type->kind == Type::Kind::Code || v.type->size == 0) continue;
        if (size != 0 && size != v.type->size) throw Fault{2070, ""};
        size = v.type->size;
    }
}

constexpr std::string_view kSumsOfTwo[] = {"fadd", "fmul", "fsub", "fsubr", "fdiv", "fdivr"};

// The coprocessor's sums name both registers or none, and what compares, loads or exchanges names one.
void check_coprocessor_operands(std::string_view name, const std::vector<Value>& values, bool is_for_builds) {
    constexpr std::string_view kPops[] = {"faddp", "fmulp", "fsubp", "fsubrp", "fdivp", "fdivrp"},
                               kOfOne[] = {"fcom", "fcomp", "fucom", "fucomp", "fxch", "fld"};
    const bool pops = is_among(kPops, name), has_register = !values.empty() && values[0].kind == Kind::Register;
    if ((values.size() == 1 && has_register && (pops || is_among(kSumsOfTwo, name))) || (values.empty() && pops && !is_for_builds) || (values.size() == 2 && has_register && is_among(kOfOne, name)))
        throw Fault{2152, ""};
}

// Those whose memory operand has no size that matters.
constexpr std::string_view kFarLoads[] = {"lds", "les", "lss", "lfs", "lgs"};
constexpr std::string_view kSizeless[] = {"lea",  "lds",   "les",    "lss",     "lfs",   "lgs",    "lgdt",   "lidt",  "sgdt",   "sidt",  "bound",  "invlpg", "fldenv", "fstenv", "fnstenv",
                                          "fsave", "fnsave", "frstor", "fxsave", "fxrstor", "cmpxchg8b"};
constexpr std::string_view kWordStatus[] = {"fldcw", "fstcw", "fnstcw", "fstsw", "fnstsw", "lldt", "ltr", "sldt", "str", "verr", "verw", "lmsw", "smsw"};

constexpr std::string_view kSums[] = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};

OpFlags size_flag(std::uint32_t size) {
    switch (size) {
    case 1: return opf::BITS8;
    case 2: return opf::BITS16;
    case 4: return opf::BITS32;
    case 8: return opf::BITS64;
    case 10: return opf::BITS80;
    case 16: return opf::BITS128;
    default: return 0;
    }
}

void set_size_known(Operand& op) {
    const std::int64_t n = op.offset;
    op.type |= opf::IMM_KNOWN;
    if (n == 1) op.type |= opf::UNITY;
    if (n >= -16 && n <= 15) op.type |= opf::FOURBITS;
    if (static_cast<std::int32_t>(n) == static_cast<std::int8_t>(n)) op.type |= opf::SBYTEDWORD;
    if (static_cast<std::int16_t>(n) == static_cast<std::int8_t>(n)) op.type |= opf::SBYTEWORD;
    if (static_cast<std::uint64_t>(n) == static_cast<std::uint32_t>(n)) op.type |= opf::UDWORD;
    if (n == static_cast<std::int32_t>(n)) op.type |= opf::SDWORD;
}

}  // namespace

bool Assembler::instruction(const std::string&, Cursor& c) {
    struct Scope {                          // (the bytes written meanwhile are an instruction's)
        bool& is_on;
        const bool before = std::exchange(is_on, true);
        ~Scope() { is_on = before; }
    } const scope{in_instruction_};
    Insn ins;
    std::string name;
    for (;;) {
        const Word& w = c.peek();
        if (w.kind != Word::Kind::Name) return false;
        name = w.small;
        c.take();
        const auto prefix = std::ranges::find(kPrefixes, std::string_view(name), &std::pair<std::string_view, std::pair<int, int>>::first);
        if (prefix != std::ranges::end(kPrefixes)) {
            ins.prefixes[static_cast<std::size_t>(prefix->second.first)] = prefix->second.second;
            if (c.is_end()) {               // alone on its line
                put_number(name == "lock" ? 0xF0 : name == "repne" || name == "repnz" ? 0xF2 : 0xF3, 1);
                return true;
            }
            continue;
        }
        // es: movsb
        if (const int reg = register_named(name); is_segment_register(reg) && c.is_mark(":")) {
            c.take();
            ins.prefixes[PPS_SEG] = reg;
            continue;
        }
        break;
    }

    // The names that are not the encoder's.
    if (name == "ret" || name == "retn" || name == "retf" || name == "iret" || name == "iretd") {
        code_begins();
        if (return_statement(name, c)) return true;
    }
    const bool wide = here().is_32;
    std::uint32_t pushed = 0;               // PUSHW, PUSHD
    if (name == "wait") name = "fwait";
    else if (name == "sal") name = "shl";
    else if (name == "xlatb") name = "xlat";
    else if (name == "pushw" || name == "pushd") {
        pushed = name == "pushw" ? 2 : 4;
        name = "push";
    }
    // MOVSD with its operands is MOVS that says its size itself. (MOVSD XMM0, ... is another one.)
    std::uint32_t string_size = 0;
    if (!c.is_end() && name.size() > 3 && is_among(kStrings, std::string_view(name).substr(0, name.size() - 1)) && !c.peek().small.starts_with("xmm")) {
        string_size = name.back() == 'b' ? 1 : name.back() == 'w' ? 2 : name.back() == 'd' ? 4 : 0;
        if (string_size != 0) name.pop_back();
    }
    const bool is_string = is_among(kStrings, std::string_view(name));
    if (jump_named(name) == nullptr && !is_string) {
        TokenVal found;
        if (token_hash(name, found) != static_cast<int>(TokenType::INSN)) return false;
        ins.opcode = static_cast<Opcode>(found.integer);
        if (opcode_is_db(ins.opcode) || ins.opcode == I_EQU) return false;
    }
    code_begins();

    std::vector<Value> values;
    if (!c.is_end()) {
        do {
            values.push_back(expression(c));
        } while (c.take_mark(","));
        if (!c.is_end()) throw Fault{2008, c.peek().text};
    }
    if (values.size() == 1 && jump_to_name(name, values[0])) return true;
    if (jump_named(name) != nullptr) throw Fault{2070, name};
    if (values.size() > MAX_OPERANDS) throw Fault{2070, name};
    for (Value& v : values)
        if (v.kind == Kind::Type) {
            v = Value{.number = v.type->size};
        }

    if (is_string) check_string_operands(name, string_size, values, settings_.is_for_builds);
    else if (name.starts_with('f')) check_coprocessor_operands(name, values, settings_.is_for_builds);
    if (is_string) {
        if (name == "xlat") {
            ins.opcode = I_XLATB;
            if (!values.empty())
                if (const int reg = override_of(values[0])) ins.prefixes[PPS_SEG] = reg;
        } else {
            std::uint32_t size = 0;
            const Value* source = nullptr;
            for (const Value& v : values) {
                if (v.kind == Kind::Register && name != "ins" && name != "outs") size = size_of_register(v.reg);
                if (v.kind != Kind::Address) continue;
                if (v.type != nullptr) size = v.type->size;
                const bool is_destination = v.base == R_DI || v.index == R_DI || v.base == R_EDI || v.index == R_EDI || v.frame_register == R_ES;
                if (!is_destination || name == "lods" || name == "outs") source = &v;
                if (v.has_registers() && (is_wide_register(v.base != 0 ? v.base : v.index) != wide)) ins.prefixes[PPS_ASIZE] = wide ? P_A16 : P_A32;
            }
            if (string_size != 0) size = string_size;
            if (size != 1 && size != 2 && size != 4) throw Fault{2023, ""};
            if (source != nullptr && name != "stos" && name != "scas" && name != "ins")
                if (const int reg = override_of(*source)) ins.prefixes[PPS_SEG] = reg;
            name += size == 1 ? 'b' : size == 2 ? 'w' : 'd';
            TokenVal found;
            token_hash(name, found);
            ins.opcode = static_cast<Opcode>(found.integer);
        }
        values.clear();
    }

    // MASM's own forms.
    if (name == "int" && values.size() == 1 && values[0].is_number() && values[0].number == 3) {
        put_number(0xCC, 1);
        return true;
    }
    if ((name == "xchg" || name == "test") && values.size() == 2) {
        // (the encoder takes the second for the register that is written into the instruction)
        if ((settings_.is_for_builds || name == "test") && values[0].kind == Kind::Register && values[1].kind == Kind::Register) std::swap(values[0], values[1]);
    }
    if (values.empty() && name.size() == 4 && name[0] == 'f') {     // FADD alone: the first two of the stack, and one is taken off
        constexpr std::string_view kTwo[] = {"fadd", "fsub", "fmul", "fdiv"};
        if (is_among(kTwo, std::string_view(name))) {
            TokenVal found;
            token_hash(name + "p", found);
            ins.opcode = static_cast<Opcode>(found.integer);
        }
    }
    if (values.empty() && (name == "fsubr" || name == "fdivr")) {
        TokenVal found;
        token_hash(name + "p", found);
        ins.opcode = static_cast<Opcode>(found.integer);
    }

    const bool is_sizeless = is_among(kSizeless, std::string_view(name));
    const bool is_word_status = is_among(kWordStatus, std::string_view(name));
    // A segment register beside something said to be of 16 bits: in 32 bits that is written, though it changes nothing.
    if (name == "mov" && values.size() == 2) {
        for (std::size_t i = 0; i < 2; ++i) {
            if (values[i].kind != Kind::Register || !is_segment_register(values[i].reg)) continue;
            Value& other = values[1 - i];
            const std::uint32_t size = other.kind == Kind::Register ? size_of_register(other.reg) : other.type != nullptr ? other.type->size : 0;
            if (size == 2 && wide) ins.prefixes[PPS_OSIZE] = P_O16;
            if (size == 4 && !wide) ins.prefixes[PPS_OSIZE] = P_O32;
            if (size == 4 && other.kind == Kind::Address) {
                static const Type kWord{.kind = Type::Kind::Number, .name = "word", .size = 2};
                other.type = &kWord;
            }
        }
    }
    // PUSHF and POPF stay the ones of 16 bits in 32 (our builds' way: PUSHA and POPA, too).
    if (wide && values.empty() && (name == "pushf" || name == "popf" || (settings_.is_for_builds && (name == "pusha" || name == "popa")))) ins.prefixes[PPS_OSIZE] = P_O16;
    // How wide the registers and the memory among them are.
    std::uint32_t common = 0;
    for (const Value& v : values)
        if (v.kind == Kind::Register && !is_segment_register(v.reg)) common = std::max(common, size_of_register(v.reg));
    std::vector<const Value*> targets;      // what the encoder's numbers stand for
    for (std::size_t i = 0; i < values.size(); ++i) {
        Value& v = values[i];
        Operand& op = ins.oprs[i];
        op.basereg = op.indexreg = -1;
        op.segment = op.wrt = NO_SEG;
        op.opidx = static_cast<std::uint8_t>(i);
        if (v.kind == Kind::Register) {
            op.type = opf::REGISTER | kind_of_register(v.reg);
            op.basereg = v.reg;
            op.xsize = op.type & SIZE_MASK;
            continue;
        }
        const auto lead = [&](const Value& to) {
            targets.push_back(&to);
            op.segment = static_cast<std::int32_t>(2 * targets.size());
        };
        const bool is_memory = v.kind == Kind::Address && v.part == Part::Place && (v.is_memory || v.has_registers() || v.frame_register != 0 || (v.type != nullptr && v.type->kind != Type::Kind::Code));
        if (!is_memory) {
            if (v.kind == Kind::Real) throw Fault{2050, ""};
            op.type = opf::IMM_NORMAL;
            op.offset = v.number;
            if (v.leads_somewhere() || v.is_unknown) {
                if (v.part == Part::Place && v.type != nullptr && v.type->kind == Type::Kind::Code && !v.is_unknown) v.part = Part::Offset;
                lead(v);
                // (a relocated number has the size of what it goes to)
                if (v.part == Part::Low || v.part == Part::High) op.type |= opf::BITS8;
                else if (v.part == Part::Frame || v.part == Part::LowWord) {
                    if (name == "push" && !wide && cpu_ >= 1) op.type |= opf::BITS16;
                } else if (name == "push" && !wide) op.type |= opf::BITS16;
            } else {
                op.opflags |= OPFLAG_SIMPLE;
                std::uint32_t size = common;
                for (const Value& other : values)
                    if (other.kind == Kind::Address && other.part == Part::Place && other.type != nullptr && size == 0) size = other.type->size;
                // (0FFF8h beside a word is -8)
                if (size == 2 && op.offset >= 0x8000 && op.offset <= 0xFFFF) op.offset -= 0x10000;
                if (size == 4 && op.offset >= 0x80000000LL && op.offset <= 0xFFFFFFFFLL) op.offset -= 0x100000000LL;
                if (size != 0 && size < 4) {
                    const std::int64_t most = std::int64_t{1} << (8 * size);
                    const bool is_shift = name == "shl" || name == "shr" || name == "sar" || name == "rol" || name == "ror" || name == "rcl" || name == "rcr" || name == "in" || name == "out";
                    if (!is_shift && (v.number >= most || v.number < -most)) throw Fault{2071, ""};
                }
                // (nor is CMP AX, WORD PTR 2 written with a byte)
                const bool is_said = v.has_own_type && (name == "imul" || is_among(kSums, std::string_view(name)));
                bool is_long = (v.is_late || v.is_difference || is_said) && !settings_.is_for_builds;
                if (name == "push" && pushed == 0) {
                    // PUSH WORD PTR 5 and PUSH DWORD PTR 5 hold the whole number, not a byte of it.
                    const std::uint32_t said = v.has_own_type && v.type != nullptr ? v.type->size : 0;
                    if (said == 1) op.offset = static_cast<std::int8_t>(v.number);
                    if (said == 2) op.offset = static_cast<std::int16_t>(v.number);
                    if (said == 4) op.offset = static_cast<std::int32_t>(v.number);
                    is_long |= said == 2 || said == 4;
                    if (said == 2 || said == 4) pushed = said;
                    // (in 16 bits a negative number is a word, 0FFFFFFFFh is -1, and 0FFFFh a word)
                    if (said == 0 && !wide && !settings_.is_for_builds) {
                        if (v.number < 0 || (v.number >= 0xFFFF8000LL && v.number <= 0xFFFFFFFFLL)) {
                            op.offset = static_cast<std::int16_t>(v.number);
                            pushed = 2;
                        }
                        is_long |= v.number >= 0xFF80 && v.number <= 0xFFFF;
                    }
                }
                if (is_long) op.type |= opf::IMM_KNOWN | opf::UDWORD | opf::SDWORD;      // (no byte that would be made wide)
                else set_size_known(op);
                // ADD AX, 5 with the number in a byte, though that is no shorter than the form for AX alone
                if (i == 1 && size == 2 && values[0].kind == Kind::Register && values[0].reg == R_AX && op.offset >= -128 && op.offset <= 127 && !is_long && is_among(kSums, std::string_view(name)))
                    op.type |= opf::BITS8;
                else if (v.has_own_type && v.type != nullptr) op.type |= size_flag(v.type->size) | opf::STRICT_;
                if (name == "push") {
                    std::uint32_t width = pushed;
                    // (wasm takes any negative number for one of 32 bits: sources written for it mean that)
                    if (width == 0 && !wide && !v.has_own_type && (v.number > 0xFFFF || v.number < (settings_.is_for_builds ? 0 : -0x8000)) && cpu_ >= 3) width = 4;
                    if (width != 0) op.type |= size_flag(width);
                }
            }
            op.xsize = op.type & SIZE_MASK;
            continue;
        }

        // A place in memory.
        if (!settings_.is_for_builds && v.type != nullptr && i == 1 && values[0].kind == Kind::Register && is_among(kFarLoads, std::string_view(name))) {
            // (wasm takes any size here, and so do the builds)
            if (v.type->kind == Type::Kind::Code) throw Fault{2070, name};
            if (v.type->size != size_of_register(values[0].reg) + 2) throw Fault{2022, name};
        }
        op.type = opf::MEMORY_ANY;
        std::uint32_t size = v.type != nullptr && !is_sizeless ? v.type->size : 0;
        if (size == 0 && !is_sizeless)      // MOV [BX], WORD PTR 5
            for (const Value& other : values)
                if (other.is_number() && other.has_own_type && other.type != nullptr) size = other.type->size;
        if ((name == "lar" || name == "lsl") && size == 4) size = 0;
        if (is_word_status) size = 2;
        if (name == "call" || name == "jmp") {
            const bool is_code = v.type != nullptr && v.type->kind == Type::Kind::Code;
            bool is_far_place = is_code ? is_far(v.type->distance) : false;
            if (v.type != nullptr && !is_code) {
                if (v.type->kind == Type::Kind::Pointer) is_far_place = is_far(v.type->distance);
                else is_far_place = wide ? size == 6 : size == 4;
                if (size == 6) op.type |= opf::BITS32;
            }
            if (is_far_place) op.type |= opf::FAR_;
            else op.type |= opf::NEAR_ | (size == 2 ? opf::BITS16 : size == 4 ? opf::BITS32 : 0);
        } else {
            if (size == 6) size = 0;
            op.type |= size_flag(size);
            if (size == 0 && !is_sizeless && !is_word_status && common == 0) {
                bool has_number = false;
                for (const Value& other : values) has_number |= other.is_number();
                if (has_number || values.size() == 1) {
                    if (name == "push" || name == "pop") op.type |= wide ? opf::BITS32 : opf::BITS16;
                    else if (name[0] != 'f') throw Fault{2023, ""};
                }
            }
        }
        if (const int reg = name == "lea" && v.frame_register == 0 && !settings_.is_for_builds ? 0 : override_of(v)) {      // (LEA reads nothing)
            ins.prefixes[PPS_SEG] = reg;
            if (reg == R_FS) op.eaflags |= EAF_FS;
            if (reg == R_GS) op.eaflags |= EAF_GS;
        }
        if ((op.eaflags & (EAF_FS | EAF_GS)) == 0) op.eaflags |= EAF_NOTFSGS;
        op.offset = v.number;
        op.basereg = v.base != 0 ? v.base : -1;
        op.indexreg = v.index != 0 ? v.index : -1;
        op.scale = v.index != 0 ? v.scale : 0;
        if (v.scale != 1 || v.base == 0) op.eaflags |= EAF_TIMESTWO;
        if (v.base != 0) {
            op.hintbase = v.base;
            op.hinttype = EAH_MAKEBASE;
            op.type &= kind_of_register(v.base) | ~opf::RN_L16;
        } else if (v.index != 0) {
            op.hintbase = v.index;
            op.hinttype = EAH_NOTBASE;
        } else {
            op.type |= opf::MEM_OFFS;
        }
        if (v.index != 0) op.type &= kind_of_register(v.index) | ~opf::RN_L16;
        if (v.leads_somewhere() || v.is_unknown) {
            lead(v);
            // (the whole distance is written, whatever it is)
            const bool is_wide_place = v.has_registers() ? is_wide_register(v.base != 0 ? v.base : v.index)
                                       : v.segment != nullptr ? v.segment->is_32
                                       : v.external != nullptr && v.external->segment != nullptr ? v.external->segment->is_32 : wide;
            op.disp_size = is_wide_place ? 32 : 16;
            op.eaflags |= EAF_WORDOFFS;
            if (!v.has_registers() && is_wide_place != wide) ins.prefixes[PPS_ASIZE] = is_wide_place ? P_A32 : P_A16;
        } else if (v.is_late && !settings_.is_for_builds && v.has_registers()) {
            const bool is_wide_place = is_wide_register(v.base != 0 ? v.base : v.index);
            op.disp_size = is_wide_place ? 32 : 16;
            op.eaflags |= EAF_WORDOFFS;
            if (!is_wide_place) op.offset = static_cast<std::int16_t>(op.offset);
        } else if (!v.has_registers()) {
            // (the builds' own way: as the segment is, and wide where the number needs it)
            const bool is_wide_place = settings_.is_for_builds ? wide || v.number > 0xFFFF : is_number_wide_in(v.frame_register != 0 ? v.frame_register : R_DS);
            if (is_wide_place != wide) ins.prefixes[PPS_ASIZE] = is_wide_place ? P_A32 : P_A16;
            op.disp_size = is_wide_place ? 32 : 16;
            if (!is_wide_place) op.offset = static_cast<std::int16_t>(op.offset);
        } else if (!is_wide_register(v.base != 0 ? v.base : v.index)) {
            op.offset = static_cast<std::int16_t>(op.offset);
        }
        const OpFlags known_size = op.type & SIZE_MASK;
        if (known_size == 0 || known_size == opf::BITS16) op.type |= opf::RM_SEL;
        op.xsize = known_size;
    }
    ins.operands = static_cast<std::uint8_t>(values.size());

    InstructionEncoder::Encoded made = encoder_->encode(ins);
    if (!made.refusal.empty()) {
        // (which of the two it is: a fault of the operands, or of the processor)
        const bool is_processor = made.refusal.find("processor") != std::string::npos || made.refusal.find("cpu") != std::string::npos || made.refusal.find("CPU") != std::string::npos;
        const bool is_mismatch = made.refusal.find("mismatch") != std::string::npos;
        throw Fault{is_processor ? 2085 : is_mismatch ? 2022 : 2070, name};
    }
    if (wide && cpu_ < 3 && !values.empty() && name != "smsw") {
        // (16 bits in a segment of 32 need a prefix that the older processors do not have)
        constexpr std::string_view kBeforeWidth = "\x26\x2E\x36\x3E\x64\x65\x67\xF0\xF2\xF3";
        const auto first = std::ranges::find_if(made.bytes, [&](std::uint8_t b) { return kBeforeWidth.find(static_cast<char>(b)) == std::string_view::npos; });
        if (first != made.bytes.end() && *first == 0x66) throw Fault{2087, ""};
    }
    // Of two registers either can be written first; the two assemblers choose the other way here.
    if (values.size() == 2 && values[0].kind == Kind::Register && values[1].kind == Kind::Register &&
        (settings_.is_for_builds ? name == "sbb" : name == "cmp" && size_of_register(values[0].reg) == 1)) {
        std::uint8_t& code = made.bytes.at(made.bytes.size() - 2);
        std::uint8_t& both = made.bytes.back();
        code ^= 2;
        both = static_cast<std::uint8_t>((both & 0xC0) | (both & 7) << 3 | (both >> 3 & 7));
    }
    // ST with itself has two forms: MASM's is the one that leaves its result in ST.
    if (!settings_.is_for_builds && is_among(kSumsOfTwo, std::string_view(name)) && made.bytes.size() >= 2 && made.bytes.at(made.bytes.size() - 2) == 0xDC && (made.bytes.back() & 0xC7) == 0xC0) {
        made.bytes.at(made.bytes.size() - 2) = 0xD8;
        if (name[1] == 's' || name[1] == 'd') made.bytes.back() ^= 8;       // (the two subtractions, and the two divisions, are the other way round there)
    }
    Segment& s = here();
    const bool is_coprocessor = !made.bytes.empty() && name[0] == 'f' && (!name.starts_with("fn") || (name == "fnop" && !settings_.is_for_builds));
    const bool has_wait = !made.bytes.empty() && made.bytes[0] == 0x9B;
    if (has_wait && made.bytes.size() > 3 && made.bytes[2] == 0x67) std::swap(made.bytes[1], made.bytes[2]);       // (the width of the address stands before the segment)
    const bool is_emulated = name[0] == 'f' && is_emulated_ && !s.is_32;
    const std::uint32_t before = s.at;
    if (is_emulated && name == "fwait") put_number(0x90, 1);
    else if (is_coprocessor && (encoder_->waits() || is_emulated) && !has_wait) put_number(0x9B, 1);
    const std::uint32_t start = s.at;
    // (each number by itself: the listing shows it whole)
    std::uint32_t done = 0;
    for (const InstructionEncoder::Reference& r : made.numbers) {
        put_bytes(std::span(made.bytes).subspan(done, r.at - done));
        put_bytes(std::span(made.bytes).subspan(r.at, r.size), true);
        done = r.at + r.size;
    }
    put_bytes(std::span(made.bytes).subspan(done));
    if (is_emulated) mark_for_emulator(name, before);
    for (const InstructionEncoder::Reference& r : made.references) {
        const std::size_t which = static_cast<std::size_t>(r.target) / 2;
        if (which == 0 || which > targets.size()) continue;
        const Value& to = *targets[which - 1];
        if (to.is_unknown) continue;
        Fixup::Kind kind = r.size == 1 ? Fixup::Kind::Low8 : r.size == 2 ? Fixup::Kind::Offset16 : Fixup::Kind::Offset32;
        if (to.part == Part::Frame) kind = Fixup::Kind::Segment;
        else if (to.part == Part::High) kind = Fixup::Kind::High8;
        else if (to.part == Part::HighWord) throw Fault{2199, "HIGHWORD"};
        refer(to, start + r.at, kind, false);
    }
    return true;
}

}  // namespace cb::build::own_masm
