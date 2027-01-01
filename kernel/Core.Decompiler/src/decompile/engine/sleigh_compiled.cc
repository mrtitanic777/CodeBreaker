// decompile/engine/sleigh_compiled.cc -- see sleigh_compiled.hh. Built with the core (its own flags).

#include "decompile/engine/sleigh_compiled.hh"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "core/shared_block.hpp"
#include "decompile/engine/core/cpp/opcodes.hh"
#include "decompile/engine/core/cpp/sleigh.hh"
#include "decompile/engine/core/cpp/slghpatexpress.hh"
#include "decompile/engine/core/cpp/slghsymbol.hh"

namespace cb::decompile::sleigh {
namespace {

inline std::uint64_t swap64(std::uint64_t v) {
#if defined(_MSC_VER)
    return _byteswap_uint64(v);
#else
    return __builtin_bswap64(v);
#endif
}
inline std::uint64_t load64(const std::uint8_t* p) {   // (the build targets are little-endian: x86, x64, ARM64)
    std::uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
inline std::uint64_t load_big(const std::uint8_t* p) { return swap64(load64(p)); }

constexpr std::size_t kBytes = Compiled::kBytes;
constexpr std::size_t kContextWords = 8;   // the context words a reading keeps (no description has more; one that does is not usable)
constexpr std::size_t kNodes = 192;        // the operands of one instruction, all its constructors' together
constexpr int kDepth = 30;

// Where a value's bytes are counted from: the operand itself, its constructor's start, or another operand of the constructor.
enum class From : std::uint8_t { Self, Constructor, Operand };

struct Value {   // one step of an expression, in postfix order; a lone Token is the common case
    enum Kind : std::uint8_t { Constant, Token, Context, Start, Next, Plus, Sub, Mult, Left, Right, And, Or, Xor, Div, Minus, Not };
    Kind kind = Constant;
    From from = From::Self;
    bool big = false, negative = false;   // Token, Context: big-endian; signed
    std::uint8_t first = 0;               // Token: its first byte; Context: its first bit
    std::uint8_t bytes = 0;               // Token: how many bytes it is read from
    std::uint8_t shift = 0, bits = 0;
    std::uint16_t base = 0;               // From::Operand: which; From::Constructor: the bytes to add
    std::int64_t constant = 0;
};

struct Expression {
    std::uint32_t first = 0;
    std::uint32_t count = 0;   // 0: none
};

struct Decision {   // a choice among 2^size places by bits of the instruction or the context
    std::uint32_t children = 0;   // into `places`
    std::uint8_t context = 0;
    std::uint8_t byte = 0;        // the instruction's byte, or the context's word, the bits start in
    std::uint8_t up = 0;          // the bits before them there
    std::uint8_t down = 0;        // 64 - their count
};

struct Pattern {
    std::uint64_t mask = 0, value = 0;                   // the instruction's 8 bytes from `byte`, as loaded
    std::uint64_t context_mask = 0, context_value = 0;   // the context's first two words
    std::int32_t constructor = 0;
    std::uint8_t byte = 0;
    std::uint8_t last = 0;        // the last byte the mask looks at
    bool end = false;             // the last of its place's patterns
    bool more = false;            // it looks at more than these hold: `rest`
    std::uint32_t rest = 0;
};
struct Rest {   // the whole of a pattern that does not fit
    std::uint8_t mask[24] = {}, value[24] = {};
    std::uint32_t context_mask[kContextWords] = {}, context_value[kContextWords] = {};
};

struct ContextChange {
    Expression value;
    std::uint32_t mask = 0;
    std::uint8_t word = 0, shift = 0;
};

enum class Print : std::uint8_t { Nothing, Constructor, Number, Name, Literal, Start, Next, NumberTable };
struct Operand {
    std::int32_t table = -1;        // its table's first place, or -1: a value
    Expression value;               // a value: the expression (a symbol's, or the operand's own)
    std::uint32_t names = 0;        // Name, NumberTable: into `names` or `numbers`; Literal: the name
    std::uint32_t name_count = 0;
    std::uint16_t offset = 0;
    std::uint16_t minimum = 0;
    std::int8_t base = -1;          // the operand its place follows, or -1: the constructor's start
    Print print = Print::Nothing;
    bool checked = false;           // its value must have an entry in the table (the runtime refuses the instruction otherwise)
    // what it is as a value of the p-code: a fixed place's space and offset (Literal, Name), else the constant its value is
    std::int16_t space = -1;
    std::uint64_t place = 0;
};
struct Named {
    std::uint32_t text = 0;
    std::uint16_t size = 0;         // 0xffff: no entry
    std::int16_t space = -1;
    std::uint64_t place = 0;
};

struct Piece {   // of a constructor's text
    std::uint32_t text = 0;
    std::uint16_t size = 0;
    std::int16_t operand = -1;      // or literal text
};

struct Constant {   // one field of a p-code template: a number, a space, or a part of an operand's value
    enum Kind : std::uint8_t { Real, Space, Start, Next, OperandSpace, OperandOffset, Other };
    Kind kind = Other;
    std::uint8_t operand = 0;
    std::uint64_t value = 0;        // Real; Space: its index
};

struct Step {   // of a constructor's way out: what its p-code does that a way out depends on, in order
    enum Kind : std::uint8_t { Build, Anything, Branch, ConditionalBranch, Call, CallIndirect, Return, Indirect, HasValue, Unknown };
    Kind kind = Unknown;
    std::uint8_t operand = 0;
    Constant space, offset;
};

struct Constructor {
    std::uint32_t operands = 0;
    std::uint32_t changes = 0;
    std::uint32_t pieces = 0;
    std::uint32_t steps = 0;
    std::uint16_t operand_count = 0, change_count = 0, piece_count = 0, step_count = 0;
    std::uint16_t minimum = 0;
    std::int16_t space_at = -1;     // the piece of white space between the mnemonic and the operands, or -1
    std::int16_t only = -1;         // the one operand it prints, a constructor: the text is that one's
    bool unknown = false;           // the runtime's to read
    bool leaves = false;            // its own p-code may take control somewhere
    bool has_template = false;
    bool exports = false;           // its value, below
    bool pointed = false;           // it is what a pointer points to (a constant pointer: a fixed place)
    Constant value_space, pointer_space, value_offset;
};

struct Node {   // (not initialized: a reading writes the ones it uses)
    std::int32_t constructor;
    std::uint32_t offset, length;
    std::uint32_t children;
};

struct SpaceOf {
    bool constant = false;
    std::uint32_t unit = 1;   // the bytes of one of its addresses
    std::uint64_t highest = 0;
};

}  // namespace

// The tables are one block of memory with no pointers in it, so that all the processes of a job read the same one (core/shared_block.hpp):
// `Lists` below are what it is written from, and Tables what it is read as.
struct Compiled::Tables {
    template <class E>
    struct List {
        const E* first = nullptr;
        std::size_t count = 0;
        const E& operator[](std::size_t i) const { return first[i]; }
        const E* data() const { return first; }
        std::size_t size() const { return count; }
    };
    struct Head {   // the block's beginning; the lists follow, each at a multiple of 16
        std::uint64_t counts[14] = {};
        std::int32_t root = 0;
        std::uint32_t usable = 0;
        std::int16_t code_space = 0, constant_space = 0;
        std::uint32_t unused = 0;
        Expression start, next;             // the instruction's address, and the next one's
    };

    bool usable = false;
    std::int32_t root = 0;
    std::size_t context_words = 0;
    List<Decision> decisions;
    List<std::int32_t> places;       // >= 0: a decision; < 0: ~ the first of a list of patterns (or kNone)
    List<Pattern> patterns;
    List<Rest> rests;
    List<Constructor> constructors;
    List<Operand> operands;
    List<ContextChange> changes;
    List<Piece> pieces;
    List<Step> steps;
    List<Value> values;
    List<Named> names;
    List<std::int64_t> numbers;
    List<char> chars;
    List<SpaceOf> spaces;
    std::int16_t code_space = 0, constant_space = 0;
    Expression start, next;
    std::shared_ptr<const SharedBlock> block;
    std::shared_ptr<const void> made_from;  // the description's data: while the tables are used, nothing else is where it is

    // `visit` with each of the lists of `t` (Tables or Lists) and its number.
    template <class T, class Visit>
    static void each_list(T& t, Visit&& visit) {
        int i = 0;
        visit(t.decisions, i++);
        visit(t.places, i++);
        visit(t.patterns, i++);
        visit(t.rests, i++);
        visit(t.constructors, i++);
        visit(t.operands, i++);
        visit(t.changes, i++);
        visit(t.pieces, i++);
        visit(t.steps, i++);
        visit(t.values, i++);
        visit(t.names, i++);
        visit(t.numbers, i++);
        visit(t.chars, i++);
        visit(t.spaces, i++);
    }
};

namespace {

struct Lists {
    bool usable = false;
    std::int32_t root = 0;
    std::vector<Decision> decisions;
    std::vector<std::int32_t> places;
    std::vector<Pattern> patterns;
    std::vector<Rest> rests;
    std::vector<Constructor> constructors;
    std::vector<Operand> operands;
    std::vector<ContextChange> changes;
    std::vector<Piece> pieces;
    std::vector<Step> steps;
    std::vector<Value> values;
    std::vector<Named> names;
    std::vector<std::int64_t> numbers;
    std::vector<char> chars;
    std::vector<SpaceOf> spaces;
    std::int16_t code_space = 0, constant_space = 0;
    Expression start, next;
};

constexpr std::size_t up_to_16(std::size_t n) { return (n + 15) & ~std::size_t{15}; }

}  // namespace

namespace {

constexpr std::int32_t kNone = INT32_MIN;
constexpr std::int64_t kNoNumber = 0xBADBEEF;   // (the runtime's mark for a missing entry)

// ---- making the tables ----------------------------------------------------------------------------------------------------------
class Maker {
public:
    Maker(const ghidra::Sleigh& d, Lists& t) : d_(d), t_(t) {}

