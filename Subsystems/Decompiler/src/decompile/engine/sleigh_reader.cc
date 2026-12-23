// decompile/engine/sleigh_reader.cc -- see sleigh_reader.hh. Built with the core (its own flags), so the core's headers stay here.

#include "decompile/engine/sleigh_reader.hh"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <mutex>
#include <shared_mutex>
#include <cstring>
#include <sstream>
#include <stdexcept>

#include "decompile/engine/core/cpp/loadimage.hh"
#include "decompile/engine/core/cpp/opcodes.hh"
#include "decompile/engine/core/cpp/sleigh.hh"
#include "decompile/engine/core/cpp/slghpatexpress.hh"
#include "decompile/engine/core/cpp/slghsymbol.hh"
#include "decompile/engine/sleigh_compiled.hh"
#include "decompile/engine/sleigh_detail.hh"

namespace cb::decompile::sleigh {
namespace {

// The bytes being read, as the translator asks for them (zero outside the window).
class Window : public ghidra::LoadImage {
public:
    Window() : LoadImage("codebreaker") {}
    void set(const std::uint8_t* data, std::size_t size, std::uint64_t base) {
        data_ = data;
        size_ = size;
        base_ = base;
    }
    void loadFill(ghidra::uint1* ptr, ghidra::int4 size, const ghidra::Address& addr) override {
        const std::uint64_t start = addr.getOffset();
        for (ghidra::int4 i = 0; i < size; ++i) {
            const std::uint64_t at = start + static_cast<std::uint64_t>(i);
            ptr[i] = at >= base_ && at - base_ < size_ ? data_[at - base_] : 0;
        }
    }
    std::string getArchType() const override { return "codebreaker"; }
    void adjustVma(long) override {}

private:
    const std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0;
    std::uint64_t base_ = 0;
};

class Text : public ghidra::AssemblyEmit {
public:
    void dump(const ghidra::Address&, const std::string& mnem, const std::string& body) override {
        mnemonic = mnem;
        operands = body;
    }
    void dumpView(const ghidra::Address&, std::string_view mnem, std::string_view body) override {
        mnemonic = mnem;
        operands = body;
    }
    std::string mnemonic, operands;
};

// The way out of an instruction, from its p-code.
class FlowOf : public ghidra::PcodeEmit {
public:
    FlowOf(std::uint64_t here, std::uint64_t next, std::uint64_t unit = 1) : here_(here), next_(next), unit_(unit) {}   // (unit: the bytes of one address of the code space)
    void dump(const ghidra::Address&, ghidra::OpCode op, ghidra::VarnodeData*, ghidra::VarnodeData* vars, ghidra::int4) override {
        // A conditional branch to the instruction itself (a repeat: LDIR, REP MOVS) or to the next one, with more p-code after it (ARM's
        // condition on any instruction, a conditional RET's test), is no way out: it makes the way out after it conditional. With
        // nothing after it, it is the instruction's own branch (JR NZ to the next instruction). A branch to a p-code label is inside.
        if (pending_) {   // (something follows the conditional branch to here or next: it was a test)
            pending_ = false;
            conditional = true;
            flow = Flow::Next, target.reset();
        }
        const bool label = vars != nullptr && vars[0].space->getType() == ghidra::IPTR_CONSTANT;
        switch (op) {
            case ghidra::CPUI_BRANCH:
                if (!label) set(Flow::Jump, vars[0].offset / unit_);   // (a fixed address of a word-addressed space comes as bytes)
                break;
            case ghidra::CPUI_CBRANCH:
                if (label) conditional = true;
                else {
                    set(Flow::Branch, vars[0].offset / unit_);
                    if (vars[0].offset / unit_ == here_ || vars[0].offset / unit_ == next_) pending_ = true;
                }
                break;
            case ghidra::CPUI_CALL: set(Flow::Call, vars[0].offset / unit_); break;
            case ghidra::CPUI_CALLIND: set(Flow::CallIndirect, std::nullopt); break;
            case ghidra::CPUI_RETURN: set(Flow::Return, std::nullopt); break;
            case ghidra::CPUI_BRANCHIND: set(Flow::Indirect, std::nullopt); break;
            default: break;
        }
    }
    Flow result() const {
        // a return or jump that a test inside the instruction may skip falls through to the next instruction
        if (conditional && (flow == Flow::Return || flow == Flow::Indirect)) return Flow::Next;
        if (conditional && flow == Flow::Jump) return Flow::Branch;
        return flow;
    }
    Flow flow = Flow::Next;
    std::optional<std::uint64_t> target;
    bool conditional = false;

private:
    void set(Flow f, std::optional<std::uint64_t> t) {
        flow = f;
        target = t;
    }
    std::uint64_t here_, next_, unit_;
    bool pending_ = false;
};

// The operations' numbers are the core's.
static_assert(static_cast<unsigned>(Op::Copy) == ghidra::CPUI_COPY && static_cast<unsigned>(Op::Return) == ghidra::CPUI_RETURN);
static_assert(static_cast<unsigned>(Op::IntSRem) == ghidra::CPUI_INT_SREM && static_cast<unsigned>(Op::BoolOr) == ghidra::CPUI_BOOL_OR);
static_assert(static_cast<unsigned>(Op::FloatLessEqual) == ghidra::CPUI_FLOAT_LESSEQUAL && static_cast<unsigned>(Op::FloatNan) == ghidra::CPUI_FLOAT_NAN);
static_assert(static_cast<unsigned>(Op::FloatRound) == ghidra::CPUI_FLOAT_ROUND && static_cast<unsigned>(Op::Piece) == ghidra::CPUI_PIECE);
static_assert(static_cast<unsigned>(Op::Subpiece) == ghidra::CPUI_SUBPIECE && static_cast<unsigned>(Op::Insert) == ghidra::CPUI_INSERT);
static_assert(static_cast<unsigned>(Op::SPull) == ghidra::CPUI_SPULL);

// An instruction's operations as data.
class Collect : public ghidra::PcodeEmit {
public:
    Collect(const ghidra::AddrSpace* registers, const ghidra::AddrSpace* unique) : registers_(registers), unique_(unique) {}
    void dump(const ghidra::Address&, ghidra::OpCode opc, ghidra::VarnodeData* out, ghidra::VarnodeData* vars, ghidra::int4 isize) override {
        PcodeOp op;
        op.op = static_cast<Op>(opc);
        if (out != nullptr) op.output = place(*out);
        op.inputs.reserve(static_cast<std::size_t>(isize));
        for (ghidra::int4 i = 0; i < isize; ++i) {
            // (LOAD's and STORE's first input holds the space itself; it is given as the space's index)
            if (i == 0 && (opc == ghidra::CPUI_LOAD || opc == ghidra::CPUI_STORE)) {
                op.inputs.push_back(Varnode{Space::Constant, static_cast<std::uint64_t>(vars[0].getSpaceFromConst()->getIndex()), vars[0].size, 0});
            } else {
                op.inputs.push_back(place(vars[i]));
            }
        }
        ops.push_back(std::move(op));
    }
    std::vector<PcodeOp> ops;

private:
    Varnode place(const ghidra::VarnodeData& v) const {
        Varnode n;
        n.offset = v.offset;
        n.size = static_cast<unsigned>(v.size);
        if (v.space->getType() == ghidra::IPTR_CONSTANT) n.kind = Space::Constant;
        else if (v.space == registers_) n.kind = Space::Register;
        else if (v.space == unique_) n.kind = Space::Unique;
        else n.kind = Space::Memory, n.space = static_cast<unsigned>(v.space->getIndex());
        return n;
    }
    const ghidra::AddrSpace* registers_;
    const ghidra::AddrSpace* unique_;
};

// The translator, with the parse tree it builds for an instruction in reach (the detail reads it).
class Translator : public ghidra::Sleigh {
public:
    Translator(ghidra::LoadImage* loader, ghidra::ContextDatabase* context) : ghidra::Sleigh(loader, context) {}
    ghidra::ParserContext* parsed(const ghidra::Address& addr) const { return obtainContext(addr, ghidra::ParserContext::pcode); }
    ghidra::ParserContext* disassembled(const ghidra::Address& addr) const { return obtainContext(addr, ghidra::ParserContext::disassembly); }
};

// The token field an operand reads, when it is one: a field used as an operand is its defining expression (a value symbol of its
// own, when named through one).
const ghidra::TokenField* field_of(const ghidra::OperandSymbol* sym) {
    const ghidra::TripleSymbol* triple = sym->getDefiningSymbol();
    const ghidra::PatternExpression* value = sym->getDefiningExpression();
    if (triple != nullptr) value = triple->getType() == ghidra::SleighSymbol::value_symbol ? static_cast<const ghidra::ValueSymbol*>(triple)->getPatternValue() : nullptr;
    return dynamic_cast<const ghidra::TokenField*>(value);
}

// The constants of an instruction's encoding, from its parse tree: every operand that is a whole-byte field of a token, and a
// displacement an address matches without showing it (the bytes of a node printed with '[' after its first byte and its operands).
// `address`: the walker is inside a node printed with '[' (but not the instruction's own). Returns where the bytes its operands are
// read from end (a sub-node's bytes count only as far as its own operands reach).
unsigned collect_fields(ghidra::ParserWalkerChange& walker, bool address, std::vector<Field>& out) {
    const ghidra::Constructor* ct = walker.getConstructor();
    const ghidra::ConstructState* node = walker.getPoint();
    unsigned end = node->offset;
    for (ghidra::int4 i = 0; i < ct->getNumOperands(); ++i) {
        const ghidra::OperandSymbol* sym = ct->getOperand(i);
        walker.pushOperand(i);
        const ghidra::ConstructState* child = walker.getPoint();
        if (child->ct != nullptr) {
            bool inside = address;
            if (!inside && child->ct->getParent()->getName() != "instruction") {
                std::ostringstream text;
                child->ct->print(text, walker);
                inside = text.str().find('[') != std::string::npos;
            }
            const unsigned covered = collect_fields(walker, inside, out);
            end = std::max(end, covered);
            if (inside && !address) {   // the bytes of the address after its mode byte that no operand shows: a displacement of 0
                const unsigned from = std::max(covered, child->offset + 1);
                const unsigned to = child->offset + static_cast<unsigned>(child->length);
                if (to > from) out.push_back(Field{from, to - from, 0, true});
            }
        } else {
            end = std::max(end, child->offset + static_cast<unsigned>(std::max<ghidra::int4>(child->length, 0)));
            {
                const ghidra::TokenField* field = field_of(sym);
                if (field != nullptr && field->getBitStart() % 8 == 0 && (field->getBitEnd() + 1) % 8 == 0) {
                    const ghidra::int4 bytes = field->getByteEnd() - field->getByteStart() + 1;
                    out.push_back(Field{child->offset + static_cast<unsigned>(field->getByteStart()), static_cast<unsigned>(bytes),
                                        static_cast<std::int64_t>(field->getValue(walker)), address});
                }
            }
        }
        walker.popOperand();
    }
    return end;
}

// A memory operand's parts from its text: "dword ptr FS:[EBX + ESI*0x4 + -0x10]".
MemoryParts memory_parts(const std::string& text) {
    MemoryParts m;
    const std::size_t open = text.find('['), close = text.rfind(']');
    if (open == std::string::npos || close == std::string::npos || close < open) {   // "ES:EDI", "ESI": a register holds the address
        const std::size_t word = text.find_last_of(' ');
        const std::string last = word == std::string::npos ? text : text.substr(word + 1);
        const std::size_t colon = last.find(':');
        if (colon != std::string::npos) m.segment = last.substr(0, colon);
        m.base = colon == std::string::npos ? last : last.substr(colon + 1);
        return m;
    }
    if (open > 0 && text[open - 1] == ':') {
        const std::size_t from = text.find_last_of(' ', open - 1);
        m.segment = text.substr(from == std::string::npos ? 0 : from + 1, open - 1 - (from == std::string::npos ? 0 : from + 1));
    }
    const std::string inner = text.substr(open + 1, close - open - 1);
    std::size_t at = 0;
    bool negative = false;
    while (at <= inner.size()) {
        std::size_t next = inner.size();
        bool next_negative = false;
        for (std::size_t k = at; k + 2 < inner.size(); ++k) {
            if (inner[k] == ' ' && (inner[k + 1] == '+' || inner[k + 1] == '-') && inner[k + 2] == ' ') {
                next = k;
                next_negative = inner[k + 1] == '-';
                break;
            }
        }
        std::string term = inner.substr(at, next - at);
        if (!term.empty()) {
            const bool minus = term[0] == '-';
            const std::string digits = minus ? term.substr(1) : term;
            const std::size_t star = term.find('*');
            if (star != std::string::npos) {
                m.index = term.substr(0, star);
                m.scale = static_cast<unsigned>(std::stoul(term.substr(star + 1), nullptr, 0));
            } else if (digits.size() > 1 && digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X')) {
                const auto value = static_cast<std::int64_t>(std::stoull(digits, nullptr, 16));
                m.displacement += (negative != minus) ? -value : value;
            } else if (m.base.empty()) {
                m.base = term;
            } else if (m.index.empty()) {
                m.index = term;
            }
        }
        if (next >= inner.size()) break;
        negative = next_negative;
        at = next + 3;
    }
    return m;
}

// Whether a constructor's own p-code can take control anywhere: a branch, call or return, or a section of another instruction (a
// crossbuild, a delay slot). One with no p-code at all counts as one that may: the full path says what that is.
bool may_leave(const ghidra::Constructor* ct) {
    const ghidra::ConstructTpl* t = ct->getTempl();
    if (t == nullptr || t->delaySlot() > 0 || ct->getNumSections() > 0) return true;
    for (const ghidra::OpTpl* op : t->getOpvec()) {
        switch (op->getOpcode()) {
            case ghidra::CPUI_BRANCH:
            case ghidra::CPUI_CBRANCH:
            case ghidra::CPUI_BRANCHIND:
            case ghidra::CPUI_CALL:
            case ghidra::CPUI_CALLIND:
            case ghidra::CPUI_RETURN:
            case ghidra::CPUI_PTRADD:     // (a crossbuild)
            case ghidra::CPUI_INDIRECT:   // (a delay slot)
                return true;
            default: break;
        }
    }
    return false;
}

// Whether a constructor's text, operands or p-code use where the instruction is (inst_start, inst_next, inst_next2, a flow's
// destination or reference): what at() reads of it then differs from address to address.
bool expression_reads_where(const ghidra::PatternExpression* e, const ghidra::Constructor* ct, int depth);

bool operand_reads_where(const ghidra::OperandSymbol* op, const ghidra::Constructor* ct, int depth) {
    const ghidra::TripleSymbol* triple = op->getDefiningSymbol();
    if (triple != nullptr) {
        switch (triple->getType()) {
            case ghidra::SleighSymbol::start_symbol:
            case ghidra::SleighSymbol::end_symbol:
            case ghidra::SleighSymbol::next2_symbol:
            case ghidra::SleighSymbol::flowdest_symbol:
            case ghidra::SleighSymbol::flowref_symbol: return true;
            default: return false;   // (a subtable: its constructor is looked at where the parse tree has it)
        }
    }
    return expression_reads_where(op->getDefiningExpression(), ct, depth + 1);
}

bool expression_reads_where(const ghidra::PatternExpression* e, const ghidra::Constructor* ct, int depth) {
    if (e == nullptr) return false;
    if (depth > 64) return true;   // (deeper than any description writes: say yes, the safe answer)
    if (dynamic_cast<const ghidra::StartInstructionValue*>(e) != nullptr || dynamic_cast<const ghidra::EndInstructionValue*>(e) != nullptr ||
        dynamic_cast<const ghidra::Next2InstructionValue*>(e) != nullptr)
        return true;
    if (const auto* b = dynamic_cast<const ghidra::BinaryExpression*>(e))
        return expression_reads_where(b->getLeft(), ct, depth + 1) || expression_reads_where(b->getRight(), ct, depth + 1);
    if (const auto* u = dynamic_cast<const ghidra::UnaryExpression*>(e)) return expression_reads_where(u->getUnary(), ct, depth + 1);
    if (const auto* o = dynamic_cast<const ghidra::OperandValue*>(e))
        return o->getIndex() < ct->getNumOperands() ? operand_reads_where(ct->getOperand(o->getIndex()), ct, depth + 1) : true;
    return false;
}

bool constant_is_where(const ghidra::ConstTpl& c) {
    switch (c.getType()) {
        case ghidra::ConstTpl::j_start:
        case ghidra::ConstTpl::j_next:
        case ghidra::ConstTpl::j_next2:
        case ghidra::ConstTpl::j_flowref:
        case ghidra::ConstTpl::j_flowref_size:
        case ghidra::ConstTpl::j_flowdest:
        case ghidra::ConstTpl::j_flowdest_size: return true;
        default: return false;
    }
}

bool varnode_is_where(const ghidra::VarnodeTpl* v) {
    return v != nullptr && (constant_is_where(v->getSpace()) || constant_is_where(v->getOffset()) || constant_is_where(v->getSize()));
}

bool reads_where(const ghidra::Constructor* ct) {
    for (ghidra::int4 i = 0; i < ct->getNumOperands(); ++i)
        if (operand_reads_where(ct->getOperand(i), ct, 0)) return true;
    const ghidra::ConstructTpl* t = ct->getTempl();
    if (t == nullptr) return false;
    for (const ghidra::OpTpl* op : t->getOpvec()) {
        if (varnode_is_where(op->getOut())) return true;
        for (ghidra::int4 i = 0; i < op->numInput(); ++i)
            if (varnode_is_where(op->getIn(i))) return true;
    }
    if (const ghidra::HandleTpl* r = t->getResult()) {
        for (const ghidra::ConstTpl* c : {&r->getSpace(), &r->getSize(), &r->getPtrSpace(), &r->getPtrOffset(), &r->getPtrSize(), &r->getTempSpace(), &r->getTempOffset()})
            if (constant_is_where(*c)) return true;
    }
    return false;
}

// What at() keeps of the instructions it read whose reading does not depend on where they are: a trie over their bytes, a root per
// context. The decoder reads the bytes from the first, each read decided by those before it, so the bytes it looked at decide what
// it read (x86's WAIT looks at the byte after it, an FNSTSW making it FSTSW): walking the bytes from a root stops at the one
// instruction they begin with, or at the first byte no kept instruction had.
class Kept {
public:
    struct Read {
        std::uint8_t length = 0;
        decompile::sleigh::Flow flow = decompile::sleigh::Flow::Next;
        std::optional<std::uint64_t> target;
        std::string mnemonic, operands;
    };