    void make() {
        const ghidra::AddrSpace* code = d_.getDefaultCodeSpace();
        if (code->getWordSize() != 1) return;
        for (int i = 0; i < d_.numSpaces(); ++i) {
            const ghidra::AddrSpace* s = d_.getSpace(i);
            t_.spaces.push_back(s == nullptr ? SpaceOf{} : SpaceOf{s->getType() == ghidra::IPTR_CONSTANT, s->getWordSize(), s->getHighest()});
        }
        t_.code_space = static_cast<std::int16_t>(code->getIndex());
        t_.constant_space = static_cast<std::int16_t>(d_.getConstantSpace()->getIndex());
        for (auto [e, kind] : {std::pair{&t_.start, Value::Start}, std::pair{&t_.next, Value::Next}}) {
            e->first = static_cast<std::uint32_t>(t_.values.size());
            e->count = 1;
            t_.values.push_back(Value{kind});
        }
        t_.root = table(d_.getRoot());
        while (!pending_.empty()) {   // (a table's constructors name other tables)
            const ghidra::SubtableSymbol* s = pending_.back();
            pending_.pop_back();
            const std::int32_t first = first_constructor_.at(s);
            for (int i = 0; i < s->getNumConstructors(); ++i) constructor(*s->getConstructor(static_cast<ghidra::uintm>(i)), static_cast<std::size_t>(first + i));
        }
        // (a literal is copied 16 bytes at a time)
        t_.chars.resize(t_.chars.size() + 16);
        t_.usable = true;
    }

private:
    // A table's place: its constructors get their numbers and its decision tree its entries the first time it is named.
    std::int32_t table(const ghidra::SubtableSymbol* s) {
        if (const auto it = tables_.find(s); it != tables_.end()) return it->second;
        const std::int32_t first = static_cast<std::int32_t>(t_.constructors.size());
        t_.constructors.resize(t_.constructors.size() + static_cast<std::size_t>(s->getNumConstructors()));
        first_constructor_[s] = first;
        pending_.push_back(s);
        const std::int32_t at = static_cast<std::int32_t>(t_.places.size());
        t_.places.push_back(kNone);
        tables_[s] = at;
        const std::int32_t p = place(s->getDecisionTree(), first);
        t_.places[static_cast<std::size_t>(at)] = p;
        return at;
    }

    std::int32_t place(const ghidra::DecisionNode* n, std::int32_t first) {
        if (n == nullptr) return kNone;
        if (n->getBitSize() == 0) return patterns(n, first);
        Decision d;
        const std::uint32_t start = static_cast<std::uint32_t>(n->getStartBit());
        d.context = n->isContextDecision() ? 1 : 0;
        d.byte = static_cast<std::uint8_t>(d.context ? start / 32 : start / 8);
        d.up = static_cast<std::uint8_t>(d.context ? start % 32 : start % 8);
        d.down = static_cast<std::uint8_t>(64 - n->getBitSize());
        d.children = static_cast<std::uint32_t>(t_.places.size());
        const std::size_t count = n->getChildren().size();
        const std::int32_t me = static_cast<std::int32_t>(t_.decisions.size());
        t_.decisions.push_back(d);
        t_.places.resize(t_.places.size() + count, kNone);
        for (std::size_t i = 0; i < count; ++i) {
            const std::int32_t p = place(n->getChildren()[i], first);
            t_.places[d.children + i] = p;
        }
        return me;
    }

    std::int32_t patterns(const ghidra::DecisionNode* n, std::int32_t first) {
        const std::size_t from = t_.patterns.size();
        for (const auto& [pattern, ct] : n->getPatterns()) {
            if (pattern->alwaysFalse()) continue;
            Pattern p;
            p.constructor = first + static_cast<std::int32_t>(ct->getId());
            Rest r;
            int low = -1, high = -1;
            bool fits = true;
            const int length = pattern->getLength(false), context_length = pattern->getLength(true);
            for (int i = 0; i < length; ++i) {
                const auto m = static_cast<std::uint8_t>(pattern->getMask(i * 8, 8, false));
                if (m == 0) continue;
                if (i >= 24) {   // (no instruction is that long: it cannot match)
                    fits = false;
                    break;
                }
                r.mask[i] = m;
                r.value[i] = static_cast<std::uint8_t>(pattern->getValue(i * 8, 8, false));
                if (low < 0) low = i;
                high = i;
            }
            for (int i = 0; i < context_length; ++i) {
                const std::uint32_t m = pattern->getMask(i * 8, 8, true), v = pattern->getValue(i * 8, 8, true);
                if (m == 0) continue;
                if (i >= static_cast<int>(kContextWords * 4)) {
                    fits = false;
                    break;
                }
                r.context_mask[i / 4] |= m << (24 - 8 * (i % 4));
                r.context_value[i / 4] |= v << (24 - 8 * (i % 4));
            }
            if (!fits) p.constructor = -1;   // (matching it is the runtime's to do)
            if (low >= 0) {
                p.byte = static_cast<std::uint8_t>(low);
                p.last = static_cast<std::uint8_t>(high);
                for (int i = low; i <= high && i < low + 8; ++i) {
                    p.mask |= static_cast<std::uint64_t>(r.mask[i]) << (8 * (i - low));
                    p.value |= static_cast<std::uint64_t>(r.value[i]) << (8 * (i - low));
                }
                if (high >= low + 8) p.more = true;
            }
            p.context_mask = static_cast<std::uint64_t>(r.context_mask[0]) << 32 | r.context_mask[1];
            p.context_value = static_cast<std::uint64_t>(r.context_value[0]) << 32 | r.context_value[1];
            for (std::size_t w = 2; w < kContextWords; ++w) if (r.context_mask[w] != 0) p.more = true;
            if (p.more) {
                p.rest = static_cast<std::uint32_t>(t_.rests.size());
                t_.rests.push_back(r);
            }
            t_.patterns.push_back(p);
        }
        if (t_.patterns.size() == from) return kNone;
        t_.patterns.back().end = true;
        return ~static_cast<std::int32_t>(from);
    }

    std::uint32_t text(const std::string& s) {
        const auto [it, made] = texts_.try_emplace(s, static_cast<std::uint32_t>(t_.chars.size()));
        if (made) t_.chars.insert(t_.chars.end(), s.begin(), s.end());
        return it->second;
    }

    // An expression's steps, as evaluated at a node whose own start is `self` (an operand's, or the constructor's). False: not one
    // these tables can hold. `nested`: inside an operand's value.
    bool steps_of(const ghidra::PatternExpression* e, const ghidra::Constructor& ct, From from, std::uint32_t base, std::vector<Value>& out, int depth) {
        if (e == nullptr || depth > 24) return false;
        Value v;
        v.from = from;
        v.base = static_cast<std::uint16_t>(base);
        if (const auto* k = dynamic_cast<const ghidra::ConstantValue*>(e)) {
            v.kind = Value::Constant;
            v.constant = k->getConstant();
        } else if (const auto* f = dynamic_cast<const ghidra::TokenField*>(e)) {
            v.kind = Value::Token;
            v.big = f->isBigEndian();
            v.negative = f->getSignBit();
            v.first = static_cast<std::uint8_t>(f->getByteStart());
            const int bytes = f->getByteEnd() - f->getByteStart() + 1, bits = f->getBitEnd() - f->getBitStart() + 1;
            if (bytes < 1 || bytes > 8 || bits < 1 || bits > 64) return false;
            v.bytes = static_cast<std::uint8_t>(bytes);
            v.bits = static_cast<std::uint8_t>(bits);
            v.shift = static_cast<std::uint8_t>(f->getShift());
            if (v.shift + bits > 8 * bytes) return false;
        } else if (const auto* c = dynamic_cast<const ghidra::ContextField*>(e)) {
            const int bits = c->getEndBit() - c->getStartBit() + 1;
            if (bits < 1 || bits > 32 || c->getEndBit() >= static_cast<int>(kContextWords * 32)) return false;
            v.kind = Value::Context;
            v.negative = c->getSignBit();
            v.first = static_cast<std::uint8_t>(c->getStartBit());
            v.bits = static_cast<std::uint8_t>(bits);
        } else if (dynamic_cast<const ghidra::StartInstructionValue*>(e) != nullptr) {
            v.kind = Value::Start;
        } else if (dynamic_cast<const ghidra::EndInstructionValue*>(e) != nullptr) {
            v.kind = Value::Next;
        } else if (const auto* o = dynamic_cast<const ghidra::OperandValue*>(e)) {
            if (o->getIndex() >= ct.getNumOperands() || o->getConstructor() != &ct) return false;
            const ghidra::OperandSymbol* sym = ct.getOperand(o->getIndex());
            const ghidra::PatternExpression* inner = sym->getDefiningExpression();
            if (inner == nullptr) {
                const ghidra::TripleSymbol* triple = sym->getDefiningSymbol();
                if (triple == nullptr || triple->getType() == ghidra::SleighSymbol::subtable_symbol) return false;
                inner = triple->getPatternExpression();
                if (inner == nullptr) {   // (the runtime's answer for one with no value)
                    out.push_back(Value{});
                    return true;
                }
            }
            if (sym->getOffsetBase() < 0) {
                // (inside another operand's value, the runtime counts from where that one is)
                const std::uint32_t more = static_cast<std::uint32_t>(sym->getRelativeOffset());
                if (depth_in_operand_ > 0 && from == From::Operand) return false;
                const std::uint32_t start = depth_in_operand_ > 0 ? base + more : more;
                ++depth_in_operand_;
                const bool ok = steps_of(inner, ct, From::Constructor, start, out, depth + 1);
                --depth_in_operand_;
                return ok;
            }
            if (depth_in_operand_ > 0) return false;
            ++depth_in_operand_;
            const bool ok = steps_of(inner, ct, From::Operand, static_cast<std::uint32_t>(o->getIndex()), out, depth + 1);
            --depth_in_operand_;
            return ok;
        } else if (const auto* b = dynamic_cast<const ghidra::BinaryExpression*>(e)) {
            if (!steps_of(b->getLeft(), ct, from, base, out, depth + 1) || !steps_of(b->getRight(), ct, from, base, out, depth + 1)) return false;
            if (dynamic_cast<const ghidra::PlusExpression*>(e)) v.kind = Value::Plus;
            else if (dynamic_cast<const ghidra::SubExpression*>(e)) v.kind = Value::Sub;
            else if (dynamic_cast<const ghidra::MultExpression*>(e)) v.kind = Value::Mult;
            else if (dynamic_cast<const ghidra::LeftShiftExpression*>(e)) v.kind = Value::Left;
            else if (dynamic_cast<const ghidra::RightShiftExpression*>(e)) v.kind = Value::Right;
            else if (dynamic_cast<const ghidra::AndExpression*>(e)) v.kind = Value::And;
            else if (dynamic_cast<const ghidra::OrExpression*>(e)) v.kind = Value::Or;
            else if (dynamic_cast<const ghidra::XorExpression*>(e)) v.kind = Value::Xor;
            else return false;   // (a division: by zero it is the runtime's to say)
        } else if (const auto* u = dynamic_cast<const ghidra::UnaryExpression*>(e)) {
            if (!steps_of(u->getUnary(), ct, from, base, out, depth + 1)) return false;
            if (dynamic_cast<const ghidra::MinusExpression*>(e)) v.kind = Value::Minus;
            else if (dynamic_cast<const ghidra::NotExpression*>(e)) v.kind = Value::Not;
            else return false;
        } else {
            return false;
        }
        out.push_back(v);
        return true;
    }

    bool expression(const ghidra::PatternExpression* e, const ghidra::Constructor& ct, Expression& out) {
        std::vector<Value> v;
        depth_in_operand_ = 0;
        if (!steps_of(e, ct, From::Self, 0, v, 0) || v.size() > 32) return false;
        out.first = static_cast<std::uint32_t>(t_.values.size());
        out.count = static_cast<std::uint32_t>(v.size());
        t_.values.insert(t_.values.end(), v.begin(), v.end());
        return true;
    }

    static std::int16_t index_of(const ghidra::AddrSpace* s) { return s == nullptr ? std::int16_t{-1} : static_cast<std::int16_t>(s->getIndex()); }

    bool operand(const ghidra::OperandSymbol* sym, const ghidra::Constructor& ct, Operand& o) {
        o.offset = static_cast<std::uint16_t>(sym->getRelativeOffset());
        o.base = static_cast<std::int8_t>(sym->getOffsetBase());
        o.minimum = static_cast<std::uint16_t>(sym->getMinimumLength());
        const ghidra::TripleSymbol* triple = sym->getDefiningSymbol();
        if (triple == nullptr) {
            o.print = Print::Number;
            return expression(sym->getDefiningExpression(), ct, o.value);
        }
        switch (triple->getType()) {
            case ghidra::SleighSymbol::subtable_symbol:
                o.table = table(static_cast<const ghidra::SubtableSymbol*>(triple));
                o.print = Print::Constructor;
                return true;
            case ghidra::SleighSymbol::value_symbol:
            case ghidra::SleighSymbol::context_symbol:
                o.print = Print::Number;
                return expression(static_cast<const ghidra::ValueSymbol*>(triple)->getPatternValue(), ct, o.value);
            case ghidra::SleighSymbol::valuemap_symbol: {
                const auto* s = static_cast<const ghidra::ValueMapSymbol*>(triple);
                o.print = Print::NumberTable;
                o.checked = true;
                o.names = static_cast<std::uint32_t>(t_.numbers.size());
                o.name_count = static_cast<std::uint32_t>(s->getValueTable().size());
                for (const ghidra::intb n : s->getValueTable()) t_.numbers.push_back(n);
                return expression(s->getPatternValue(), ct, o.value);
            }
            case ghidra::SleighSymbol::name_symbol: {
                const auto* s = static_cast<const ghidra::NameSymbol*>(triple);
                o.print = Print::Name;
                o.checked = true;
                o.names = static_cast<std::uint32_t>(t_.names.size());
                o.name_count = static_cast<std::uint32_t>(s->getNameTable().size());
                for (const std::string& n : s->getNameTable()) {
                    Named e;
                    e.text = text(n);
                    e.size = n == "\t" ? std::uint16_t{0xffff} : static_cast<std::uint16_t>(n.size());
                    t_.names.push_back(e);
                }
                return expression(s->getPatternValue(), ct, o.value);
            }
            case ghidra::SleighSymbol::varnodelist_symbol: {
                const auto* s = static_cast<const ghidra::VarnodeListSymbol*>(triple);
                o.print = Print::Name;
                o.checked = true;
                o.names = static_cast<std::uint32_t>(t_.names.size());
                o.name_count = static_cast<std::uint32_t>(s->getVarnodeTable().size());
                for (const ghidra::VarnodeSymbol* n : s->getVarnodeTable()) {
                    Named e;
                    e.size = 0xffff;
                    if (n != nullptr) {
                        e.text = text(n->getName());
                        e.size = static_cast<std::uint16_t>(n->getName().size());
                        e.space = index_of(n->getFixedVarnode().space);
                        e.place = n->getFixedVarnode().offset;
                    }
                    t_.names.push_back(e);
                }
                return expression(s->getPatternValue(), ct, o.value);
            }
            case ghidra::SleighSymbol::varnode_symbol: {
                const auto* s = static_cast<const ghidra::VarnodeSymbol*>(triple);
                o.print = Print::Literal;
                o.names = text(s->getName());
                o.name_count = static_cast<std::uint32_t>(s->getName().size());
                o.space = index_of(s->getFixedVarnode().space);
                o.place = s->getFixedVarnode().offset;
                return true;
            }
            case ghidra::SleighSymbol::epsilon_symbol:
                o.print = Print::Literal;
                o.names = text("0");
                o.name_count = 1;
                o.space = t_.constant_space;
                return true;
            case ghidra::SleighSymbol::start_symbol: o.print = Print::Start; return true;
            case ghidra::SleighSymbol::end_symbol: o.print = Print::Next; return true;
            default: return false;
        }
    }

    static Constant constant(const ghidra::ConstTpl& c) {
        Constant k;
        switch (c.getType()) {
            case ghidra::ConstTpl::real: k.kind = Constant::Real, k.value = c.getReal(); break;
            case ghidra::ConstTpl::spaceid: k.kind = Constant::Space, k.value = static_cast<std::uint64_t>(c.getSpace()->getIndex()); break;
            case ghidra::ConstTpl::j_start: k.kind = Constant::Start; break;
            case ghidra::ConstTpl::j_next: k.kind = Constant::Next; break;
            case ghidra::ConstTpl::handle:
                k.operand = static_cast<std::uint8_t>(c.getHandleIndex());
                if (c.getSelect() == ghidra::ConstTpl::v_space) k.kind = Constant::OperandSpace;
                else if (c.getSelect() == ghidra::ConstTpl::v_offset) k.kind = Constant::OperandOffset;
                break;
            default: break;
        }
        return k;
    }
    Constant space_constant(const ghidra::ConstTpl& c) const {
        Constant k = constant(c);
        if (c.getType() == ghidra::ConstTpl::j_curspace) k.kind = Constant::Space, k.value = static_cast<std::uint64_t>(t_.code_space);
        return k;
    }