    // The instruction kept for the bytes `code` (`size` of them) in the context `context`, or null.
    const Read* find(const ghidra::uintm* context, std::size_t words, const std::uint8_t* code, std::size_t size) const {
        std::uint32_t node = 0;
        if (!root(context, words, node)) return nullptr;
        for (std::size_t i = 0; i < size; ++i) {
            node = child(node, code[i]);
            if (node == 0) return nullptr;
            if (const std::int32_t r = read_of_[node]; r >= 0) return &reads_[static_cast<std::size_t>(r)];
        }
        return nullptr;
    }

    // Keeps `read` for the `reach` bytes at `code` (all the bytes its reading looked at).
    void keep(const ghidra::uintm* context, std::size_t words, const std::uint8_t* code, std::size_t reach, Read read) {
        if (reads_.size() >= kMaxReads) clear();   // (a bound on memory: start again)
        std::uint32_t node = 0;
        if (!root(context, words, node)) {
            node = new_node();
            roots_.emplace_back(std::vector<ghidra::uintm>(context, context + words), node);
        }
        for (std::size_t i = 0; i < reach; ++i) {
            std::uint32_t next = child(node, code[i]);
            if (next == 0) {
                next = new_node();
                add_child(node, code[i], next);
            }
            node = next;
            if (read_of_[node] >= 0) return;   // (a shorter instruction is kept for these bytes: it is the one they read as)
        }
        read_of_[node] = static_cast<std::int32_t>(reads_.size());
        reads_.push_back(std::move(read));
    }