    void way_out(const ghidra::Constructor& ct, Constructor& c) {
        const ghidra::ConstructTpl* tpl = ct.getTempl();
        c.steps = static_cast<std::uint32_t>(t_.steps.size());
        if (tpl == nullptr || ct.getNumSections() > 0) {   // (no p-code: the runtime says what that is)
            c.leaves = true;
            Step s;
            t_.steps.push_back(s);
            c.step_count = 1;
            return;
        }
        c.has_template = true;
        std::vector<Step> steps;
        // (an operand whose value a p-code operation names must have one: the runtime refuses the instruction otherwise)
        auto needs = [&](const ghidra::VarnodeTpl* v) {
            if (v == nullptr) return;
            const Constant k = constant(v->getSpace());
            if (k.kind != Constant::OperandSpace) return;
            const ghidra::TripleSymbol* triple = ct.getOperand(k.operand)->getDefiningSymbol();
            if (triple == nullptr || triple->getType() != ghidra::SleighSymbol::subtable_symbol) return;
            for (const Step& s : steps) if (s.kind == Step::HasValue && s.operand == k.operand) return;
            Step s;
            s.kind = Step::HasValue;
            s.operand = k.operand;
            steps.push_back(s);
        };
        for (const ghidra::OpTpl* op : tpl->getOpvec()) {
            Step s;
            switch (op->getOpcode()) {
                case ghidra::CPUI_MULTIEQUAL: {   // (a build)
                    const auto index = static_cast<int>(op->getIn(0)->getOffset().getReal());
                    const ghidra::TripleSymbol* triple = ct.getOperand(index)->getDefiningSymbol();
                    if (triple == nullptr || triple->getType() != ghidra::SleighSymbol::subtable_symbol) continue;
                    s.kind = Step::Build;
                    s.operand = static_cast<std::uint8_t>(index);
                    steps.push_back(s);
                    continue;
                }
                case ghidra::CPUI_PTRADD: continue;    // (a label)
                case ghidra::CPUI_INDIRECT:            // (a delay slot)
                case ghidra::CPUI_PTRSUB:              // (a crossbuild)
                    c.leaves = true;
                    steps.push_back(s);
                    continue;
                default: break;
            }
            for (int i = 0; i < op->numInput(); ++i) needs(op->getIn(i));
            needs(op->getOut());
            switch (op->getOpcode()) {
                case ghidra::CPUI_BRANCH: s.kind = Step::Branch; break;
                case ghidra::CPUI_CBRANCH: s.kind = Step::ConditionalBranch; break;
                case ghidra::CPUI_CALL: s.kind = Step::Call; break;
                case ghidra::CPUI_CALLIND: s.kind = Step::CallIndirect; break;
                case ghidra::CPUI_RETURN: s.kind = Step::Return; break;
                case ghidra::CPUI_BRANCHIND: s.kind = Step::Indirect; break;
                default: s.kind = Step::Anything; break;
            }
            if (s.kind == Step::Anything) {
                if (steps.empty() || steps.back().kind != Step::Anything) steps.push_back(s);
                continue;
            }
            c.leaves = true;
            if (s.kind == Step::Branch || s.kind == Step::ConditionalBranch || s.kind == Step::Call) {
                s.space = space_constant(op->getIn(0)->getSpace());
                s.offset = constant(op->getIn(0)->getOffset());
                if (op->getIn(0)->isRelative()) s.offset.kind = Constant::Real;
            }
            steps.push_back(s);
        }
        if (steps.size() > 0xffff) c.unknown = true, steps.clear();
        c.step_count = static_cast<std::uint16_t>(steps.size());
        t_.steps.insert(t_.steps.end(), steps.begin(), steps.end());
        if (const ghidra::HandleTpl* r = tpl->getResult()) {
            c.exports = true;
            c.value_space = space_constant(r->getSpace());
            c.value_offset = constant(r->getPtrOffset());
            if (r->getPtrSpace().getType() != ghidra::ConstTpl::real) {
                c.pointed = true;
                c.pointer_space = space_constant(r->getPtrSpace());
            }
        }
    }

    void constructor(const ghidra::Constructor& ct, std::size_t number) {
        Constructor c;
        c.minimum = static_cast<std::uint16_t>(ct.getMinimumLength());
        const std::size_t count = static_cast<std::size_t>(ct.getNumOperands());
        if (count > 100 || (ct.getTempl() != nullptr && ct.getTempl()->delaySlot() > 0)) c.unknown = true;
        std::vector<Operand> operands(count);
        for (std::size_t i = 0; i < count; ++i)
            if (!operand(ct.getOperand(static_cast<int>(i)), ct, operands[i])) c.unknown = true;
        c.operands = static_cast<std::uint32_t>(t_.operands.size());
        c.operand_count = static_cast<std::uint16_t>(count);
        t_.operands.insert(t_.operands.end(), operands.begin(), operands.end());

        std::vector<ContextChange> changes;
        for (int i = 0; i < ct.getNumContextChanges(); ++i) {
            const auto* op = dynamic_cast<const ghidra::ContextOp*>(ct.getContextChange(i));
            ContextChange k;
            if (op == nullptr || op->getWordIndex() >= static_cast<int>(kContextWords) || !expression(op->getPatternExpression(), ct, k.value)) {
                c.unknown = true;   // (a change for the instructions after this one)
                break;
            }
            k.word = static_cast<std::uint8_t>(op->getWordIndex());
            k.shift = static_cast<std::uint8_t>(op->getShift());
            k.mask = op->getMask();
            changes.push_back(k);
        }
        c.changes = static_cast<std::uint32_t>(t_.changes.size());
        c.change_count = static_cast<std::uint16_t>(changes.size());
        t_.changes.insert(t_.changes.end(), changes.begin(), changes.end());

        c.pieces = static_cast<std::uint32_t>(t_.pieces.size());
        c.piece_count = static_cast<std::uint16_t>(ct.getNumPrintPieces());
        c.space_at = static_cast<std::int16_t>(ct.getFirstWhitespace());
        for (int i = 0; i < ct.getNumPrintPieces(); ++i) {
            const std::string& s = ct.getPrintPiece(i);
            Piece p;
            if (!s.empty() && s[0] == '\n') {
                p.operand = static_cast<std::int16_t>(s[1] - 'A');
            } else {
                p.text = text(s);
                p.size = static_cast<std::uint16_t>(s.size());
            }
            t_.pieces.push_back(p);
        }
        if (c.piece_count == 1 && t_.pieces.back().operand >= 0 && operands[static_cast<std::size_t>(t_.pieces.back().operand)].table >= 0) c.only = t_.pieces.back().operand;
        way_out(ct, c);
        t_.constructors[number] = c;
    }

    const ghidra::Sleigh& d_;
    Lists& t_;
    std::unordered_map<const ghidra::SubtableSymbol*, std::int32_t> tables_, first_constructor_;
    std::vector<const ghidra::SubtableSymbol*> pending_;
    std::unordered_map<std::string, std::uint32_t> texts_;
    int depth_in_operand_ = 0;
};


inline char* write_number(char* out, std::int64_t v) {
    std::uint64_t n = static_cast<std::uint64_t>(v);
    if (v < 0) *out++ = '-', n = 0 - n;
    *out++ = '0';
    *out++ = 'x';
    int digits = 1;
    for (std::uint64_t left = n >> 4; left != 0; left >>= 4) ++digits;
    for (int i = digits; i-- > 0; n >>= 4) out[i] = "0123456789abcdef"[n & 15];
    return out + digits;
}

// ---- reading --------------------------------------------------------------------------------------------------------------------
template <class T>
struct Reading {
    Reading(const T& tables, const std::uint8_t* bytes, std::uint64_t at) : t(tables), code(bytes), address(at) {}   // (the nodes left as they are)
    const T& t;
    const std::uint8_t* code;
    std::uint64_t address;
    std::uint32_t context[kContextWords + 1];
    std::uint32_t used = 1;
    bool leaves = false;
    bool unknown = false;
    Node nodes[kNodes];

    // ---- what a shape is made of: the bytes that decided the reading, in the order they did (the next one looked at is decided by
    // those before it, so they are the way to the shape), and the numbers that are not decided by them
    struct Made {   // a number made from the other bytes or the address
        const Expression* expression = nullptr;   // null: a fixed number
        const Node* parent = nullptr;
        std::uint32_t self = 0;
        std::int64_t space = -1;                  // the space it is cut to, or -1
    };
    struct Gap {
        Made number;
        std::uint32_t from, to;   // its place in the text
    };
    // (a byte, or, kZero added, only whether it is zero: what an address form with a displacement of 0 of its own asks)
    static constexpr std::uint8_t kZero = 16;
    std::uint8_t decided_by[2 * kBytes];
    std::uint32_t decided_count = 0;
    std::uint32_t decided = 0;    // the bytes known by them, as bits, and those known only not to be zero
    std::uint32_t not_zero = 0;
    bool fixed = true;            // no shape: something else decided it (the address, a number)
    Gap gaps[8];
    std::uint32_t gap_count = 0;
    char* text = nullptr;

    void decide(std::uint32_t at) {
        if (at >= kBytes || (decided >> at & 1) != 0) return;
        decided |= 1u << at;
        decided_by[decided_count++] = static_cast<std::uint8_t>(at);
    }
    // Whether the bytes at `offset` are the pattern's, looking at no more of them than it takes to say.
    bool compare(const Pattern& q, std::uint32_t offset) {
        const std::uint32_t from = q.more ? 0 : q.byte, count = q.more ? 24 : 8;
        auto mask_of = [&](std::uint32_t k) { return q.more ? t.rests[q.rest].mask[k] : static_cast<std::uint8_t>(q.mask >> (8 * k)); };
        auto value_of = [&](std::uint32_t k) { return q.more ? t.rests[q.rest].value[k] : static_cast<std::uint8_t>(q.value >> (8 * k)); };
        for (std::uint32_t k = 0; k < count && offset + from + k < kBytes; ++k) {   // (first what is known)
            const std::uint32_t at = offset + from + k;
            const std::uint8_t mask = mask_of(k);
            if ((decided >> at & 1) != 0 && (code[at] & mask) != value_of(k)) return false;
            if ((not_zero >> at & 1) != 0 && mask == 0xff && value_of(k) == 0) return false;
        }
        for (std::uint32_t k = 0; k < count && offset + from + k < kBytes; ++k) {
            const std::uint32_t at = offset + from + k;
            const std::uint8_t mask = mask_of(k), value = value_of(k);
            if (mask == 0 || (decided >> at & 1) != 0) continue;
            if (mask == 0xff && value == 0) {
                decided_by[decided_count++] = static_cast<std::uint8_t>(at | kZero);
                (code[at] == 0 ? decided : not_zero) |= 1u << at;
            } else {
                decide(at);
            }
            if ((code[at] & mask) != value) return false;
        }
        return true;
    }
    // The bytes an expression reads decide what is read.
    void decide(const Expression& e, const Node& parent, std::uint32_t self) {
        const Value* v = &t.values[e.first];
        for (const Value* const end = v + e.count; v != end; ++v) {
            if (v->kind == Value::Token) for (std::uint32_t k = 0; k < v->bytes; ++k) decide(start_of(*v, parent, self) + v->first + k);
            if (v->kind == Value::Start || v->kind == Value::Next) fixed = false;
        }
    }
    bool is_decided(const Expression& e, const Node& parent, std::uint32_t self) const {
        const Value* v = &t.values[e.first];
        for (const Value* const end = v + e.count; v != end; ++v) {
            if (v->kind == Value::Start || v->kind == Value::Next) return false;
            if (v->kind == Value::Token)
                for (std::uint32_t k = 0; k < v->bytes; ++k) {
                    const std::uint32_t at = start_of(*v, parent, self) + v->first + k;
                    if (at < kBytes && (decided >> at & 1) == 0) return false;
                }
        }
        return true;
    }
    Made made_of(const Expression& e, const Node& parent, std::uint32_t self) const {
        return is_decided(e, parent, self) ? Made{} : Made{&e, &parent, self, -1};
    }