    void clear() {
        reads_.clear();
        read_of_.assign(1, -1);
        roots_.clear();
        std::fill(slots_.begin(), slots_.end(), Slot{});
        used_ = 0;
    }

private:
    static constexpr std::size_t kMaxReads = 1u << 21;
    struct Slot {
        std::uint64_t key = 0;   // node << 8 | byte, plus 1 (0: empty)
        std::uint32_t child = 0;
    };

    bool root(const ghidra::uintm* context, std::size_t words, std::uint32_t& node) const {
        for (const auto& [ctx, r] : roots_)
            if (ctx.size() == words && std::equal(ctx.begin(), ctx.end(), context)) {
                node = r;
                return true;
            }
        return false;
    }
    std::uint32_t new_node() {
        read_of_.push_back(-1);
        return static_cast<std::uint32_t>(read_of_.size() - 1);
    }
    static std::size_t hash(std::uint64_t key) { return static_cast<std::size_t>((key * 0x9E3779B97F4A7C15ull) >> 20); }
    std::uint32_t child(std::uint32_t node, std::uint8_t byte) const {
        if (slots_.empty()) return 0;
        const std::uint64_t key = ((static_cast<std::uint64_t>(node) << 8) | byte) + 1;
        const std::size_t mask = slots_.size() - 1;
        for (std::size_t i = hash(key) & mask;; i = (i + 1) & mask) {
            if (slots_[i].key == key) return slots_[i].child;
            if (slots_[i].key == 0) return 0;
        }
    }
    void add_child(std::uint32_t node, std::uint8_t byte, std::uint32_t next) {
        if ((used_ + 1) * 2 > slots_.size()) grow();
        const std::uint64_t key = ((static_cast<std::uint64_t>(node) << 8) | byte) + 1;
        place(key, next);
        ++used_;
    }
    void place(std::uint64_t key, std::uint32_t next) {
        const std::size_t mask = slots_.size() - 1;
        std::size_t i = hash(key) & mask;
        while (slots_[i].key != 0) i = (i + 1) & mask;
        slots_[i] = Slot{key, next};
    }
    void grow() {
        std::vector<Slot> old = std::move(slots_);
        slots_.assign(old.empty() ? 1u << 16 : old.size() * 2, Slot{});
        for (const Slot& s : old)
            if (s.key != 0) place(s.key, s.child);
    }