    std::uint64_t context_at(std::size_t word) const { return static_cast<std::uint64_t>(context[word]) << 32 | context[word + 1]; }

    // ---- values
    std::int64_t token(const Value& v, std::uint32_t offset) {
        const std::uint32_t at = offset + v.first;
        if (at >= kBytes) {
            unknown = true;
            return 0;
        }
        std::uint64_t raw = load64(code + at);
        if (v.big) raw = swap64(raw) >> (64 - 8 * v.bytes);
        raw = raw >> v.shift << (64 - v.bits);
        return v.negative ? static_cast<std::int64_t>(raw) >> (64 - v.bits) : static_cast<std::int64_t>(raw >> (64 - v.bits));
    }
    std::uint32_t start_of(const Value& v, const Node& parent, std::uint32_t self) const {
        switch (v.from) {
            case From::Self: return self;
            case From::Constructor: return parent.offset + v.base;
            default: return nodes[parent.children + v.base].offset;
        }
    }
    std::int64_t value(const Expression& e, const Node& parent, std::uint32_t self) {
        const Value* v = &t.values[e.first];
        if (e.count == 1 && v->kind == Value::Token) return token(*v, start_of(*v, parent, self));
        return evaluate(v, e.count, parent, self);
    }
    std::int64_t evaluate(const Value* v, std::uint32_t count, const Node& parent, std::uint32_t self) {
        std::int64_t stack[34];
        std::int64_t* top = stack;   // (one past the last)
        for (const Value* const end = v + count; v != end; ++v) {
            switch (v->kind) {
                case Value::Constant: *top++ = v->constant; break;
                case Value::Token: *top++ = token(*v, start_of(*v, parent, self)); break;
                case Value::Context: {
                    const std::uint64_t raw = context_at(v->first / 32) << (v->first % 32);
                    *top++ = v->negative ? static_cast<std::int64_t>(raw) >> (64 - v->bits) : static_cast<std::int64_t>(raw >> (64 - v->bits));
                    break;
                }
                case Value::Start: *top++ = static_cast<std::int64_t>(address); break;
                case Value::Next: *top++ = static_cast<std::int64_t>(next()); break;
                case Value::Plus: --top; top[-1] = static_cast<std::int64_t>(static_cast<std::uint64_t>(top[-1]) + static_cast<std::uint64_t>(top[0])); break;
                case Value::Sub: --top; top[-1] = static_cast<std::int64_t>(static_cast<std::uint64_t>(top[-1]) - static_cast<std::uint64_t>(top[0])); break;
                case Value::Mult: --top; top[-1] = static_cast<std::int64_t>(static_cast<std::uint64_t>(top[-1]) * static_cast<std::uint64_t>(top[0])); break;
                case Value::Left: --top; top[-1] = static_cast<std::int64_t>(static_cast<std::uint64_t>(top[-1]) << (top[0] & 63)); break;
                case Value::Right: --top; top[-1] = top[-1] >> (top[0] & 63); break;
                case Value::And: --top; top[-1] &= top[0]; break;
                case Value::Or: --top; top[-1] |= top[0]; break;
                case Value::Xor: --top; top[-1] ^= top[0]; break;
                case Value::Minus: top[-1] = static_cast<std::int64_t>(0 - static_cast<std::uint64_t>(top[-1])); break;
                case Value::Not: top[-1] = ~top[-1]; break;
                default: unknown = true; return 0;
            }
        }
        return stack[0];
    }
    // The address after the instruction, as an address of the code space.
    std::uint64_t next() {
        if (nodes[0].length == 0) unknown = true;   // (asked before the instruction is read to its end)
        return wrap(address + nodes[0].length, t.code_space);
    }
    std::uint64_t wrap(std::uint64_t offset, std::int64_t space) const {
        const std::uint64_t highest = t.spaces[static_cast<std::size_t>(space)].highest;
        if (offset <= highest) return offset;
        const std::int64_t size = static_cast<std::int64_t>(highest + 1);
        const std::int64_t rest = static_cast<std::int64_t>(offset) % size;
        return static_cast<std::uint64_t>(rest < 0 ? rest + size : rest);
    }

    // ---- the constructors
    // The constructor `offset`'s bytes choose in the table at `place`, or -1 (none, or, with `unknown` set, not known).
    std::int32_t choose(std::int32_t table, std::uint32_t offset) {
        std::int32_t p = t.places[static_cast<std::size_t>(table)];
        while (p >= 0) {
            const Decision& d = t.decisions[static_cast<std::size_t>(p)];
            std::uint64_t raw;
            if (d.context) {
                raw = context_at(d.byte);
            } else {
                const std::uint32_t at = offset + d.byte;
                if (at >= kBytes) {
                    unknown = true;
                    return -1;
                }
                for (std::uint32_t k = 0; k <= (static_cast<std::uint32_t>(d.up) + 63 - d.down) / 8; ++k) decide(at + k);
                raw = load_big(code + at);
            }
            p = t.places[d.children + static_cast<std::size_t>(raw << d.up >> d.down)];
        }
        if (p == kNone) return -1;
        const std::uint64_t now = context_at(0);
        for (const Pattern* q = &t.patterns[static_cast<std::size_t>(~p)];; ++q) {
            if ((now & q->context_mask) == q->context_value) {
                if (offset + q->last >= kBytes) {
                    unknown = true;
                    return -1;
                }
                if (compare(*q, offset) && (!q->more || matches(t.rests[q->rest]))) {
                    if (q->constructor < 0) unknown = true;
                    return q->constructor;
                }
            }
            if (q->end) return -1;
        }
    }
    bool matches(const Rest& r) const {   // (the context past its first words)
        for (std::size_t w = 0; w < kContextWords; ++w) if ((context[w] & r.context_mask[w]) != r.context_value[w]) return false;
        return true;
    }

    // The node `at` (its offset set) and all under it. False: no instruction, or not known.
    bool parse(std::int32_t table, Node& node, int depth) {
        const std::uint32_t offset = node.offset;
        const std::int32_t chosen = choose(table, offset);
        node.constructor = chosen;
        if (chosen < 0) return false;
        const Constructor& c = t.constructors[static_cast<std::size_t>(chosen)];
        if (c.unknown || used + c.operand_count > kNodes || depth > kDepth) {
            unknown = true;
            return false;
        }
        leaves = leaves || c.leaves;
        node.children = used;
        for (std::uint32_t i = 0; i < c.change_count; ++i) {
            const ContextChange& k = t.changes[c.changes + i];
            decide(k.value, node, offset);
            const auto v = static_cast<std::uint32_t>(value(k.value, node, offset)) << k.shift;
            context[k.word] = (context[k.word] & ~k.mask) | (v & k.mask);
        }
        Node* const children = nodes + used;
        used += c.operand_count;
        std::uint32_t end = offset + c.minimum;
        const Operand* o = t.operands.data() + c.operands;
        for (std::uint32_t i = 0; i < c.operand_count; ++i, ++o) {
            Node& child = children[i];
            child.offset = o->offset + (o->base < 0 ? offset : children[o->base].offset + children[o->base].length);
            if (o->table >= 0) {
                child.length = 0;
                if (!parse(o->table, child, depth + 1)) return false;
            } else {
                child.length = o->minimum;
                if (o->checked) decide(o->value, node, child.offset);
                if (o->checked && !has_entry(*o, value(o->value, node, child.offset))) {
                    return false;
                }
            }
            const std::uint32_t reached = child.offset + child.length;
            if (reached > end) end = reached;
        }
        node.length = end - offset;
        return !unknown;
    }
    bool has_entry(const Operand& o, std::int64_t index) const {
        if (index < 0 || index >= static_cast<std::int64_t>(o.name_count)) return false;
        const std::size_t at = o.names + static_cast<std::size_t>(index);
        return o.print == Print::NumberTable ? t.numbers[at] != kNoNumber : t.names[at].size != 0xffff;
    }

    // ---- the text
    char* out = nullptr;
    char* limit = nullptr;   // (32 bytes before the end)

    void put(std::uint32_t text, std::uint32_t size) {
        if (out + size > limit) {
            unknown = true;
            return;
        }
        const char* from = t.chars.data() + text;
        if (size <= 16) std::memcpy(out, from, 16);
        else std::memcpy(out, from, size);
        out += size;
    }
    void put_number(std::int64_t v) {
        if (out > limit) {
            unknown = true;
            return;
        }
        out = write_number(out, v);
    }
    void print_operand(const Constructor& c, const Node& node, std::int32_t i) {
        const Operand& o = t.operands[c.operands + static_cast<std::uint32_t>(i)];
        const Node& child = nodes[node.children + static_cast<std::uint32_t>(i)];
        switch (o.print) {
            case Print::Constructor: {
                const Constructor& sub = t.constructors[static_cast<std::size_t>(child.constructor)];
                print(sub, child, 0, sub.piece_count);
                break;
            }
            case Print::Number: {
                const Made m = made_of(o.value, node, child.offset);
                const auto from = static_cast<std::uint32_t>(out - text);
                put_number(value(o.value, node, child.offset));
                if (m.expression == nullptr) break;
                if (gap_count == std::size(gaps)) fixed = false;
                else gaps[gap_count++] = Gap{m, from, static_cast<std::uint32_t>(out - text)};
                break;
            }
            case Print::Name:
            case Print::NumberTable: {
                const std::int64_t index = value(o.value, node, child.offset);
                if (!has_entry(o, index)) {   // (its context changed after it was checked)
                    unknown = true;
                    return;
                }
                const std::size_t at = o.names + static_cast<std::size_t>(index);
                if (o.print == Print::Name) put(t.names[at].text, t.names[at].size);
                else put_number(t.numbers[at]);
                break;
            }
            case Print::Literal: put(o.names, o.name_count); break;
            case Print::Start: put_address(address); break;
            case Print::Next: put_address(next()); break;
            default: unknown = true;
        }
    }
    void put_address(std::uint64_t a) {
        fixed = false;
        if (static_cast<std::int64_t>(a) < 0) unknown = true;   // (the runtime prints it without a sign)
        else put_number(static_cast<std::int64_t>(a));
    }
    void print(const Constructor& c, const Node& node, std::int32_t from, std::int32_t to) {
        const Piece* p = t.pieces.data() + c.pieces + from;
        for (const Piece* const end = t.pieces.data() + c.pieces + to; p < end; ++p) {
            if (p->operand < 0) put(p->text, p->size);
            else print_operand(c, node, p->operand);
        }
    }

    // ---- the way out
    struct Place {
        enum Kind : std::uint8_t { Fixed, None, Unknown } kind = Unknown;
        std::int64_t space = 0;
        std::uint64_t offset = 0;
        Made made;   // how its offset is made, when it is no fixed number
    };
    void cut(Place& p, std::int64_t space) {   // its offset cut to a space's size
        p.offset = wrap(p.offset, space);
        const auto highest = [&](std::int64_t s) { return t.spaces[static_cast<std::size_t>(s)].highest; };
        if (p.made.expression == nullptr || highest(space) == ~std::uint64_t{0}) return;
        if (p.made.space >= 0 && highest(p.made.space) != highest(space)) fixed = false;
        p.made.space = space;
    }
    // What the operand `i` of `node` is as a value: a fixed place (a constant is one of the constant space), nothing, or not known.
    Place place_of(const Node& node, std::uint32_t i) {
        const Constructor& c = t.constructors[static_cast<std::size_t>(node.constructor)];
        const Operand& o = t.operands[c.operands + i];
        const Node& child = nodes[node.children + i];
        Place p;
        p.kind = Place::Fixed;
        if (o.table < 0) {
            switch (o.print) {
                case Print::Literal: p.space = o.space, p.offset = o.place; return p;
                case Print::Start: p.space = t.code_space, p.offset = address, p.made.expression = &t.start; return p;
                case Print::Next: p.space = t.code_space, p.offset = next(), p.made.expression = &t.next; return p;
                default: break;
            }
            const std::int64_t v = value(o.value, node, child.offset);
            p.space = t.constant_space;
            p.offset = static_cast<std::uint64_t>(v);
            p.made = made_of(o.value, node, child.offset);
            if (o.print == Print::Name || o.print == Print::NumberTable) {
                if (!has_entry(o, v)) return Place{};
                const std::size_t at = o.names + static_cast<std::size_t>(v);
                if (o.print == Print::NumberTable) p.offset = static_cast<std::uint64_t>(t.numbers[at]);
                else if (t.names[at].space >= 0) p.space = t.names[at].space, p.offset = t.names[at].place;
            }
            return p;
        }
        const Constructor& sub = t.constructors[static_cast<std::size_t>(child.constructor)];
        if (!sub.has_template) return Place{};
        if (!sub.exports) {
            p.kind = Place::None;
            return p;
        }
        const Place space = space_of(sub.value_space, child);
        if (space.kind != Place::Fixed) return space;
        p.space = space.space;
        if (sub.pointed) {
            const Place pointer = space_of(sub.pointer_space, child);
            if (pointer.kind != Place::Fixed || !t.spaces[static_cast<std::size_t>(pointer.space)].constant) return Place{};
        }
        const Place offset = offset_of(sub.value_offset, child);
        if (offset.kind != Place::Fixed) return Place{};
        p.offset = offset.offset;
        p.made = offset.made;
        if (sub.pointed && t.spaces[static_cast<std::size_t>(p.space)].unit != 1) p.offset *= t.spaces[static_cast<std::size_t>(p.space)].unit, fixed = false;
        if (sub.pointed || sub.value_offset.kind != Constant::OperandOffset) cut(p, p.space);
        return p;
    }
    Place space_of(const Constant& k, const Node& node) {
        if (k.kind == Constant::OperandSpace) return place_of(node, k.operand);
        Place p;
        if (k.kind == Constant::Space) p.kind = Place::Fixed, p.space = static_cast<std::int64_t>(k.value);
        return p;
    }
    Place offset_of(const Constant& k, const Node& node) {
        Place p;
        p.kind = Place::Fixed;
        switch (k.kind) {
            case Constant::Real: p.offset = k.value; return p;
            case Constant::Start: p.offset = address, p.made.expression = &t.start; return p;
            case Constant::Next: p.offset = next(), p.made.expression = &t.next; return p;
            case Constant::OperandOffset: return place_of(node, k.operand);
            default: return Place{};
        }
    }

    // (the runtime reader's FlowOf, sleigh_reader.cc, told the same operations in the same order; the numbers are Flow's)
    enum Way : std::uint8_t { kNextOne, kBranch, kJump, kCall, kCallIndirect, kReturn, kIndirect };
    std::uint8_t way = kNextOne;
    bool has_target = false, conditional = false, pending = false;
    bool chance = false;   // the last conditional branch goes to the instruction itself or the next only if its number happens to
    std::uint64_t target = 0;
    Made target_made;

    void set(std::uint8_t w, bool has, std::uint64_t to, const Made& made = Made{}) { way = w, has_target = has, target = to, target_made = made; }
    bool walk(const Node& node) {
        const Constructor& c = t.constructors[static_cast<std::size_t>(node.constructor)];
        const Step* s = t.steps.data() + c.steps;
        for (const Step* const end = s + c.step_count; s < end; ++s) {
            if (s->kind == Step::Build) {
                if (!walk(nodes[node.children + s->operand])) return false;
                continue;
            }
            if (s->kind == Step::Unknown) return false;
            if (s->kind == Step::HasValue) {
                const Constructor& sub = t.constructors[static_cast<std::size_t>(nodes[node.children + s->operand].constructor)];
                if (sub.has_template && sub.exports && sub.value_space.kind == Constant::Space) continue;
                if (!sub.has_template || !sub.exports || place_of(node, s->operand).kind == Place::None) return false;
                continue;
            }
            if (chance) fixed = chance = false;
            if (pending) {
                pending = false;
                conditional = true;
                set(kNextOne, false, 0);
            }
            switch (s->kind) {
                case Step::CallIndirect: set(kCallIndirect, false, 0); continue;
                case Step::Return: set(kReturn, false, 0); continue;
                case Step::Indirect: set(kIndirect, false, 0); continue;
                case Step::Branch:
                case Step::ConditionalBranch:
                case Step::Call: break;
                default: continue;
            }
            const Place space = space_of(s->space, node);
            Place offset = offset_of(s->offset, node);
            if (space.kind != Place::Fixed || offset.kind != Place::Fixed) return false;
            const bool label = t.spaces[static_cast<std::size_t>(space.space)].constant;
            if (!label) cut(offset, space.space);
            const std::uint64_t to = offset.offset;
            if (s->kind == Step::Call) {
                if (label) return false;   // (a call to a constant: the runtime cuts it to the constant's size)
                set(kCall, true, to, offset.made);
            } else if (s->kind == Step::Branch) {
                if (!label) set(kJump, true, to, offset.made);
            } else if (label) {
                conditional = true;
            } else {
                set(kBranch, true, to, offset.made);
                chance = offset.made.expression != &t.start && offset.made.expression != &t.next;
                if (to == address || to == address + nodes[0].length) pending = true;
            }
        }
        return true;
    }
    std::uint8_t result() const {
        if (conditional && (way == kReturn || way == kIndirect)) return kNextOne;
        if (conditional && way == kJump) return kBranch;
        return way;
    }
};

// ---- shapes ---------------------------------------------------------------------------------------------------------------------
struct Number {   // how a number of an instruction is made
    std::uint8_t byte = 0;                   // the bytes it is in, from here: loaded, moved `up` and then `down`
    std::uint8_t up = 0, down = 0;
    bool big = false, negative = false;
    bool plus_next = false;                  // the next instruction's address added
    bool simple = false;                     // it is all of the above; otherwise `steps`
    std::uint32_t first = 0, count = 0;
    std::uint64_t highest = ~std::uint64_t{0};   // cut to a space this large
};
struct Hole {
    Number number;
    std::uint32_t before = 0;   // the text between the number before it and it
};
struct Shape {
    enum Kind : std::uint8_t { Read, NoInstruction, Unknown, Changing };   // Changing: read again each time
    Kind kind = Changing;
    std::uint8_t length = 0;
    std::uint8_t way = 0;
    bool has_target = false, target_fixed = false;
    std::uint8_t mnemonic = 0;
    std::uint8_t holes = 0;
    std::uint16_t rest = 0;        // the text after the last number
    std::uint32_t text = 0;
    std::uint32_t first_hole = 0;
    std::uint64_t target = 0;
    Number target_number;
};

}  // namespace

// The shapes, found by the bytes that decided them: from a context's root, a link names the next byte to look at and the row of 256
// links to choose from by it (or a pair of them, by whether it is zero), until one names the shape.
struct Compiled::Shapes {
    static constexpr std::size_t kMaxRows = 1u << 14, kMaxShapes = 1u << 17, kMaxRoots = 64;
    using Link = std::int32_t;   // 0: none; > 0: a row or, kPair, a pair << 5 | kPair | byte; < 0: ~ the shape
    static constexpr Link kPair = 16;
    struct Root {
        std::uint32_t context[kContextWords];
        Link link;
    };
    std::vector<Root> roots;
    std::vector<std::array<Link, 256>> rows;
    std::vector<std::array<Link, 2>> pairs;
    std::vector<Shape> shapes;
    std::vector<Hole> holes;
    std::vector<Value> steps;
    std::vector<char> chars;
    std::uint32_t generation = 0;