    std::vector<Read> reads_;
    std::vector<std::int32_t> read_of_ = std::vector<std::int32_t>(1, -1);   // per node: its read, or -1 (node 0 is no node)
    std::vector<std::pair<std::vector<ghidra::uintm>, std::uint32_t>> roots_;
    std::vector<Slot> slots_;
    std::size_t used_ = 0;
};

void initialize_once() {
    static std::once_flag once;
    std::call_once(once, [] {
        ghidra::AttributeId::initialize();
        ghidra::ElementId::initialize();
    });
}

}  // namespace

struct Reader::Impl {
    mutable Window window;
    // at(): the buffer the kept parses were made in (another buffer: none of them is kept; and a parse made from other bytes than
    // the buffer holds now -- a new image in a recycled buffer at the same place -- is not used again: Sleigh::staleParse)
    const std::uint8_t* seen_code = nullptr;
    std::size_t seen_size = 0;
    std::uint64_t seen_base = 0;
    ghidra::ContextInternal context;
    std::unique_ptr<Translator> trans;
    ghidra::DocumentStorage store;
    mutable std::shared_mutex lock;   // (a translator keeps state between instructions: one read at a time)
    std::vector<std::vector<std::int8_t>> leaves;   // may_leave, kept per constructor: by its table's id and its own (-1: not yet known)
    std::vector<std::vector<std::int8_t>> wheres;   // reads_where, kept the same way
    Kept kept;
    // The tables take as long to make as reading 100,000 (32-bit x86) to 200,000 (64-bit) instructions without them: a reader has them
    // once it has read a part of that, or another reader of the description has made them, or it is told to use them.
    static constexpr std::size_t kReadsBeforeTables = 20'000;
    std::unique_ptr<Compiled> tables;
    std::size_t reads = 0;
    bool use_tables = true;
    std::size_t asked_runtime = 0;
    // detail(): what is known of each of the tables' shapes (the counts of a generation of them)
    struct Shaped {
        std::uint8_t met = 0;
        bool learned = false;
        std::unique_ptr<DetailShape> shape;   // (null when learned: the runtime reads it)
    };
    std::unordered_map<std::uint32_t, Shaped> details;
    std::uint32_t details_of = 0;
    std::uint32_t shape = 0;          // the shape read() last answered from (0: none)
    std::size_t detailed = 0;         // details the runtime was asked for

    // The bodies of at(), pcode() and detail(), the lock held.
    void read(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address, Instruction& ins, Part part);
    Lifted lift(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address, const Instruction& ins);
    void look(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address, Detail& d);
    std::unique_ptr<DetailShape> learn(const Detail& d, const std::uint8_t* code);

    std::size_t longest = Compiled::kBytes;   // the longest instruction the processor runs (x86: 15 bytes, a longer one faults)

    // Whether what at() reads of the instruction parsed at `walker` is the same wherever it is: no constructor of its tree reads where.
    bool anywhere(ghidra::ParserWalker& walker) {
        const ghidra::Constructor* ct = walker.getConstructor();
        const std::size_t table = ct->getParent()->getId(), id = ct->getId();
        if (table >= wheres.size()) wheres.resize(table + 1);
        std::vector<std::int8_t>& row = wheres[table];
        if (id >= row.size()) row.resize(static_cast<std::size_t>(ct->getParent()->getNumConstructors()), -1);
        if (row[id] < 0) row[id] = reads_where(ct) ? 1 : 0;
        if (row[id] != 0) return false;
        for (ghidra::int4 i = 0; i < ct->getNumOperands(); ++i) {
            const ghidra::TripleSymbol* sym = ct->getOperand(i)->getDefiningSymbol();
            if (sym == nullptr || sym->getType() != ghidra::SleighSymbol::subtable_symbol) continue;
            walker.pushOperand(i);
            const bool same = anywhere(walker);
            walker.popOperand();
            if (!same) return false;
        }
        return true;
    }