    Shapes() { clear(); }
    void clear() {
        roots.clear();
        rows.assign(1, {});   // (row 0 is none)
        pairs.assign(1, {});
        shapes.assign(1, {});
        holes.clear();
        steps.clear();
        chars.assign(32, 0);  // (text is copied 32 bytes at a time)
        ++generation;
    }
    Root* root_of(const std::uint32_t* context, std::size_t words) {
        for (Root& r : roots) if (std::equal(context, context + words, r.context)) return &r;
        return nullptr;
    }
    Link& step(Link link, const std::uint8_t* code) {
        const std::size_t at = static_cast<std::size_t>(link >> 5);
        const std::uint8_t byte = code[link & 15];
        return (link & kPair) != 0 ? pairs[at][byte == 0 ? 1 : 0] : rows[at][byte];
    }
};

namespace {

template <class T, class S>
std::int64_t number(const T& t, const S& s, const Number& n, const std::uint8_t* code, std::uint64_t address, std::uint32_t length) {
    std::int64_t v;
    if (n.simple) {
        std::uint64_t raw = load64(code + n.byte);
        if (n.big) raw = swap64(raw);
        raw <<= n.up;
        v = n.negative ? static_cast<std::int64_t>(raw) >> n.down : static_cast<std::int64_t>(raw >> n.down);
        if (n.plus_next) v += static_cast<std::int64_t>(address + length);
    } else {
        Reading<T> r(t, code, address);   // (its steps count from the instruction's start, and have the context's part in them)
        r.nodes[0].offset = 0;
        r.nodes[0].length = length;
        v = r.evaluate(s.steps.data() + n.first, n.count, r.nodes[0], 0);
    }
    if (static_cast<std::uint64_t>(v) > n.highest) {
        const std::int64_t size = static_cast<std::int64_t>(n.highest + 1), rest = v % size;
        v = rest < 0 ? rest + size : rest;
    }
    return v;
}

// A number as a reading made it, for its shape.
template <class T, class S>
Number number_of(const T& t, S& s, const Reading<T>& r, const typename Reading<T>::Made& m) {
    Number n;
    n.first = static_cast<std::uint32_t>(s.steps.size());
    n.count = m.expression->count;
    const Value* v = &t.values[m.expression->first];
    const Node nowhere{};
    for (std::uint32_t i = 0; i < n.count; ++i) {
        Value w = v[i];
        if (w.kind == Value::Token) {
            w.first = static_cast<std::uint8_t>(w.first + r.start_of(w, m.parent != nullptr ? *m.parent : nowhere, m.self));
            w.from = From::Self;
        } else if (w.kind == Value::Context) {
            const std::uint64_t raw = r.context_at(w.first / 32) << (w.first % 32);
            w.constant = w.negative ? static_cast<std::int64_t>(raw) >> (64 - w.bits) : static_cast<std::int64_t>(raw >> (64 - w.bits));
            w.kind = Value::Constant;
        }
        s.steps.push_back(w);
    }
    if (m.space >= 0) n.highest = t.spaces[static_cast<std::size_t>(m.space)].highest;
    const Value* const w = s.steps.data() + n.first;
    const Value* token = nullptr;
    const bool whole = t.spaces[static_cast<std::size_t>(t.code_space)].highest == ~std::uint64_t{0};   // (the next address needs no cutting)
    if (n.count == 1 && w[0].kind == Value::Token) token = &w[0];
    else if (whole && n.count == 3 && w[2].kind == Value::Plus && w[0].kind == Value::Next && w[1].kind == Value::Token) token = &w[1], n.plus_next = true;
    else if (whole && n.count == 3 && w[2].kind == Value::Plus && w[1].kind == Value::Next && w[0].kind == Value::Token) token = &w[0], n.plus_next = true;
    if (token != nullptr) {
        n.simple = true;
        n.byte = token->first;
        n.big = token->big;
        n.negative = token->negative;
        n.up = static_cast<std::uint8_t>(token->big ? 8 * token->bytes - token->shift - token->bits : 64 - token->shift - token->bits);
        n.down = static_cast<std::uint8_t>(64 - token->bits);
        s.steps.resize(n.first);
        n.first = n.count = 0;
    }
    return n;
}

}  // namespace

// The tables in use by this process, by the description's data (one array for all translators of a file) and the size of the context.
struct Compiled::Known {
    struct One {
        std::weak_ptr<const Tables> tables;
        std::weak_ptr<const void> named;   // the data `name` is of
        std::string name;                  // the block's
    };
    std::mutex lock;
    std::map<std::pair<const void*, std::size_t>, One> all;
    static Known& known() {
        static Known k;
        return k;
    }
    One& of(const std::shared_ptr<const std::vector<std::uint8_t>>& data, std::size_t context_words) {
        One& one = all[{data.get(), context_words}];
        if (one.named.lock() != data) {   // (or another description is where that one was)
            // The description's bytes, eight at a time, by two sums that do not go wrong together.
            std::uint64_t a = 0x9E3779B97F4A7C15 ^ data->size(), b = 0xC2B2AE3D27D4EB4F;
            std::size_t i = 0;
            for (; i + 8 <= data->size(); i += 8) {
                const std::uint64_t w = load64(data->data() + i);
                a = (a ^ w) * 0x100000001B3, a ^= a >> 29;
                b = (b + w) * 0x9FB21C651E98DF25, b ^= b >> 32;
            }
            for (; i < data->size(); ++i) a = (a ^ (*data)[i]) * 0x100000001B3, b = (b + (*data)[i]) * 0x9FB21C651E98DF25;
            char text[80];
            std::snprintf(text, sizeof(text), "instructions-%016llx%016llx-%u", static_cast<unsigned long long>(a), static_cast<unsigned long long>(b),
                          static_cast<unsigned>(context_words));
            one = One{{}, data, text};
        }
        return one;
    }
    // The tables that lie in a block; null: it is not one of these.
    static std::shared_ptr<const Tables> read(std::shared_ptr<const SharedBlock> block, std::size_t context_words) {
        if (block == nullptr || block->size() < sizeof(Tables::Head)) return nullptr;
        Tables::Head head;
        std::memcpy(static_cast<void*>(&head), block->data(), sizeof(head));
        auto t = std::make_shared<Tables>();
        std::size_t at = up_to_16(sizeof(head));
        bool whole = true;
        Tables::each_list(*t, [&](auto& list, int i) {
            using E = std::remove_const_t<std::remove_pointer_t<decltype(list.first)>>;
            const std::size_t count = static_cast<std::size_t>(head.counts[i]);
            if (!whole || at > block->size() || count > (block->size() - at) / sizeof(E)) {
                whole = false;
                return;
            }
            list.first = reinterpret_cast<const E*>(block->data() + at);
            list.count = count;
            at = up_to_16(at + count * sizeof(E));
        });
        if (!whole) return nullptr;
        t->usable = head.usable != 0;
        t->root = head.root;
        t->context_words = context_words;
        t->code_space = head.code_space, t->constant_space = head.constant_space;
        t->start = head.start, t->next = head.next;
        t->block = std::move(block);
        return t;
    }
    static std::vector<std::uint8_t> write(const Lists& from) {
        Tables::Head head;
        head.root = from.root;
        head.usable = from.usable ? 1 : 0;
        head.code_space = from.code_space, head.constant_space = from.constant_space;
        head.start = from.start, head.next = from.next;
        std::size_t size = up_to_16(sizeof(head));
        Tables::each_list(from, [&](const auto& list, int i) {
            using E = typename std::remove_reference_t<decltype(list)>::value_type;
            static_assert(std::is_trivially_copyable_v<E>);
            head.counts[i] = list.size();
            size = up_to_16(size + list.size() * sizeof(E));
        });
        std::vector<std::uint8_t> out(size);
        std::memcpy(out.data(), static_cast<const void*>(&head), sizeof(head));
        std::size_t at = up_to_16(sizeof(head));
        Tables::each_list(from, [&](const auto& list, int) {
            const std::size_t bytes = list.size() * sizeof(list[0]);
            if (bytes != 0) std::memcpy(out.data() + at, static_cast<const void*>(list.data()), bytes);
            at = up_to_16(at + bytes);
        });
        return out;
    }
};

Compiled::Compiled(const ghidra::Sleigh& description, std::size_t context_words) : s_(std::make_unique<Shapes>()) {
    auto make = [&] {
        Lists lists;
        struct AllAtOnce {   // (the whole description is looked at)
            const ghidra::Sleigh& of;
            explicit AllAtOnce(const ghidra::Sleigh& d) : of(d) { of.decodeAllAtOnce(true); }
            ~AllAtOnce() { of.decodeAllAtOnce(false); }
        } whole(description);
        if (context_words <= kContextWords) Maker(description, lists).make();
        return Known::write(lists);
    };
    const auto data = std::static_pointer_cast<const std::vector<std::uint8_t>>(description.getSharedData());   // (slaformat.hh: `unpacked`)
    if (data == nullptr) {
        t_ = Known::read(SharedBlock::own(make()), context_words);
        return;
    }
    Known& known = Known::known();
    std::lock_guard hold(known.lock);   // (held while they are made: the others want the same)
    Known::One& one = known.of(data, context_words);
    t_ = one.tables.lock();
    if (t_ != nullptr) return;
    std::shared_ptr<const Tables> t = Known::read(SharedBlock::find_or_make(one.name, make), context_words);
    if (t == nullptr) t = Known::read(SharedBlock::own(make()), context_words);
    std::const_pointer_cast<Tables>(t)->made_from = data;
    one.tables = t_ = t;
}

bool Compiled::made(const ghidra::Sleigh& description, std::size_t context_words) {
    const auto data = std::static_pointer_cast<const std::vector<std::uint8_t>>(description.getSharedData());
    if (data == nullptr) return false;
    Known& known = Known::known();
    std::unique_lock hold(known.lock, std::try_to_lock);
    if (!hold.owns_lock()) return false;   // (being made: nobody waits for that who can read without)
    const Known::One& one = known.of(data, context_words);
    return !one.tables.expired() || SharedBlock::find(one.name) != nullptr;
}

Compiled::~Compiled() = default;

bool Compiled::usable() const { return t_->usable; }

void Compiled::forget_shapes() { s_->clear(); }

std::uint32_t Compiled::generation() const { return s_->generation; }

Compiled::Answer Compiled::read(const std::uint8_t* code, const std::uint32_t* context, std::uint64_t address, Part part, Result& out) {
    out.shape = 0;
    Shapes& s = *s_;
    Shapes::Root* const known = s.root_of(context, t_->context_words);
    if (known != nullptr) {
        Shapes::Link link = known->link;
        while (link > 0) link = s.step(link, code);
        if (link < 0) {
            const Shape& shape = s.shapes[static_cast<std::size_t>(~link)];
            switch (shape.kind) {
                case Shape::NoInstruction: return Answer::NoInstruction;
                case Shape::Unknown: return Answer::Unknown;
                case Shape::Changing: return parse(code, context, address, part, out, false);
                default: break;
            }
            out.length = shape.length;
            out.shape = static_cast<std::uint32_t>(~link);
            if (part == Part::Length) return Answer::Read;
            const char* from = s.chars.data() + shape.text;
            char* to = out.text;
            auto copy = [&](std::uint32_t size) {
                std::memcpy(to, from, 32);
                if (size > 32) std::memcpy(to + 32, from + 32, size - 32);
                to += size;
                from += size;
            };
            const Hole* h = s.holes.data() + shape.first_hole;
            for (const Hole* const end = h + shape.holes; h != end; ++h) {
                copy(h->before);
                to = write_number(to, number(*t_, s, h->number, code, address, shape.length));
            }
            copy(shape.rest);
            out.mnemonic = shape.mnemonic;
            out.operands = static_cast<std::uint32_t>(to - out.text) - shape.mnemonic;
            out.flow = shape.way;
            out.has_target = shape.has_target;
            if (shape.has_target) out.target = shape.target_fixed ? shape.target : static_cast<std::uint64_t>(number(*t_, s, shape.target_number, code, address, shape.length));
            return Answer::Read;
        }
    }
    return parse(code, context, address, part, out, true);
}

Compiled::Answer Compiled::parse(const std::uint8_t* bytes, const std::uint32_t* context, std::uint64_t address, Part part, Result& out, bool keep) {
    std::uint8_t code[kBuffer] = {};   // (as the runtime loads them: zeros after them)
    std::memcpy(code, bytes, kBytes);
    // (a shape is all of an instruction, so all of it is read)
    Reading<Tables> r(*t_, code, address);
    const Answer answer = parse(r, context, keep ? Part::All : part, out);
    if (!keep) return answer;

    Shapes& s = *s_;
    if (s.rows.size() + kBytes > Shapes::kMaxRows || s.pairs.size() > (1u << 20) || s.shapes.size() >= Shapes::kMaxShapes || s.steps.size() > (1u << 20) || s.chars.size() > (1u << 24)) s.clear();   // (a bound on memory: start again)
    Shapes::Root* root = s.root_of(context, t_->context_words);
    if (root == nullptr) {
        if (s.roots.size() >= Shapes::kMaxRoots) s.clear();
        s.roots.push_back(Shapes::Root{});
        root = &s.roots.back();
        std::copy(context, context + t_->context_words, root->context);
    }
    Shape shape;
    if (!r.fixed) shape.kind = Shape::Changing;
    else if (answer == Answer::Unknown) shape.kind = Shape::Unknown;
    else if (answer == Answer::NoInstruction) shape.kind = Shape::NoInstruction;
    else if (r.gap_count != 0 && r.gaps[0].from < out.mnemonic) shape.kind = Shape::Changing;
    else {
        const std::uint32_t size = out.mnemonic + out.operands;
        if (out.mnemonic > 255 || size + 20 * r.gap_count + 64 > kText) {
            shape.kind = Shape::Changing;
        } else {
            shape.kind = Shape::Read;
            shape.length = static_cast<std::uint8_t>(out.length);
            shape.way = out.flow;
            shape.mnemonic = static_cast<std::uint8_t>(out.mnemonic);
            shape.holes = static_cast<std::uint8_t>(r.gap_count);
            shape.first_hole = static_cast<std::uint32_t>(s.holes.size());
            s.chars.resize(s.chars.size() - 32);
            shape.text = static_cast<std::uint32_t>(s.chars.size());
            std::uint32_t at = 0;
            for (std::uint32_t i = 0; i < r.gap_count; ++i) {
                const auto& g = r.gaps[i];
                Hole h;
                h.before = g.from - at;
                h.number = number_of(*t_, s, r, g.number);
                s.holes.push_back(h);
                s.chars.insert(s.chars.end(), out.text + at, out.text + g.from);
                at = g.to;
            }
            shape.rest = static_cast<std::uint16_t>(size - at);
            s.chars.insert(s.chars.end(), out.text + at, out.text + size);
            s.chars.resize(s.chars.size() + 32);
            shape.has_target = out.has_target;
            if (out.has_target) {
                shape.target_fixed = r.target_made.expression == nullptr;
                shape.target = out.target;
                if (!shape.target_fixed) shape.target_number = number_of(*t_, s, r, r.target_made);
            }
        }
    }
    const auto id = static_cast<Shapes::Link>(s.shapes.size());
    s.shapes.push_back(shape);
    Shapes::Link* link = &root->link;
    // (links stay where they are while this shape's are made)
    if (s.rows.size() + r.decided_count > s.rows.capacity()) s.rows.reserve(std::max<std::size_t>(s.rows.capacity() * 2, 64));
    if (s.pairs.size() + r.decided_count > s.pairs.capacity()) s.pairs.reserve(std::max<std::size_t>(s.pairs.capacity() * 2, 64));
    for (std::uint32_t i = 0; i < r.decided_count; ++i) {
        const std::uint8_t byte = r.decided_by[i];
        if (*link < 0) return answer;   // (cannot be: the bytes before decide whether another is looked at)
        if (*link == 0) {
            const bool pair = (byte & Reading<Tables>::kZero) != 0;
            *link = static_cast<Shapes::Link>((pair ? s.pairs.size() : s.rows.size()) << 5 | byte);
            if (pair) s.pairs.emplace_back();
            else s.rows.emplace_back();
        }
        link = &s.step(*link, code);
    }
    if (*link == 0) *link = ~id;
    return answer;
}

template <class R>
Compiled::Answer Compiled::parse(R& r, const std::uint32_t* context, Part part, Result& out) const {
    for (std::size_t w = 0; w <= kContextWords; ++w) r.context[w] = w < t_->context_words ? context[w] : 0;
    Node& root = r.nodes[0];
    root.offset = root.length = 0;
    if (!r.parse(t_->root, root, 0)) return r.unknown ? Answer::Unknown : Answer::NoInstruction;
    if (root.length > kBytes || root.length == 0) return Answer::Unknown;
    out.length = root.length;
    if (part == Part::Length) return Answer::Read;

    const Node* node = &root;   // (a constructor that prints only another: the text is that one's)
    const Constructor* c = &t_->constructors[static_cast<std::size_t>(node->constructor)];
    while (c->only >= 0) {
        node = &r.nodes[node->children + static_cast<std::uint32_t>(c->only)];
        c = &t_->constructors[static_cast<std::size_t>(node->constructor)];
    }
    r.out = r.text = out.text;
    r.limit = out.text + kText - 32;
    r.print(*c, *node, 0, c->space_at < 0 ? c->piece_count : c->space_at);
    out.mnemonic = static_cast<std::uint32_t>(r.out - out.text);
    if (c->space_at >= 0) r.print(*c, *node, c->space_at + 1, c->piece_count);
    out.operands = static_cast<std::uint32_t>(r.out - out.text) - out.mnemonic;
    if (r.unknown) return Answer::Unknown;
    if (part == Part::Text) return Answer::Read;

    out.flow = 0;
    out.has_target = false;
    if (r.leaves) {
        if (!r.walk(root) || r.unknown) return Answer::Unknown;
        out.flow = r.result();
        out.has_target = r.has_target;
        out.target = r.target;
    }
    return Answer::Read;
}

}  // namespace cb::decompile::sleigh