    // Whether the instruction parsed at `walker` falls through with no p-code made: no constructor of its parse tree can take control
    // anywhere (most instructions: making their p-code to find that out was a third of a disassembler's time).
    bool falls_through(ghidra::ParserWalker& walker) {
        const ghidra::Constructor* ct = walker.getConstructor();
        const std::size_t table = ct->getParent()->getId(), id = ct->getId();
        if (table >= leaves.size()) leaves.resize(table + 1);
        std::vector<std::int8_t>& row = leaves[table];
        if (id >= row.size()) row.resize(static_cast<std::size_t>(ct->getParent()->getNumConstructors()), -1);
        if (row[id] < 0) row[id] = may_leave(ct) ? 1 : 0;
        if (row[id] != 0) return false;
        for (ghidra::int4 i = 0; i < ct->getNumOperands(); ++i) {
            const ghidra::TripleSymbol* sym = ct->getOperand(i)->getDefiningSymbol();
            if (sym == nullptr || sym->getType() != ghidra::SleighSymbol::subtable_symbol) continue;
            walker.pushOperand(i);
            const bool through = falls_through(walker);
            walker.popOperand();
            if (!through) return false;
        }
        return true;
    }
};

Reader::Reader(const std::filesystem::path& sla, const std::vector<std::pair<std::string, int>>& context) : impl_(std::make_unique<Impl>()) {
    initialize_once();
    if (!std::filesystem::is_regular_file(sla)) throw std::runtime_error("no processor description " + sla.string());
    impl_->trans = std::make_unique<Translator>(&impl_->window, &impl_->context);
    try {
        std::istringstream name("<sleigh>" + sla.generic_string() + "</sleigh>");
        ghidra::Element* root = nullptr;
        {
            // (the decompiler's XML parser keeps its state in globals: two readers made at once on two threads corrupted each other)
            static std::mutex xml;
            std::lock_guard<std::mutex> hold(xml);
            root = impl_->store.parseDocument(name)->getRoot();
        }
        impl_->store.registerTag(root);
        impl_->trans->initialize(impl_->store);
        if (sla.filename().string().rfind("x86", 0) == 0) impl_->longest = 15;
        for (const auto& [variable, value] : context) impl_->context.setVariableDefault(variable, static_cast<ghidra::uintm>(value));
    } catch (const ghidra::LowlevelError& e) {
        throw std::runtime_error(sla.string() + ": " + e.explain);
    }
}

Reader::~Reader() = default;

Instruction Reader::at(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address, Part part) const {
    Instruction ins;
    at(code, size, base, address, ins, part);
    return ins;
}

void Reader::at(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address, Instruction& ins, Part part) const {
    std::lock_guard hold(impl_->lock);
    impl_->read(code, size, base, address, ins, part);
}

void Reader::Impl::read(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address, Instruction& ins, Part part) {
    ins.address = address;
    ins.length = 0;
    ins.mnemonic.clear();
    ins.operands.clear();
    ins.flow = Flow::Next;
    ins.target.reset();
    shape = 0;
    const std::uint64_t unit = static_cast<std::uint64_t>(trans->getDefaultCodeSpace()->getWordSize());
    window.set(code, size, base * unit);   // (the translator's addresses are bytes, in a word-addressed space too)
    if (seen_code != code || seen_size != size || seen_base != base) {
        trans->forgetParses();
        seen_code = code, seen_size = size, seen_base = base;
    }
    ghidra::AddrSpace* space = trans->getDefaultCodeSpace();
    const std::uint64_t at = (address - base) * unit;
    if (address < base || at >= size) return;
    static_assert(Compiled::kBytes == ghidra::ParserContext::MAX_INSTRUCTION_LEN);
    std::array<std::uint8_t, Compiled::kBuffer> here;   // (as a parse loads them: zero past the end)
    const std::size_t have = std::min<std::size_t>(Compiled::kBytes, size - at);
    auto load = [&] {
        here.fill(0);
        std::memcpy(here.data(), code + at, have);
    };
    const bool near_end = size - at < Compiled::kBuffer;
    if (near_end) load();
    // (no instruction there, or one that fails while it is read: nothing of it is left)
    auto none = [&] {
        ins.length = 0;
        ins.mnemonic.clear();
        ins.operands.clear();
        ins.flow = Flow::Next;
        ins.target.reset();
    };
    try {
        const ghidra::Address addr(space, address * unit);
        // (read before, here or anywhere, in this context: answered from what was kept)
        const ghidra::uintm* words_of = context.getContext(addr);
        const std::size_t words = static_cast<std::size_t>(context.getContextSize());
        // (from the tables, but for what they do not know; an address the processor cannot start an instruction at is the runtime's)
        if (use_tables && at % static_cast<std::uint64_t>(trans->getAlignment()) == 0) {
            if (tables == nullptr && (++reads > kReadsBeforeTables || (reads % 256 == 1 && Compiled::made(*trans, words)))) tables = std::make_unique<Compiled>(*trans, words);
            if (tables != nullptr && tables->usable()) {
                Compiled::Result r;
                const Compiled::Part what = part == Part::All ? Compiled::Part::All : part == Part::Text ? Compiled::Part::Text : Compiled::Part::Length;
                switch (tables->read(near_end ? here.data() : code + at, words_of, address, what, r)) {
                    case Compiled::Answer::NoInstruction: return;
                    case Compiled::Answer::Unknown: ++asked_runtime; break;
                    case Compiled::Answer::Read:
                        if (at + r.length > size || r.length > longest) return;
                        ins.length = r.length;
                        shape = r.shape;
                        if (part == Part::Length) return;
                        ins.mnemonic.assign(r.text, r.mnemonic);
                        ins.operands.assign(r.text + r.mnemonic, r.operands);
                        ins.flow = static_cast<Flow>(r.flow);
                        if (r.has_target) ins.target = r.target;
                        return;
                }
            }
        }
        if (!near_end) load();
        if (const Kept::Read* k = kept.find(words_of, words, here.data(), have)) {
            ins.length = k->length;
            if (part == Part::Length) return;
            ins.mnemonic = k->mnemonic;
            ins.operands = k->operands;
            if (part == Part::Text) return;
            ins.flow = k->flow;
            ins.target = k->target;
            return;
        }
        if (trans->staleParse(addr, here.data())) trans->forgetParses();   // (other bytes than the kept parse was made of)
        if (!trans->parses(addr)) return;   // (no instruction: found without the exception it costs)
        if (part == Part::Length) {
            ins.length = static_cast<std::size_t>(trans->instructionLength(addr));
            if (at + ins.length > size || ins.length > longest) none();
            return;
        }
        Text text;
        ins.length = static_cast<std::size_t>(trans->printAssembly(text, addr));
        ins.mnemonic = std::move(text.mnemonic);
        ins.operands = std::move(text.operands);
        if (at + ins.length > size || ins.length > longest) return none();
        if (part == Part::Text) return;
        // (what the p-code would say, without making it, when nothing in the instruction can take control: not when it changes the
        // context for the instructions after it -- the p-code path applies that -- nor at an address the processor cannot start one)
        ghidra::ParserContext* pos = trans->disassembled(addr);
        const bool plain = !pos->hasCommits() && pos->getDelaySlot() == 0 && at % std::max<std::uint64_t>(trans->getAlignment(), 1) == 0;
        bool through = false, same_anywhere = false;
        if (plain) {
            ghidra::ParserWalker walker(pos);
            walker.baseState();
            through = falls_through(walker);
            walker.baseState();
            same_anywhere = anywhere(walker);
        }
        if (!through) {
            FlowOf flow(address, address + ins.length / unit, unit);
            trans->oneInstruction(flow, addr);
            ins.flow = flow.result();
            ins.target = flow.target;
        }
        // (kept under every byte its reading looked at: its own, and any after them a decision read -- all of them bytes of the
        // buffer, not the zeros a parse loads past its end)
        const std::size_t reach = std::max<std::size_t>(static_cast<std::size_t>(pos->getReach()), ins.length);
        if (same_anywhere && reach <= have)
            kept.keep(words_of, words, here.data(), reach, Kept::Read{static_cast<std::uint8_t>(ins.length), ins.flow, ins.target, ins.mnemonic, ins.operands});
    } catch (const ghidra::LowlevelError&) {
        none();
    }
}

void Reader::drop_kept() const {
    std::lock_guard hold(impl_->lock);
    impl_->kept.clear();
    if (impl_->tables != nullptr) impl_->tables->forget_shapes();
}

void Reader::use_tables(bool use) const {
    std::lock_guard hold(impl_->lock);
    impl_->use_tables = use;
    if (use) impl_->reads = Impl::kReadsBeforeTables;   // (from the next one on)
}

std::size_t Reader::asked_runtime() const {
    std::lock_guard hold(impl_->lock);
    return impl_->asked_runtime;
}

std::size_t Reader::alignment() const { return static_cast<std::size_t>(impl_->trans->getAlignment()); }

void Reader::keep_context_changes(bool keep) {
    std::lock_guard hold(impl_->lock);
    impl_->trans->allowContextSet(keep);
}

const char* op_name(Op op) { return ghidra::get_opname(static_cast<ghidra::OpCode>(op)); }

Lifted Reader::Impl::lift(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address, const Instruction& ins) {
    Lifted lifted;
    lifted.address = address;
    if (ins.length == 0) return lifted;
    ghidra::AddrSpace* space = trans->getDefaultCodeSpace();
    const std::uint64_t unit = static_cast<std::uint64_t>(space->getWordSize());
    window.set(code, size, base * unit);
    Collect collect(trans->getSpaceByName("register"), trans->getUniqueSpace());
    try {
        // (at() answers an instruction it kept without parsing it: a parse kept at this address may be of other bytes)
        std::array<std::uint8_t, ghidra::ParserContext::MAX_INSTRUCTION_LEN> here{};
        const std::uint64_t at = (address - base) * unit;
        std::memcpy(here.data(), code + at, std::min<std::size_t>(here.size(), size - at));
        if (trans->staleParse(ghidra::Address(space, address * unit), here.data())) trans->forgetParses();
        lifted.length = static_cast<std::size_t>(trans->oneInstruction(collect, ghidra::Address(space, address * unit)));
    } catch (const ghidra::LowlevelError&) {
        return Lifted{address};
    }
    lifted.ops = std::move(collect.ops);
    return lifted;
}

Lifted Reader::pcode(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address) const {
    std::lock_guard hold(impl_->lock);
    Instruction ins;
    impl_->read(code, size, base, address, ins, Part::All);   // (the bytes made current, the parse kept)
    return impl_->lift(code, size, base, address, ins);
}

// The detail of `d.instruction`, read from the runtime's parse and p-code.
void Reader::Impl::look(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address, Detail& d) {
    ++detailed;
    const Lifted lifted = lift(code, size, base, address, d.instruction);
    ghidra::AddrSpace* space = trans->getDefaultCodeSpace();
    const std::uint64_t unit = static_cast<std::uint64_t>(space->getWordSize());
    window.set(code, size, base * unit);
    const ghidra::AddrSpace* registers = trans->getSpaceByName("register");
    auto name_of = [&](const Varnode& v) {
        return trans->getRegisterName(const_cast<ghidra::AddrSpace*>(registers), v.offset, static_cast<ghidra::int4>(v.size));
    };

    // The registers, from the p-code: a read counts when the instruction has not yet written all of it.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;   // [from, to) of the register space
    auto covered = [&](const Varnode& v) {
        for (const auto& [from, to] : written) if (from <= v.offset && v.offset + v.size <= to) return true;
        return false;
    };
    // A lane of a register (x86's XMM0_Da, XMM1_Qa) is named by the smallest whole register that holds it (XMM0): a name with no '_'.
    auto whole = [&](const Varnode& v) {
        std::string name = name_of(v);
        for (unsigned size = 2; name.find('_') != std::string::npos && size <= 64; size *= 2) {
            if (size <= v.size) continue;
            const Varnode wider{Space::Register, v.offset & ~std::uint64_t{size - 1}, size, 0};
            if (wider.offset + wider.size < v.offset + v.size) continue;
            const std::string wider_name = name_of(wider);
            if (!wider_name.empty() && wider_name.find('_') == std::string::npos) return std::pair{wider_name, wider};
        }
        return std::pair{name, v};
    };
    // The descriptions' own scratch registers (x86's AVX results and masks, which its p-code passes values through) are no
    // register of the processor's.
    static const char* const scratch[] = {"XmmResult", "XmmMask", "YmmResult", "YmmMask", "ZmmResult", "ZmmMask"};
    auto note = [&](std::vector<RegisterUse>& list, const Varnode& part) {
        auto [name, v] = whole(part);
        if (name.empty()) return;
        for (const char* s : scratch) if (name == s) return;
        for (RegisterUse& u : list) {   // one entry for a register and the parts of it (XMM0 in YMM0): the widest
            if (u.at.offset < v.offset + v.size && v.offset < u.at.offset + u.at.size) {
                if (v.offset <= u.at.offset && u.at.offset + u.at.size <= v.offset + v.size) u = RegisterUse{std::move(name), v};
                return;
            }
        }
        list.push_back(RegisterUse{std::move(name), v});
    };
    bool loads = false, stores = false;
    for (const PcodeOp& op : lifted.ops) {
        loads = loads || op.op == Op::Load;
        stores = stores || op.op == Op::Store;
        for (std::size_t k = 0; k < op.inputs.size(); ++k) {
            if ((op.op == Op::Load || op.op == Op::Store) && k == 0) continue;   // (the space)
            if (op.inputs[k].kind == Space::Register && !covered(op.inputs[k])) note(d.reads, op.inputs[k]);
        }
        if (op.output && op.output->kind == Space::Register) {
            note(d.writes, *op.output);
            written.emplace_back(op.output->offset, op.output->offset + op.output->size);
        }
    }
    auto overlaps = [](const std::vector<RegisterUse>& list, const Varnode& v) {
        for (const RegisterUse& u : list) if (u.at.offset < v.offset + v.size && v.offset < u.at.offset + u.at.size) return true;
        return false;
    };

    try {
        ghidra::ParserContext* parse = trans->parsed(ghidra::Address(space, address * unit));
        ghidra::ParserWalkerChange walker(parse);
        walker.baseState();
        collect_fields(walker, false, d.fields);
        std::sort(d.fields.begin(), d.fields.end(), [](const Field& a, const Field& b) { return a.offset < b.offset; });

        // The operands: the instruction's own constructor (under the prefixes, which print only it), its body cut at its commas.
        walker.baseState();
        for (;;) {
            const ghidra::Constructor* ct = walker.getConstructor();
            if (ct->getNumPrintPieces() != 1 || ct->getPrintPiece(0).size() < 2 || ct->getPrintPiece(0)[0] != '\n') break;
            const ghidra::int4 index = ct->getPrintPiece(0)[1] - 'A';
            const ghidra::TripleSymbol* triple = ct->getOperand(index)->getDefiningSymbol();
            if (triple == nullptr || triple->getType() != ghidra::SleighSymbol::subtable_symbol) break;
            walker.pushOperand(index);
        }
        const ghidra::Constructor* ct = walker.getConstructor();
        ghidra::int4 first = 0;   // (the body follows the first piece that is only spaces)
        while (first < ct->getNumPrintPieces() && ct->getPrintPiece(first).find_first_not_of(' ') != std::string::npos) ++first;
        struct Part {
            std::string text;
            ghidra::int4 main = -1;   // the first operand printed in it
        };
        std::vector<Part> parts(1);
        for (ghidra::int4 i = first + 1; i < ct->getNumPrintPieces(); ++i) {
            const std::string& piece = ct->getPrintPiece(i);
            if (!piece.empty() && piece[0] == '\n') {
                const ghidra::int4 index = piece[1] - 'A';
                std::ostringstream text;
                ct->getOperand(index)->print(text, walker);
                if (parts.back().main < 0 && !text.str().empty()) parts.back().main = index;
                parts.back().text += text.str();
                continue;
            }
            for (const char c : piece) {
                if (c == ',') parts.emplace_back();
                else parts.back().text += c;
            }
        }
        for (Part& part : parts) {
            const std::size_t from = part.text.find_first_not_of(' '), to = part.text.find_last_not_of(' ');
            if (from == std::string::npos || part.main < 0) continue;
            Operand o;
            o.text = part.text.substr(from, to - from + 1);
            walker.pushOperand(part.main);
            const ghidra::FixedHandle& hand = walker.getPoint()->hand;
            // a field read as the operand: its value is the field's (its handle is built only when the p-code uses it: ENTER's level)
            const ghidra::TokenField* leaf = walker.getPoint()->ct == nullptr ? field_of(ct->getOperand(part.main)) : nullptr;
            const std::int64_t leaf_value = leaf != nullptr ? static_cast<std::int64_t>(leaf->getValue(walker)) : 0;
            walker.popOperand();
            o.size = leaf != nullptr ? static_cast<unsigned>((leaf->getBitEnd() - leaf->getBitStart() + 8) / 8) : hand.size;
            const bool dynamic = hand.offset_space != nullptr;
            if (leaf != nullptr && o.text.find('[') == std::string::npos) {
                o.kind = OperandKind::Immediate;
                o.value = static_cast<std::uint64_t>(leaf_value);
                if (o.size > 0 && o.size < 8) o.value &= (std::uint64_t{1} << (8 * o.size)) - 1;
            } else if (o.text.find('[') != std::string::npos || dynamic) {
                o.kind = OperandKind::Memory;
                o.memory = memory_parts(o.text);
                sign_displacement(o.memory, d.fields);
                o.read = loads;
                o.written = stores;
            } else if (hand.space == registers) {
                o.kind = OperandKind::Register;
                o.at = Varnode{Space::Register, hand.offset_offset, hand.size, 0};
                o.reg = name_of(o.at);
                o.read = overlaps(d.reads, o.at);
                o.written = overlaps(d.writes, o.at);
            } else {
                o.kind = OperandKind::Immediate;
                o.value = hand.offset_offset;
                if (hand.space != nullptr && hand.space->getType() == ghidra::IPTR_CONSTANT && hand.size > 0 && hand.size < 8)
                    o.value &= (std::uint64_t{1} << (8 * hand.size)) - 1;
                else if (hand.space != nullptr && hand.space->getType() == ghidra::IPTR_INTERNAL) {
                    // a value the operand computes into a temporary (ENTER's level): the number it prints
                    const bool minus = !o.text.empty() && o.text[0] == '-';
                    try {
                        const auto v = std::stoull(o.text.substr(minus ? 1 : 0), nullptr, 0);
                        o.value = minus ? 0 - v : v;
                        if (o.size > 0 && o.size < 8) o.value &= (std::uint64_t{1} << (8 * o.size)) - 1;
                    } catch (const std::exception&) {
                        o.value = 0;
                    }
                } else if (hand.space != nullptr && hand.space->getType() != ghidra::IPTR_CONSTANT)
                    o.value = hand.offset_offset / unit;   // (a code address: in the space's units)
            }
            d.operands.push_back(std::move(o));
        }
    } catch (const ghidra::LowlevelError&) {
        d.operands.clear();
        d.fields.clear();
    }
}

// The rules of the shape `d` was read from: the runtime's details of the same instruction with other numbers in it.
std::unique_ptr<DetailShape> Reader::Impl::learn(const Detail& d, const std::uint8_t* code) {
    const std::uint32_t learned = shape;
    const std::uint32_t generation = tables->generation();
    const std::size_t length = d.instruction.length;
    const std::uint64_t unit = static_cast<std::uint64_t>(trans->getDefaultCodeSpace()->getWordSize());
    using Bytes = std::array<std::uint8_t, Compiled::kBuffer>;
    Bytes now{};
    std::memcpy(now.data(), code, length);
    std::vector<std::unique_ptr<Bytes>> bytes;
    std::vector<DetailShape::Sample> samples;
    Instruction ins;
    const auto reads = [&](const Bytes& b, std::uint64_t address) {   // whether the tables read it from this shape
        trans->forgetParses();
        read(b.data(), b.size(), address, address, ins, Part::All);
        if (shape == 0) read(b.data(), b.size(), address, address, ins, Part::All);   // (one made just now)
        return shape == learned && tables->generation() == generation && ins.length == length;
    };
    const auto sample = [&](const Bytes& b, std::uint64_t address) {
        if (!reads(b, address)) return false;
        DetailShape::Sample s;
        s.detail.instruction = ins;
        look(b.data(), b.size(), address, address, s.detail);
        bytes.push_back(std::make_unique<Bytes>(b));
        s.code = bytes.back()->data();
        samples.push_back(std::move(s));
        return true;
    };
    const std::uint64_t address = d.instruction.address;
    std::vector<std::size_t> free;   // the bytes that did not decide the shape
    if (!sample(now, address)) return nullptr;
    for (std::size_t i = 0; i < length; ++i) {
        Bytes b = now;
        b[i] = static_cast<std::uint8_t>(~now[i]);
        bool same_shape = reads(b, address);
        b[i] = now[i] == 1 ? 2 : 1;
        same_shape = same_shape && reads(b, address);
        if (same_shape) free.push_back(i);
    }
    const std::uint64_t away = address + 0x1230 * static_cast<std::uint64_t>(trans->getAlignment()) / unit;
    sample(now, away);
    std::size_t varied = 0;
    const auto fill = [&](std::uint64_t where, auto&& value) {
        Bytes b = now;
        for (std::size_t k = 0; k < free.size(); ++k) b[free[k]] = static_cast<std::uint8_t>(value(k));
        varied += sample(b, where) ? 1 : 0;
    };
    if (!free.empty()) {
        fill(address, [](std::size_t) { return 0xFF; });
        fill(address, [](std::size_t) { return 0x80; });
        fill(away, [](std::size_t) { return 0x7F; });
        fill(address, [](std::size_t k) { return 0x11 + 0x13 * k; });   // (each byte another: their order shows)
        fill(away, [](std::size_t k) { return 0xF1 - 0x17 * k; });
        fill(address, [](std::size_t) { return 0; });
        if (varied < 4) return nullptr;
    }
    auto made = std::make_unique<DetailShape>();
    return made->learn(samples) ? std::move(made) : nullptr;
}

Detail Reader::detail(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address) const {
    std::lock_guard hold(impl_->lock);
    Impl& r = *impl_;
    Detail d;
    r.read(code, size, base, address, d.instruction, Part::All);
    if (d.instruction.length == 0) return d;
    if (r.tables == nullptr) r.reads += 10;   // (a detail read without them takes as long as that many instructions)
    if (r.shape != 0) {
        constexpr std::size_t kMostDetails = 1u << 14;   // (a bound on memory: start again)
        if (r.details_of != r.tables->generation() || r.details.size() >= kMostDetails) {
            r.details.clear();
            r.details_of = r.tables->generation();
        }
        const std::uint8_t* const here = code + (address - base) * static_cast<std::uint64_t>(r.trans->getDefaultCodeSpace()->getWordSize());
        const std::uint32_t shape = r.shape;
        Impl::Shaped& known = r.details[shape];
        if (!known.learned && ++known.met >= 3) {   // (met a few times: worth reading some more)
            std::unique_ptr<DetailShape> made = r.learn(d, here);
            r.trans->forgetParses();
            if (r.details_of == r.tables->generation()) {
                known.learned = true;
                known.shape = std::move(made);
            }
        }
        if (known.shape != nullptr && known.shape->make(d, here)) return d;
        d.operands.clear(), d.reads.clear(), d.writes.clear(), d.fields.clear();
        Instruction again;   // (the bytes made current)
        r.read(code, size, base, address, again, Part::All);
    }
    r.look(code, size, base, address, d);
    return d;
}

std::size_t Reader::details_read() const {
    std::lock_guard hold(impl_->lock);
    return impl_->detailed;
}

std::string Reader::register_name(std::uint64_t offset, unsigned size) const {
    std::lock_guard hold(impl_->lock);
    return impl_->trans->getRegisterName(impl_->trans->getSpaceByName("register"), offset, static_cast<ghidra::int4>(size));
}

std::optional<Varnode> Reader::register_named(const std::string& name) const {
    std::lock_guard hold(impl_->lock);
    try {
        const ghidra::VarnodeData& v = impl_->trans->getRegister(name);
        return Varnode{Space::Register, v.offset, static_cast<unsigned>(v.size), 0};
    } catch (const ghidra::LowlevelError&) {
        return std::nullopt;
    }
}

std::string Reader::user_op_name(std::uint64_t index) const {
    std::lock_guard hold(impl_->lock);
    std::vector<std::string> names;
    impl_->trans->getUserOpNames(names);
    return index < names.size() ? names[static_cast<std::size_t>(index)] : std::string();
}

std::string Reader::space_name(unsigned index) const {
    std::lock_guard hold(impl_->lock);
    const ghidra::AddrSpace* s = static_cast<ghidra::int4>(index) < impl_->trans->numSpaces() ? impl_->trans->getSpace(static_cast<ghidra::int4>(index)) : nullptr;
    return s != nullptr ? s->getName() : std::string();
}

std::vector<Instruction> Reader::read(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::size_t count) const {
    return read(code, size, base, count, {});
}

std::vector<Instruction> Reader::read(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::size_t count,
                                      const std::vector<std::pair<std::string, int>>& context) const {
    std::lock_guard hold(impl_->lock);
    ghidra::AddrSpace* space = impl_->trans->getDefaultCodeSpace();
    // an address in the space's units (a word-addressed processor counts words, not bytes); the translator's own addresses are bytes
    const std::uint64_t unit = static_cast<std::uint64_t>(space->getWordSize());
    impl_->window.set(code, size, base * unit);
    impl_->trans->forgetParses();   // (other bytes may have been read at these addresses before)
    if (!context.empty() && size != 0) {
        try {
            for (const auto& [variable, value] : context) {
                impl_->context.setVariableRegion(variable, ghidra::Address(space, base * unit), ghidra::Address(space, base * unit + size + 15), static_cast<ghidra::uintm>(value));
            }
        } catch (const ghidra::LowlevelError& e) {
            throw std::runtime_error(std::string("context: ") + e.explain);
        }
    }
    std::vector<Instruction> out;
    for (std::uint64_t at = 0; at < size && (count == 0 || out.size() < count);) {
        Instruction ins;
        ins.address = base + at / unit;
        Text text;
        try {
            const ghidra::Address addr(space, base * unit + at);
            ins.length = static_cast<std::size_t>(impl_->trans->printAssembly(text, addr));   // (in bytes, whatever the space's unit)
            ins.mnemonic = text.mnemonic;
            ins.operands = text.operands;
            FlowOf flow(base + at / unit, base + (at + ins.length) / unit, unit);
            impl_->trans->oneInstruction(flow, addr);
            ins.flow = flow.result();
            ins.target = flow.target;
        } catch (const ghidra::LowlevelError&) {
            ins.length = 0;
        }
        if (ins.length != 0 && at + ins.length > size) ins.length = 0;   // cut off by the end of the bytes
        const std::uint64_t step = ins.length != 0 ? ins.length : std::max<std::uint64_t>(alignment() * unit, 1);
        out.push_back(std::move(ins));
        at += step;
    }
    return out;
}

}  // namespace cb::decompile::sleigh
