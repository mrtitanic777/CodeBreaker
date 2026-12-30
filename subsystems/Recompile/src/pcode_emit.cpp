// cb-unity: alone (file-local helpers named for what they do here)
// recompile/pcode_emit.cpp -- see pcode_emit.hpp.
#include "recompile/pcode_emit.hpp"
#include "recompile/pcode_emit_vmx.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <format>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>

namespace cb::recompile::pcode_emit {

namespace {

namespace sl = decompile::sleigh;
using Op = sl::Op;
using Kind = Translator::Cell::Kind;

constexpr std::uint32_t kEieio = 0x7C0006AC;
constexpr std::uint32_t kDb16cyc = 0x7FFFFB78;   // or r31,r31,r31: the recompiler's PPC_SPIN_HINT()

// An instruction the writer declines, with the reason.
struct Decline {
    std::string why;
};

bool supported_size(unsigned s) { return s == 1 || s == 2 || s == 4 || s == 8 || s == 16; }

std::string utype(unsigned s) {
    switch (s) {
        case 1: return "uint8_t";
        case 2: return "uint16_t";
        case 4: return "uint32_t";
        case 8: return "uint64_t";
        case 16: return "__uint128_t";
    }
    throw Decline{std::format("a value of {} bytes", s)};
}

std::string stype(unsigned s) {
    switch (s) {
        case 1: return "int8_t";
        case 2: return "int16_t";
        case 4: return "int32_t";
        case 8: return "int64_t";
        case 16: return "__int128_t";
    }
    throw Decline{std::format("a value of {} bytes", s)};
}

// The type an operation of this size computes in (no promotion to int, no overflow of a narrow type).
std::string wtype(unsigned s) { return s <= 8 ? "uint64_t" : "__uint128_t"; }
std::string swtype(unsigned s) { return s <= 8 ? "int64_t" : "__int128_t"; }

std::string ftype(unsigned s) {
    if (s == 4) return "float";
    if (s == 8) return "double";
    throw Decline{std::format("a float of {} bytes", s)};
}

std::string constant(std::uint64_t value, unsigned size) {
    if (size == 16) return std::format("((__uint128_t)UINT64_C(0x{:X}))", value);
    if (size == 8 && value < 0x80000000u) return std::format("{}ull", value);
    if (size == 4 && value < 0x80000000u) return std::format("{}u", value);
    if (size == 8) return std::format("UINT64_C(0x{:X})", value);
    return std::format("{}(0x{:X}u)", utype(size), value);
}

std::string all_ones(unsigned size) { return size >= 8 ? std::string("~UINT64_C(0)") : std::format("UINT64_C(0x{:X})", (std::uint64_t{1} << (8 * size)) - 1); }

// One instruction being written.
class Writer {
public:
    Writer(const sl::Reader& reader, const std::function<const Translator::Cell*(std::uint64_t)>& cell_at, const Names& names, std::uint32_t address)
        : reader_(reader), cell_at_(cell_at), names_(names), address_(address) {}

    Statements write(const sl::Lifted& lifted, std::uint32_t next_word) {
        const std::vector<sl::PcodeOp>& ops = lifted.ops;
        check_ops(ops, next_word);
        const std::vector<bool> live = liveness(ops);
        std::set<std::size_t> labels;
        guarded_.clear();
        for (std::size_t i = 0; i + 1 < ops.size(); ++i) {
            const sl::PcodeOp& b = ops[i];
            const Op next = ops[i + 1].op;
            const bool over = (b.inputs.size() == 2 && b.inputs[0].kind == sl::Space::Constant && b.inputs[0].offset == 2) ||
                              (b.inputs.size() == 2 && to_next(b.inputs[0]) && i + 2 == ops.size());   // (over the next operation, or to the next instruction past the last)
            if (b.op == Op::CBranch && over && live[i] && live[i + 1] &&
                (next == Op::Return || next == Op::BranchInd || (next == Op::Branch && ops[i + 1].inputs[0].kind != sl::Space::Constant))) {
                guarded_.insert(i);
            }
        }
        for (std::size_t i = 0; i < ops.size(); ++i) {
            if (guarded_.count(i)) {
                ++i;   // (the way out it guards, written with it)
                continue;
            }
            if ((ops[i].op == Op::Branch || ops[i].op == Op::CBranch) && to_next(ops[i].inputs[0])) {
                labels.insert(ops.size());
                continue;
            }
            if ((ops[i].op == Op::Branch || ops[i].op == Op::CBranch) && ops[i].inputs[0].kind == sl::Space::Constant) {
                const std::int64_t to = static_cast<std::int64_t>(i) + static_cast<std::int64_t>(ops[i].inputs[0].offset);
                if (to < 0 || to > static_cast<std::int64_t>(ops.size())) throw Decline{"a branch inside the instruction out of its operations"};
                labels.insert(static_cast<std::size_t>(to));
            }
        }
        fold_ = true;
        branched_ = !labels.empty();
        multi_def_.clear();
        if (branched_) {
            // a temporary written more than once whose writes and reads are not all between the same two labels: each way through
            // the instruction may see another of its values, so it is a variable (one whose uses all lie in one stretch is not)
            std::vector<unsigned> stretch(ops.size() + 1, 0);
            for (std::size_t i = 1; i <= ops.size(); ++i) stretch[i] = stretch[i - 1] + (labels.count(i) ? 1 : 0);
            std::map<std::uint64_t, std::pair<unsigned, std::set<unsigned>>> seen;   // offset -> (writes, the stretches it is used in)
            for (std::size_t i = 0; i < ops.size(); ++i) {
                if (!live[i] || !ops[i].output || ops[i].output->kind != sl::Space::Unique) continue;
                auto& [writes, in] = seen[ops[i].output->offset];
                ++writes;
                in.insert(stretch[i]);
            }
            for (std::size_t i = 0; i < ops.size(); ++i) {
                if (!live[i]) continue;
                for (const sl::Varnode& v : ops[i].inputs) {
                    if (v.kind != sl::Space::Unique) continue;
                    for (auto& [offset, s] : seen) {
                        if (offset <= v.offset + v.size && v.offset < offset + 16) s.second.insert(stretch[i]);   // (a read of it or of a part)
                    }
                }
            }
            for (const auto& [offset, s] : seen) {
                if (s.first > 1 && s.second.size() > 1) multi_def_.insert(offset);
            }
        }
        ops_count_ = ops.size();
        if (fold_) inlined_ops_ = inlinable(ops, live);
        if (fold_) inlined_dropped_ops_ = inlinable_dropped(ops, live);
        ops_ = &ops;
        live_ = &live;
        std::string body;
        for (std::size_t i = 0; i < ops.size(); ++i) {
            if (labels.count(i)) {
                if (const std::string rest = flush_bits(); !rest.empty()) {
                    for (std::size_t at = 0; at < rest.size();) {
                        const std::size_t end = std::min(rest.find('\n', at), rest.size());
                        body += "\t\t" + rest.substr(at, end - at) + "\n";
                        at = end + 1;
                    }
                }
                cleared_.reset();
                body += std::format("\t\tpcode_{:X}_{}:;\n", address_, i);
            }
            if (!live[i]) continue;
            current_ = i;
            std::string s = statement(ops[i], i);
            if (guarded_.count(i)) {
                // the condition is the branch's over the way out: the way out is taken when it is false
                std::string pre, c = s;   // (statement_of wrote the condition alone, after any bits written before it)
                if (const std::size_t nl = s.rfind('\n'); nl != std::string::npos) {
                    pre = s.substr(0, nl + 1);
                    c = s.substr(nl + 1);
                }
                current_ = ++i;
                const std::string way = statement(ops[i], i);
                const std::string n = negated(c);
                s = pre + (way.find('\n') == std::string::npos ? std::format("if ({}) {}", n, way) : std::format("if ({}) {{\n{}\n}}", n, way));
            }
            for (std::size_t at = 0; at < s.size();) {
                const std::size_t end = std::min(s.find('\n', at), s.size());
                body += "\t\t" + s.substr(at, end - at) + "\n";
                at = end + 1;
            }
        }
        if (labels.count(ops.size())) body += std::format("\t\tpcode_{:X}_{}:;\n", address_, ops.size());
        if (const std::string rest = flush_bits(); !rest.empty()) {
            for (std::size_t at = 0; at < rest.size();) {
                const std::size_t end = std::min(rest.find('\n', at), rest.size());
                body += "\t\t" + rest.substr(at, end - at) + "\n";
                at = end + 1;
            }
        }

        Statements out;
        out.fpu = fpu_;
        out.vmx = vmx_;
        std::string decls;
        for (const auto& [offset, size] : uniques_) decls += std::format("\t\t{} t_{:x};\n", utype(size), offset);
        for (const auto& [offset, size] : dropped_) decls += std::format("\t\t{} d_{:x};\n", utype(size), offset);
        if (decls.empty() && labels.empty()) {
            // (no block needed: the statements one level in)
            for (std::size_t at = 0; at < body.size();) {
                const std::size_t end = body.find('\n', at);
                out.text += body.substr(at + 1, end - at);   // (drop one of the two tabs)
                at = end + 1;
            }
        } else {
            out.text = "\t{\n" + decls + body + "\t}\n";
        }
        return out;
    }

private:
    // ---- what is declined, before anything is written
    void check_ops(const std::vector<sl::PcodeOp>& ops, std::uint32_t next_word) {
        bool vector = false, floating = false, store = false;
        std::set<std::uint64_t> products;   // the temporaries a FLOAT_MULT wrote
        for (const sl::PcodeOp& op : ops) {
            switch (op.op) {
                case Op::Branch:
                case Op::CBranch:
                    if (op.inputs[0].kind != sl::Space::Constant && !to_next(op.inputs[0])) {
                        if (!names_.jump) throw Decline{"a branch"};
                        flow_ = true;
                    }
                    break;
                case Op::BranchInd:
                    if (!names_.jump_indirect) throw Decline{"an indirect branch"};
                    flow_ = true;
                    break;
                case Op::Call:
                    if (!names_.call) throw Decline{"a call"};
                    flow_ = true;
                    break;
                case Op::CallInd:
                    if (!names_.call_indirect) throw Decline{"an indirect call"};
                    flow_ = true;
                    break;
                case Op::Return:
                    if (!names_.jump) throw Decline{"a return"};
                    flow_ = true;
                    break;
                case Op::CallOther:
                    if (!served(reader_.user_op_name(op.inputs[0].offset))) throw Decline{"the user operation " + reader_.user_op_name(op.inputs[0].offset)};
                    if (reader_.user_op_name(op.inputs[0].offset).starts_with("fused")) floating = true;
                    break;
                case Op::Store: store = true; break;
                default: break;
            }
            const unsigned code = static_cast<unsigned>(op.op);
            if (code >= static_cast<unsigned>(Op::FloatEqual) && code <= static_cast<unsigned>(Op::FloatRound)) floating = true;
            if (op.op == Op::FloatMult && op.output && op.output->kind == sl::Space::Unique) products.insert(op.output->offset);
            if ((op.op == Op::FloatAdd || op.op == Op::FloatSub) && std::any_of(op.inputs.begin(), op.inputs.end(), [&](const sl::Varnode& v) {
                    return v.kind == sl::Space::Unique && products.count(v.offset);
                })) {
                throw Decline{"a fused multiply-add"};
            }
            auto is_vector = [&](const sl::Varnode& v) {
                if (v.kind != sl::Space::Register) return false;
                const Translator::Cell* c = cell_at_(v.offset);
                return c != nullptr && c->kind == Kind::Vector;
            };
            if (op.output && is_vector(*op.output)) vector = true;
            for (const sl::Varnode& v : op.inputs) vector = vector || is_vector(v);
        }
        if (vector && floating) throw Decline{"floating point on a vector register"};
        mmio_ = store && next_word == kEieio;   // (a store an eieio follows is to memory-mapped I/O: PPC_MM_STORE_*)
        fpu_ = floating;
    }

    // A register varnode's place: the cell holding it, or nullptr.
    const Translator::Cell* holder(const sl::Varnode& v) const {
        const Translator::Cell* c = cell_at_(v.offset);
        if (c == nullptr || v.offset + v.size > c->offset + c->size) return nullptr;
        return c;
    }

    // Whether writing `v` changes something the context keeps (a dropped register's write does not).
    bool kept(const sl::Varnode& v) const {
        if (v.kind != sl::Space::Register) return true;
        const Translator::Cell* c = holder(v);
        if (c == nullptr) {
            const std::string name = reader_.register_name(v.offset, v.size);
            throw Decline{"the register " + (name.empty() ? std::format("at {:#x}", v.offset) : name)};
        }
        if (c->kind == Kind::Lr && names_.lr().empty()) return false;
        return c->kind != Kind::Dropped;
    }

    // The operations whose results are used: what writes a kept register or memory, the branches inside the instruction, and what
    // computes their inputs.
    std::vector<bool> liveness(const std::vector<sl::PcodeOp>& ops) const {
        std::vector<bool> live(ops.size(), false);
        std::vector<std::pair<std::uint64_t, std::uint64_t>> needed;   // [begin, end) of the temporaries read
        std::vector<std::pair<std::uint64_t, std::uint64_t>> needed_dropped;   // ... and of the dropped registers read
        const auto overlaps = [&](const sl::Varnode& v) {
            return std::any_of(needed.begin(), needed.end(), [&](const auto& r) { return v.offset < r.second && r.first < v.offset + v.size; });
        };
        const auto dropped_read = [&](const sl::Varnode& v) {
            return std::any_of(needed_dropped.begin(), needed_dropped.end(), [&](const auto& r) { return v.offset < r.second && r.first < v.offset + v.size; });
        };
        const auto is_dropped = [&](const sl::Varnode& v) {
            if (v.kind != sl::Space::Register) return false;
            const Translator::Cell* c = holder(v);
            return c != nullptr && c->kind == Kind::Dropped;
        };
        for (bool changed = true; changed;) {
            changed = false;
            for (std::size_t k = ops.size(); k-- > 0;) {
                if (live[k]) continue;
                const sl::PcodeOp& op = ops[k];
                bool l = false;
                if (op.op == Op::Store || op.op == Op::Branch || op.op == Op::CBranch || op.op == Op::BranchInd || op.op == Op::Call ||
                    op.op == Op::CallInd || op.op == Op::Return || (op.op == Op::CallOther && (!op.output || effects(op)))) {
                    l = true;
                } else if (op.output) {
                    l = op.output->kind == sl::Space::Unique ? overlaps(*op.output) : is_dropped(*op.output) ? dropped_read(*op.output) : kept(*op.output);
                }
                if (!l) continue;
                live[k] = true;
                changed = true;
                for (const sl::Varnode& v : op.inputs) {
                    if (v.kind == sl::Space::Unique) needed.emplace_back(v.offset, v.offset + v.size);
                    if (is_dropped(v)) needed_dropped.emplace_back(v.offset, v.offset + v.size);
                }
            }
        }
        return live;
    }

    // ---- reading and writing varnodes
    std::string cell_value(const Translator::Cell& c) {
        switch (c.kind) {
            case Kind::Gpr: return names_.r(c.index) + ".u64";
            case Kind::Fpr:
                fpr_names_.insert(names_.f(c.index));
                return names_.f(c.index) + ".u64";
            case Kind::Ctr: return names_.ctr() + ".u64";
            case Kind::Lr: return names_.lr();
            case Kind::Vector: return "__builtin_bit_cast(__uint128_t, " + names_.v(c.index) + ")";
            case Kind::Cr: {
                const std::string n = names_.cr(c.index);
                return std::format("uint8_t(({0}.lt << 3) | ({0}.gt << 2) | ({0}.eq << 1) | {0}.so)", n);
            }
            case Kind::XerBit: return names_.xer() + "." + c.member;
            // (a context without MSR reads the value it starts with, as ctx.msr does: the title's code only puts it back)
            case Kind::Msr: return names_.msr && !names_.msr().empty() ? "uint64_t(" + names_.msr() + ")" : std::string("UINT64_C(0x200A000)");
            case Kind::TimeBase: return c.index == 0 ? std::string("uint64_t(PPC_QUERY_TIMEBASE())") : std::string("uint64_t(PPC_QUERY_TIMEBASE() >> 32)");
            case Kind::XerWord: return std::format("uint64_t(({0}.so << 31) | ({0}.ov << 30) | ({0}.ca << 29))", names_.xer());
            case Kind::Dropped: break;
        }
        throw Decline{"a read of " + c.member + ", which the context keeps no value of"};
    }

    std::string read(const sl::Varnode& v) {
        if (!supported_size(v.size)) throw Decline{std::format("a value of {} bytes", v.size)};
        switch (v.kind) {
            case sl::Space::Constant: return constant(v.offset, v.size);
            case sl::Space::Unique: {
                if (const std::optional<std::uint64_t> k = known(v)) return constant(*k, v.size);
                if (const auto x = inlined_.find(v.offset); x != inlined_.end() && x->second.second == v.size) return x->second.first;
                for (const auto& [at, r] : copy_of_) {
                    if (at <= v.offset && v.offset + v.size <= at + r.size) {
                        sl::Varnode part = r;   // (the same part of the register: both spaces are big-endian)
                        part.offset += v.offset - at;
                        part.size = v.size;
                        return read(part);
                    }
                }
                const auto it = containing(uniques_, v);
                if (it == uniques_.end()) throw Decline{"a temporary read before it is written"};
                const unsigned shift = static_cast<unsigned>(8 * ((it->first + it->second) - (v.offset + v.size)));
                if (it->first == v.offset && it->second == v.size) return std::format("t_{:x}", v.offset);
                return std::format("{}(t_{:x} >> {})", utype(v.size), it->first, shift);
            }
            case sl::Space::Register: {
                const Translator::Cell* c = holder(v);
                if (c == nullptr) {
                    const std::string name = reader_.register_name(v.offset, v.size);
                    throw Decline{"the register " + (name.empty() ? std::format("at {:#x}", v.offset) : name)};
                }
                if (c->kind == Kind::Lr && names_.lr().empty()) throw Decline{"a read of LR, which the context does not keep"};
                if (c->kind == Kind::Dropped) {
                    if (const auto x = inlined_dropped_.find(v.offset); x != inlined_dropped_.end()) return x->second;
                    const auto it = dropped_.find(v.offset);
                    if (it == dropped_.end() || it->second != v.size) throw Decline{"a read of " + c->member + ", which the context keeps no value of"};
                    return std::format("d_{:x}", v.offset);
                }
                const std::string full = cell_value(*c);
                const unsigned shift = static_cast<unsigned>(8 * ((c->offset + c->size) - (v.offset + v.size)));
                if (shift == 0 && v.size == c->size) return full;
                if (shift == 0 && c->size == 8 && (c->kind == Kind::Gpr || c->kind == Kind::Fpr || c->kind == Kind::Ctr)) {
                    const std::string place = c->kind == Kind::Gpr ? names_.r(c->index) : c->kind == Kind::Fpr ? names_.f(c->index) : names_.ctr();
                    if (v.size == 4) return place + ".u32";
                    if (v.size == 2) return place + ".u16";
                    if (v.size == 1) return place + ".u8";
                }
                return std::format("{}(({}) >> {})", utype(v.size), full, shift);
            }
            case sl::Space::Memory: break;
        }
        throw Decline{"a varnode in memory used as a value"};
    }

    // The statement that puts `value` (of the varnode's size) in `v`.
    std::string write(const sl::Varnode& v, const std::string& value) {
        if (!supported_size(v.size)) throw Decline{std::format("a value of {} bytes", v.size)};
        if (v.kind == sl::Space::Unique) {
            // (a new value: what was known of an earlier one -- a constant it was folded to -- is forgotten)
            for (auto k = consts_.begin(); k != consts_.end();) {
                k = k->first < v.offset + v.size && v.offset < k->first + k->second.second ? consts_.erase(k) : std::next(k);
            }
        }
        if (v.kind == sl::Space::Unique && inlined_ops_.count(current_) != 0) {
            inlined_[v.offset] = {parenthesized(value) ? value : "(" + value + ")", v.size};
            copy_of_.erase(v.offset);
            if (const sl::PcodeOp& op = (*ops_)[current_]; op.op == Op::Copy && op.inputs[0].kind == sl::Space::Register && op.inputs[0].size == v.size) {
                copy_of_[v.offset] = op.inputs[0];
            }
            return {};
        }
        if (v.kind == sl::Space::Unique) {
            inlined_.erase(v.offset);
            copy_of_.erase(v.offset);
            bits_.erase(v.offset);
            cr_shift_.erase(v.offset);
            for (const auto& [o, size] : uniques_) {
                if (o != v.offset && o < v.offset + v.size && v.offset < o + size) throw Decline{"temporaries that overlap"};
            }
            for (auto k = consts_.begin(); k != consts_.end();) {
                k = k->first < v.offset + v.size && v.offset < k->first + k->second.second ? consts_.erase(k) : std::next(k);
            }
            const auto [it, added] = uniques_.emplace(v.offset, v.size);
            if (!added && it->second != v.size) throw Decline{"a temporary written at two sizes"};
            return std::format("t_{:x} = {};", v.offset, value);
        }
        if (v.kind != sl::Space::Register) throw Decline{"an output that is no register or temporary"};
        if (const Translator::Cell* c = holder(v); c != nullptr && c->kind == Kind::Dropped && inlined_dropped_ops_.count(current_) != 0) {
            inlined_dropped_[v.offset] = parenthesized(value) ? value : "(" + value + ")";
            return {};
        }
        if (const Translator::Cell* c = holder(v); c != nullptr && c->kind == Kind::Dropped) {
            inlined_dropped_.erase(v.offset);
            const auto [it, added] = dropped_.emplace(v.offset, v.size);
            if (!added && it->second != v.size) throw Decline{"a dropped register written at two sizes"};
            return std::format("d_{:x} = {};", v.offset, value);
        }
        if (!kept(v)) return {};
        const Translator::Cell& c = *holder(v);
        const unsigned shift = static_cast<unsigned>(8 * ((c.offset + c.size) - (v.offset + v.size)));
        const bool whole = shift == 0 && v.size == c.size;
        switch (c.kind) {
            case Kind::Gpr:
            case Kind::Fpr:
            case Kind::Ctr:
            case Kind::Lr: {
                const std::string place = cell_value(c);
                if (whole && c.kind == Kind::Fpr) {
                    // (a float value written as its bits: the register's f64 takes the value)
                    if (const auto f = float_of_.find(strip(value)); f != float_of_.end() && f->second.second == 8) {
                        return std::format("{}.f64 = {};", names_.f(c.index), bare(f->second.first));
                    }
                }
                if (whole && c.size == 8) return std::format("{} = {};", place, assigned64(value));
                if (whole) return std::format("{} = {};", place, bare(value));
                return std::format("{0} = ({0} & ~({1} << {2})) | (uint64_t({3}) << {2});", place, all_ones(v.size), shift, value);
            }
            case Kind::Vector: {
                const std::string place = names_.v(c.index);
                if (whole) {
                    // (an operation's result made bits: the register takes the result; another register's vector: that register)
                    if (const std::optional<std::string> x = vmx::bits_of(bare(value))) {
                        if (x->find_first_of("(), ") == std::string::npos) return std::format("{} = {};", place, *x);
                        return std::format("{} = __builtin_bit_cast(PPCVRegister, {});", place, *x);
                    }
                    return std::format("{} = __builtin_bit_cast(PPCVRegister, (__uint128_t)({}));", place, value);
                }
                const std::string ones = v.size >= 16 ? "~(__uint128_t)0" : std::format("(((__uint128_t)1 << {}) - 1)", 8 * v.size);
                return std::format("{0} = __builtin_bit_cast(PPCVRegister, (__builtin_bit_cast(__uint128_t, {0}) & ~({1} << {2})) | ((__uint128_t)({3}) << {2}));",
                                   place, ones, shift, value);
            }
            case Kind::Cr: {
                const std::string n = names_.cr(c.index);
                return std::format("{{ const uint8_t b = {1}; {0}.lt = (b >> 3) & 1; {0}.gt = (b >> 2) & 1; {0}.eq = (b >> 1) & 1; {0}.so = b & 1; }}", n, value);
            }
            case Kind::XerBit: return std::format("{}.{} = {};", names_.xer(), c.member, value);
            case Kind::Msr:
                if (!whole) throw Decline{"a write of part of MSR"};
                if (!names_.msr || names_.msr().empty()) return {};   // (the context keeps no MSR)
                return std::format("{} = uint32_t({});", names_.msr(), value);
            case Kind::TimeBase: throw Decline{"a write of the time base"};
            case Kind::XerWord:
                if (!whole) throw Decline{"a write of part of XER"};
                return std::format("{{ const uint64_t x = {1}; {0}.so = (x >> 31) & 1; {0}.ov = (x >> 30) & 1; {0}.ca = (x >> 29) & 1; }}", names_.xer(), value);
            case Kind::Dropped: break;
        }
        return {};
    }

    // An input as a signed value of its size: a constant as a literal.
    std::string signed_in(const sl::Varnode& v) {
        if (const std::optional<std::uint64_t> k = known(v); k && v.size <= 8) {
            const unsigned bits = 8 * v.size;
            const std::int64_t s = bits >= 64 ? static_cast<std::int64_t>(*k)
                                              : static_cast<std::int64_t>((*k ^ (std::uint64_t{1} << (bits - 1))) - (std::uint64_t{1} << (bits - 1)));
            if (v.size == 8) return s == INT64_MIN ? std::string("INT64_MIN") : std::format("INT64_C({})", s);
            if (v.size == 4 && s != INT32_MIN) return std::to_string(s);
            return std::format("{}({})", stype(v.size), s);
        }
        const std::string r = strip(read(v));
        if (simple(r) && r.size() > 4) {
            for (const auto& [u, s] : {std::pair{".u64", ".s64"}, std::pair{".u32", ".s32"}, std::pair{".u16", ".s16"}, std::pair{".u8", ".s8"}}) {
                if (r.ends_with(u) && ((v.size == 8 && u[2] == '6') || (v.size == 4 && u[2] == '3') || (v.size == 2 && u[2] == '1') || (v.size == 1 && u[2] == '8'))) {
                    return r.substr(0, r.size() - std::strlen(u)) + s;
                }
            }
        }
        return sext(read(v), v.size, v.size);
    }
    // Whether an expression is one parenthesized whole.
    static bool parenthesized(const std::string& e) {
        if (e.size() < 2 || e.front() != '(' || e.back() != ')') return false;
        int depth = 0;
        for (std::size_t i = 0; i < e.size(); ++i) {
            depth += e[i] == '(' ? 1 : e[i] == ')' ? -1 : 0;
            if (depth == 0 && i + 1 < e.size()) return false;
        }
        return true;
    }

    std::string sext(const std::string& value, unsigned from, unsigned to) const {
        if (from == to || (from == 8 && to <= 8)) return std::format("{}({})", stype(from), value);
        return std::format("{}({}({}))", swtype(to), stype(from), value);
    }

    // A float's value from its bits: a floating register's f64, the value an earlier fbits() came from, else a cast of the bits.
    std::string fvalue(const std::string& bits, unsigned size) const {
        const std::string b = strip(bits);
        if (const auto f = float_of_.find(b); f != float_of_.end() && f->second.second == size) return f->second.first;
        if (size == 8 && b.size() > 4 && b.ends_with(".u64") && fpr_names_.count(b.substr(0, b.size() - 4))) return b.substr(0, b.size() - 4) + ".f64";
        return std::format("__builtin_bit_cast({}, {})", ftype(size), cast(utype(size), bits));
    }
    std::string fbits(const std::string& value, unsigned size) const {
        std::string bits = std::format("__builtin_bit_cast({}, {}({}))", utype(size), ftype(size), value);
        float_of_[bits] = {parenthesized(value) ? value : "(" + value + ")", size};
        return bits;
    }
    mutable std::map<std::string, std::pair<std::string, unsigned>> float_of_;   // the bits fbits() wrote -> the float value they are of
    std::set<std::string> fpr_names_;                                             // "ctx.f1" ... as the names give them

    // ---- one operation
    std::string statement(const sl::PcodeOp& op, std::size_t index) {
        if (pending_bits_.empty()) return statement_of(op, index);
        // (the field's own setCrBit AND and OR keep the bits waiting; any other read or write of it writes them first)
        const bool own = op.output && cr_index(*op.output) && (op.op == Op::IntAnd || op.op == Op::IntOr) && op.inputs.size() == 2 && op.inputs[0] == *op.output &&
                         (bits_of_quiet(op.inputs[1]) || known(op.inputs[1]));
        if (own) return statement_of(op, index);
        bool flush = op.op == Op::Call || op.op == Op::CallInd || op.op == Op::BranchInd || op.op == Op::Return || op.op == Op::Branch ||
                     op.op == Op::CBranch || op.op == Op::CallOther;
        for (const sl::Varnode& v : op.inputs) flush = flush || (cr_index(v) && pending_bits_.count(*cr_index(v)));
        if (op.output && cr_index(*op.output) && pending_bits_.count(*cr_index(*op.output))) flush = true;
        if (!flush) return statement_of(op, index);
        std::string first = flush_bits();
        std::string rest = statement_of(op, index);
        return rest.empty() ? first : first + "\n" + rest;
    }
    bool bits_of_quiet(const sl::Varnode& v) const { return v.kind == sl::Space::Unique && bits_.count(v.offset) != 0; }

    std::string statement_of(const sl::PcodeOp& op, std::size_t index) {
        // (a constant first in a commutative operation goes second: r31 + 224, r1 - 16)
        if ((op.op == Op::IntAdd || op.op == Op::IntAnd || op.op == Op::IntOr || op.op == Op::IntXor || op.op == Op::IntMult) && op.inputs.size() == 2 &&
            op.inputs[0].size == op.inputs[1].size && known(op.inputs[0]) && !known(op.inputs[1])) {
            sl::PcodeOp swapped = op;
            std::swap(swapped.inputs[0], swapped.inputs[1]);
            return statement_of(swapped, index);
        }
        const auto in = [&](std::size_t k) { return read(op.inputs.at(k)); };
        const auto isz = [&](std::size_t k) { return op.inputs.at(k).size; };
        const auto label = [&]() {
            return std::format("pcode_{:X}_{}", address_, static_cast<std::int64_t>(index) + static_cast<std::int64_t>(op.inputs[0].offset));
        };
        if (op.op == Op::CBranch && guarded_.count(index)) return condition(in(1));
        if ((op.op == Op::Branch || op.op == Op::CBranch) && to_next(op.inputs[0])) {
            const std::string end = std::format("pcode_{:X}_{}", address_, ops_count_);
            return op.op == Op::Branch ? "goto " + end + ";" : std::format("if ({}) goto {};", in(1), end);
        }
        const bool to_address = (op.op == Op::Branch || op.op == Op::CBranch) && op.inputs[0].kind != sl::Space::Constant;
        if (op.op == Op::Branch && !to_address) return "goto " + label() + ";";
        if (op.op == Op::CBranch && !to_address && guarded_.count(index)) return condition(in(1));
        if (op.op == Op::CBranch && !to_address) return std::format("if ({}) goto {};", in(1), label());
        if (op.op == Op::Branch) return recompiler_text(names_.jump(target(op.inputs[0])));
        if (op.op == Op::CBranch) {
            // (the writer's text asked for once: asking again would warn twice of a branch to no known function)
            const std::string written = names_.jump(target(op.inputs[0]));
            const std::string jump = recompiler_text(written);
            if (!jump.empty() && jump.find('\n') == std::string::npos) return std::format("if ({}) {}", condition(in(1)), jump);   // (one line: no block)
            return std::format("if ({}) {{\n{}}}", condition(in(1)), recompiler_text(written, 1));
        }
        if (op.op == Op::Call) return recompiler_text(names_.call(target(op.inputs[0])));
        if (op.op == Op::CallInd) return recompiler_text(names_.call_indirect(std::format("uint32_t({})", in(0))));
        if (op.op == Op::BranchInd) {
            // a branch through LR is a return (the description's bclr forms other than blr branch through it, as the processor does);
            // in the recompiled program the caller's code follows the call, so the branch is `return`
            if (const sl::Varnode& v = op.inputs.at(0); v.kind == sl::Space::Register) {
                if (const Translator::Cell* c = holder(v); c != nullptr && c->kind == Kind::Lr) return "return;";
            }
            return recompiler_text(names_.jump_indirect(std::format("uint32_t({})", in(0))));
        }
        if (op.op == Op::Return) return "return;";
        if (op.op == Op::Store) {
            if (const std::string space = reader_.space_name(static_cast<unsigned>(op.inputs.at(0).offset)); space != "ram") throw Decline{"a store to the space " + space};
            const std::string address = in(1);
            const sl::Varnode& v = op.inputs.at(2);
            const std::string value = in(2);
            switch (v.size) {
                case 1: case 2: case 4: case 8: return std::format("PPC_{}STORE_U{}({}, {});", mmio_ ? "MM_" : "", 8 * v.size, bare(address), bare(value));
                case 16:
                    if (mmio_) throw Decline{"a 16-byte store to memory-mapped I/O"};
                    return std::format("{{ const __uint128_t q = {1}; PPC_STORE_U64({0}, uint64_t(q >> 64)); PPC_STORE_U64({0} + 8, uint64_t(q)); }}", address, value);
            }
            throw Decline{std::format("a store of {} bytes", v.size)};
        }
        if (op.op == Op::CallOther) {
            const std::string name = reader_.user_op_name(op.inputs[0].offset);
            if (vmx::known(name)) {
                std::vector<vmx::Arg> args;
                for (std::size_t k = 1; k < op.inputs.size(); ++k) args.push_back(vmx::Arg{read(op.inputs[k]), known(op.inputs[k]), op.inputs[k].size});
                const std::string current = op.output && op.output->kind == sl::Space::Register ? read(*op.output) : std::string();
                std::string why;
                const std::optional<vmx::Written> w = vmx::emit(name, args, current, &why);
                if (!w) throw Decline{why};
                vmx_ = vmx_ || w->vmx;
                if (w->statement) return w->text;
                if (!op.output) throw Decline{"the user operation " + name + " with no output"};
                return write(*op.output, w->text);
            }
            const auto arg = [&](std::size_t k) { return in(k + 1); };
            const auto fp = [&](std::size_t k) { return fvalue(arg(k), isz(k + 1)); };
            const auto fused = [&](const char* helper, bool negate) {
                return write(*op.output, fbits(std::format("{}({}, {}, {}{})", helper, fp(0), fp(1), fp(2), negate ? ", true" : ""), op.output->size));
            };
            if (name == "fusedMultiplyAdd") return fused("ppc_fmadd", false);
            if (name == "fusedMultiplySubtract") return fused("ppc_fmsub", false);
            if (name == "fusedNegativeMultiplyAdd") return fused("ppc_fmadd", true);
            if (name == "fusedNegativeMultiplySubtract") return fused("ppc_fmsub", true);
            if (name == "fusedMultiplyAddSingle") return fused("ppc_fmadds", false);
            if (name == "fusedMultiplySubtractSingle") return fused("ppc_fmsubs", false);
            if (name == "fusedNegativeMultiplyAddSingle") return fused("ppc_fmadds", true);
            if (name == "fusedNegativeMultiplySubtractSingle") return fused("ppc_fmsubs", true);
            // the reservation: the value lwarx loaded, and a compare and exchange against it
            const std::string reserved = names_.reserved ? names_.reserved() : std::string();
            if (reserved.empty() && name.find("Reserve") != std::string::npos) throw Decline{"no reservation"};
            if (name == "loadWordAndReserve") {
                return write(*op.output, std::format("({0}.u32 = *(uint32_t*)PPC_HOST({1}), __builtin_bswap32({0}.u32))", reserved, arg(0)));
            }
            if (name == "loadDoublewordAndReserve") {
                return write(*op.output, std::format("({0}.u64 = *(uint64_t*)PPC_HOST({1}), __builtin_bswap64({0}.u64))", reserved, arg(0)));
            }
            if (name == "storeWordConditional" || name == "storeDoublewordConditional") {
                if (names_.reserved == nullptr || names_.reserved().empty()) throw Decline{"no reservation"};
                const bool word = name == "storeWordConditional";
                return write(*op.output, std::format("uint8_t(__sync_bool_compare_and_swap(reinterpret_cast<uint{0}_t*>(PPC_HOST({1})), {2}.{3}, __builtin_bswap{0}({4})))",
                                                     word ? 32 : 64, arg(0), names_.reserved(), word ? "s32" : "s64", word ? "uint32_t(" + arg(1) + ")" : arg(1)));
            }
            if (name == "dataCacheBlockClearToZero") return std::format("memset(PPC_HOST(uint32_t({}) & ~31u), 0, 32);", arg(0));
            if (name == "dataCacheLineClearToZero") return std::format("memset(PPC_HOST(uint32_t({}) & ~127u), 0, 128);", arg(0));   // (dcbz128)
            // the FPSCR as the context keeps it (the host's rounding and flush modes)
            if (name == "moveFromFPSCR") return write(*op.output, "uint64_t(ctx.fpscr.loadFromHost())");
            if (name == "moveToFPSCR") return std::format("ctx.fpscr.storeFromGuest(uint32_t({}));", arg(0));
            return {};   // (an operation that changes nothing a title sees: a cache hint, a barrier, a trap XenonRecomp's titles never take)
        }
        if (!op.output) throw Decline{std::string("an operation with no output: ") + sl::op_name(op.op)};
        if (std::optional<std::string> field = condition_field(op, index)) return *field;
        if (op.output->kind == sl::Space::Unique && op.output->size == 1) {
            switch (op.op) {
                case Op::IntEqual: case Op::IntNotEqual: case Op::IntLess: case Op::IntLessEqual: case Op::IntSLess: case Op::IntSLessEqual:
                case Op::IntCarry: case Op::IntSCarry: case Op::IntSBorrow: case Op::BoolNegate: case Op::BoolAnd: case Op::BoolOr: case Op::BoolXor:
                case Op::FloatEqual: case Op::FloatNotEqual: case Op::FloatLess: case Op::FloatLessEqual: case Op::FloatNan:
                    boolean_.insert(op.output->offset);
                    break;
                case Op::IntAnd:
                    if (known(op.inputs[1]) == std::optional<std::uint64_t>(1) || (is_boolean(op.inputs[0]) && is_boolean(op.inputs[1]))) {
                        boolean_.insert(op.output->offset);
                    } else {
                        boolean_.erase(op.output->offset);
                    }
                    break;
                case Op::IntOr: case Op::IntXor:
                    if (is_boolean(op.inputs[0]) && is_boolean(op.inputs[1])) boolean_.insert(op.output->offset);
                    else boolean_.erase(op.output->offset);
                    break;
                default: boolean_.erase(op.output->offset); break;
            }
        }
        if (op.output->kind == sl::Space::Register && op.output->size == 1) {
            const Translator::Cell* c = holder(*op.output);
            if (c != nullptr && c->kind == Kind::Dropped) {
                switch (op.op) {
                    case Op::FloatEqual: case Op::FloatNotEqual: case Op::FloatLess: case Op::FloatLessEqual: case Op::FloatNan: case Op::IntEqual:
                    case Op::IntLess: case Op::IntSLess: case Op::BoolOr: case Op::BoolAnd: case Op::BoolNegate:
                        boolean_dropped_.insert(op.output->offset);
                        break;
                    default: boolean_dropped_.erase(op.output->offset); break;
                }
            }
        }
        if (fold_ && op.output->kind == sl::Space::Unique) {
            const sl::Varnode& o = *op.output;
            const bool declared = std::any_of(uniques_.begin(), uniques_.end(), [&](const auto& u) { return u.first < o.offset + o.size && o.offset < u.first + u.second; });
            if (const std::optional<std::uint64_t> k = declared || multi_def_.count(o.offset) ? std::nullopt : fold(op)) {
                for (auto c = consts_.begin(); c != consts_.end();) c = c->first < o.offset + o.size && o.offset < c->first + c->second.second ? consts_.erase(c) : std::next(c);
                consts_[o.offset] = {*k, o.size};
                inlined_.erase(o.offset);
                bits_.erase(o.offset);
                cr_shift_.erase(o.offset);
                return {};
            }
        }
        const unsigned os = op.output->size;
        const std::string T = utype(os), W = wtype(os);
        std::string e;
        if (op.output->kind == sl::Space::Unique) {
            shifts_.erase(op.output->offset);
            ands_.erase(op.output->offset);
        }
        if (fold_ && op.output->kind == sl::Space::Register && op.op != Op::Copy && os <= 8) {
            if (const std::optional<std::uint64_t> k = fold(op)) return write(*op.output, assigned_constant(*k, os));
        }
        // (the second operand of a 64-bit operation on a value: a constant as the int literal it fits, converted as C++ converts it)
        const auto in1 = [&]() {
            if (plain(op) && os == 8 && !known(op.inputs.at(0))) {
                if (const std::optional<std::string> s = small(op.inputs.at(1))) return *s;
            }
            return in(1);
        };
        switch (op.op) {
            case Op::Copy:
                if (const std::optional<std::uint64_t> k = known(op.inputs.at(0)); k && op.output->kind == sl::Space::Register && os <= 8) {
                    e = assigned_constant(*k, os);
                    break;
                }
                e = in(0);
                break;
            case Op::Load: {
                const std::string address = in(1);
                const std::string space = reader_.space_name(static_cast<unsigned>(op.inputs.at(0).offset));
                if (space == "const") {   // (a constant space's cell holds its own address: what a subtable exports as *[const])
                    e = std::format("{}({})", T, address);
                    break;
                }
                if (space != "ram") throw Decline{"a load from the space " + space};
                switch (os) {
                    case 1: case 2: case 4: case 8: e = std::format("PPC_LOAD_U{}({})", 8 * os, bare(address)); break;
                    case 16: e = std::format("(((__uint128_t)PPC_LOAD_U64({0}) << 64) | PPC_LOAD_U64({0} + 8))", address); break;
                    default: throw Decline{std::format("a load of {} bytes", os)};
                }
                break;
            }
            case Op::IntZext:
                e = cast(T, in(0));
                if (isz(0) == 4) widened_[strip(e)] = {in(0), false};
                break;
            case Op::IntSext:
                e = std::format("{}({})", T, sext(in(0), isz(0), os));
                if (isz(0) == 4) widened_[strip(e)] = {in(0), true};
                break;
            case Op::IntAdd:
                if (known(op.inputs[1]) == std::optional<std::uint64_t>(0) && op.inputs[0].size == os) {
                    e = in(0);
                    break;
                }
                if (plain(op)) {
                    // (an added constant with its sign bit set is a subtraction: r1 - 16, not r1 + 0xFFFFFFFFFFFFFFF0)
                    if (const std::optional<std::uint64_t> k = known(op.inputs[1]); k && os >= 4 && ((*k >> (8 * os - 1)) & 1) != 0) {
                        const std::uint64_t neg = os == 8 ? 0 - *k : (0 - *k) & 0xFFFFFFFFull;
                        e = std::format("({} - {})", in(0), os == 8 && neg <= 0x7FFFFFFFu ? std::to_string(neg) : constant(neg, os));
                    } else {
                        e = std::format("({} + {})", in(0), in1());
                    }
                } else {
                    e = std::format("{}({}({}) + {})", T, W, in(0), in(1));
                }
                break;
            case Op::IntSub: e = plain(op) ? std::format("({} - {})", in(0), in1()) : std::format("{}({}({}) - {})", T, W, in(0), in(1)); break;
            case Op::IntMult: e = plain(op) ? std::format("({} * {})", in(0), in1()) : std::format("{}({}({}) * {})", T, W, in(0), in(1)); break;
            case Op::IntAnd:
                if (const std::optional<std::uint64_t> m = known(op.inputs[1]); m && op.output->kind == sl::Space::Unique) {
                    ands_[op.output->offset] = {op.inputs[0], *m};
                }
                if (const std::optional<std::uint64_t> m = known(op.inputs[1]); m && os == 8 && *m <= 0xFFFFFFFFu) {
                    if (const auto w = words_.find(strip(in(0))); w != words_.end()) {
                        e = *m == 0xFFFFFFFFu ? std::format("uint64_t({})", w->second) : std::format("uint64_t({} & {}u)", w->second, *m);
                        break;
                    }
                }
                if (op.inputs.size() == 2 && op.inputs[0] == op.inputs[1]) e = in(0);
                else if (const std::optional<std::uint64_t> m = known(op.inputs[1]); m && *m == (os >= 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (8 * os)) - 1)) e = in(0);
                else e = plain(op) ? std::format("({} & {})", in(0), in1()) : std::format("{}({} & {})", T, in(0), in(1));
                break;
            case Op::IntOr:
                // (OR of a value with itself, the description's mr: the value; with 0: the other)
                if (op.inputs.size() == 2 && op.inputs[0] == op.inputs[1]) e = in(0);
                else if (known(op.inputs[1]) == std::optional<std::uint64_t>(0)) e = in(0);
                else if (known(op.inputs[0]) == std::optional<std::uint64_t>(0)) e = in(1);
                else if (std::optional<std::string> d = doubled(op)) e = *d;
                else if (std::optional<std::string> r = rotate(op)) e = *r;
                else e = plain(op) ? std::format("({} | {})", in(0), in1()) : std::format("{}({} | {})", T, in(0), in(1));
                break;
            case Op::IntXor: e = plain(op) ? std::format("({} ^ {})", in(0), in1()) : std::format("{}({} ^ {})", T, in(0), in(1)); break;
            case Op::IntNegate: e = std::format("{}(~{}({}))", T, W, in(0)); break;
            case Op::Int2Comp: e = std::format("{}({}(0) - {})", T, W, in(0)); break;
            case Op::IntLeft:
                if (const std::optional<std::uint64_t> k = known(op.inputs.at(1))) {
                    if (op.output->kind == sl::Space::Unique) shifts_[op.output->offset] = {op.inputs[0], *k, true};
                    if (*k == 0 && isz(0) == os) {
                        e = in(0);
                        break;
                    }
                    e = *k >= 8 * os ? std::format("{}(0)", T)
                        : plain(op) ? std::format("({} << {})", in(0), *k) : std::format("{}({}({}) << {})", T, W, in(0), *k);
                    break;
                }
                e = std::format("{}(uint64_t({}) >= {} ? 0 : {}({}) << uint64_t({}))", T, in(1), 8 * os, W, in(0), in(1));
                break;
            case Op::IntRight:
                if (const std::optional<std::uint64_t> k = known(op.inputs.at(1))) {
                    if (op.output->kind == sl::Space::Unique) shifts_[op.output->offset] = {op.inputs[0], *k, false};
                    if (*k == 0 && isz(0) == os) {
                        e = in(0);
                        break;
                    }
                    e = *k >= 8 * isz(0) ? std::format("{}(0)", T)
                        : plain(op) ? std::format("({} >> {})", in(0), *k) : std::format("{}({}({}) >> {})", T, W, in(0), *k);
                    break;
                }
                e = std::format("{}(uint64_t({}) >= {} ? 0 : {}({}) >> uint64_t({}))", T, in(1), 8 * isz(0), W, in(0), in(1));
                break;
            case Op::IntSRight: {
                const std::string s = sext(in(0), isz(0), isz(0));
                if (const std::optional<std::uint64_t> k = known(op.inputs.at(1))) {
                    e = std::format("{}({} >> {})", T, s, std::min<std::uint64_t>(*k, 8 * isz(0) - 1));
                    break;
                }
                e = std::format("{}({} < 0 && uint64_t({}) >= {} ? {}(-1) : uint64_t({}) >= {} ? 0 : {} >> uint64_t({}))", T, s, in(1), 8 * isz(0), swtype(isz(0)), in(1),
                                8 * isz(0), s, in(1));
                break;
            }
            case Op::IntDiv: e = std::format("{}({} == 0 ? 0 : {}({}) / {})", T, in(1), W, in(0), in(1)); break;
            case Op::IntRem: e = std::format("{}({} == 0 ? 0 : {}({}) % {})", T, in(1), W, in(0), in(1)); break;
            case Op::IntSDiv:
            case Op::IntSRem: {
                const std::string a = sext(in(0), isz(0), isz(0)), b = sext(in(1), isz(1), isz(1));
                const std::string guard = isz(0) >= 8 ? std::format(" || ({} == -1 && {} == {}(1) << {})", b, a, swtype(isz(0)), 8 * isz(0) - 1) : std::string();
                e = std::format("{}({} == 0{} ? 0 : {} {} {})", T, b, guard, a, op.op == Op::IntSDiv ? "/" : "%", b);
                break;
            }
            case Op::IntEqual:
                if (const std::optional<Narrowed> n = narrowed(op, std::nullopt)) {
                    e = std::format("uint8_t({} == {})", n->a, n->b);
                    compares_[e] = {std::string(), n->a, n->b, '=', n->a, n->b};
                    break;
                }
                e = std::format("uint8_t({} == {})", in(0), in(1));
                compares_[e] = {std::string(), in(0), in(1), '=', in(0), in(1)};
                break;
            case Op::IntNotEqual: e = std::format("uint8_t({} != {})", in(0), in(1)); break;
            case Op::IntLess:
                if (const std::optional<Narrowed> n = narrowed(op, false)) {
                    e = std::format("uint8_t({} < {})", n->a, n->b);
                    compares_[e] = {n->type, n->a, n->b, '<', n->a, n->b};
                    break;
                }
                e = std::format("uint8_t({} < {})", in(0), in(1));
                compares_[e] = {utype(isz(0)), in(0), in(1), '<', in(0), in(1)};
                break;
            case Op::IntLessEqual: e = std::format("uint8_t({} <= {})", in(0), in(1)); break;
            case Op::IntSLess:
                if (const std::optional<Narrowed> n = narrowed(op, true)) {
                    e = std::format("uint8_t({} < {})", n->a, n->b);
                    compares_[e] = {n->type, n->a, n->b, '<', n->a, n->b};
                    break;
                }
                e = std::format("uint8_t({} < {})", signed_in(op.inputs.at(0)), signed_in(op.inputs.at(1)));
                compares_[e] = {stype(isz(0)), signed_in(op.inputs.at(0)), signed_in(op.inputs.at(1)), '<', in(0), in(1)};
                break;
            case Op::IntSLessEqual: e = std::format("uint8_t({} <= {})", signed_in(op.inputs.at(0)), signed_in(op.inputs.at(1))); break;
            case Op::IntCarry: e = std::format("uint8_t({}({}({}) + {}) < {})", utype(isz(0)), wtype(isz(0)), in(0), in(1), in(0)); break;
            case Op::IntSCarry: {
                const std::string a = in(0), b = in(1), r = std::format("{}({}({}) + {})", utype(isz(0)), wtype(isz(0)), a, b);
                e = std::format("uint8_t((((({0} ^ {2}) & ({1} ^ {2}))) >> {3}) & 1)", a, b, r, 8 * isz(0) - 1);
                break;
            }
            case Op::IntSBorrow: {
                const std::string a = in(0), b = in(1), r = std::format("{}({}({}) - {})", utype(isz(0)), wtype(isz(0)), a, b);
                e = std::format("uint8_t((((({0} ^ {1}) & ({0} ^ {2}))) >> {3}) & 1)", a, b, r, 8 * isz(0) - 1);
                break;
            }
            case Op::BoolNegate: {
                // (the negation of a negation: the value)
                const std::string x = strip(in(0));
                if (x.starts_with("uint8_t(!") && parenthesized(x.substr(7))) e = cast("uint8_t", x.substr(9, x.size() - 10));
                else e = std::format("uint8_t(!{})", simple(x) ? x : in(0));
                break;
            }
            case Op::BoolAnd: e = std::format("uint8_t({} & {})", in(0), in(1)); break;
            case Op::BoolOr: e = std::format("uint8_t({} | {})", in(0), in(1)); break;
            case Op::BoolXor: e = std::format("uint8_t({} ^ {})", in(0), in(1)); break;
            case Op::Piece: e = std::format("{}(({}({}) << {}) | {})", T, W, in(0), 8 * isz(1), in(1)); break;
            case Op::Subpiece:
                if (const sl::Varnode& x = op.inputs.at(0); x.kind == sl::Space::Register && op.inputs.at(1).offset + os <= x.size) {
                    // (the bytes `offset` up from the least significant of a register are, big-endian, a place of the register space)
                    e = read(sl::Varnode{sl::Space::Register, x.offset + x.size - op.inputs.at(1).offset - os, os, 0});
                    break;
                }
                e = std::format("{}({}({}) >> {})", T, wtype(isz(0)), in(0), 8 * op.inputs.at(1).offset);
                break;
            case Op::PopCount:
                if (isz(0) > 8) e = std::format("{0}(__builtin_popcountll(uint64_t({1})) + __builtin_popcountll(uint64_t({1} >> 64)))", T, in(0));
                else e = std::format("{}(__builtin_popcountll(uint64_t({})))", T, in(0));
                break;
            case Op::LzCount:
                if (isz(0) > 8) throw Decline{"a leading-zero count of 16 bytes"};
                e = std::format("{0}({1} == 0 ? {2} : __builtin_clzll(uint64_t({1})) - {3})", T, in(0), 8 * isz(0), 64 - 8 * isz(0));
                break;
            // ---- floating point: the values are the bits
            case Op::FloatAdd: e = fbits(std::format("{} + {}", fvalue(in(0), isz(0)), fvalue(in(1), isz(1))), os); break;
            case Op::FloatSub: e = fbits(std::format("{} - {}", fvalue(in(0), isz(0)), fvalue(in(1), isz(1))), os); break;
            case Op::FloatMult: e = fbits(std::format("{} * {}", fvalue(in(0), isz(0)), fvalue(in(1), isz(1))), os); break;
            case Op::FloatDiv: e = fbits(std::format("{} / {}", fvalue(in(0), isz(0)), fvalue(in(1), isz(1))), os); break;
            case Op::FloatNeg: e = fbits(std::format("-{}", fvalue(in(0), isz(0))), os); break;
            case Op::FloatAbs: e = fbits(std::format("__builtin_fabs({})", fvalue(in(0), isz(0))), os); break;
            case Op::FloatSqrt: e = fbits(std::format("({})__builtin_sqrt({})", ftype(os), fvalue(in(0), isz(0))), os); break;
            case Op::FloatEqual: {
                const std::string a = fvalue(in(0), isz(0)), b = fvalue(in(1), isz(1));
                e = std::format("uint8_t({} == {})", a, b);
                compares_[e] = {std::string(), a, b, '=', a, b};
                break;
            }
            case Op::FloatNotEqual: e = std::format("uint8_t({} != {})", fvalue(in(0), isz(0)), fvalue(in(1), isz(1))); break;
            case Op::FloatLess: {
                const std::string a = fvalue(in(0), isz(0)), b = fvalue(in(1), isz(1));
                e = std::format("uint8_t({} < {})", a, b);
                compares_[e] = {"double", a, b, '<', a, b};
                break;
            }
            case Op::FloatLessEqual: e = std::format("uint8_t({} <= {})", fvalue(in(0), isz(0)), fvalue(in(1), isz(1))); break;
            case Op::FloatNan: e = std::format("uint8_t(__builtin_isnan({}))", fvalue(in(0), isz(0))); break;
            case Op::FloatInt2Float: e = fbits(std::format("{}({})", ftype(os), sext(in(0), isz(0), isz(0))), os); break;
            case Op::FloatFloat2Float: e = fbits(cast(ftype(os), fvalue(in(0), isz(0))), os); break;
            case Op::FloatTrunc: {
                // toward zero, saturated, a NaN the most negative value: as fctiwz and fctidz give it (a plain cast is undefined outside the range)
                if (os != 4 && os != 8) throw Decline{std::format("a truncation to {} bytes", os)};
                const std::string S = stype(os), limit = os == 4 ? "2147483648.0" : "9223372036854775808.0";
                e = std::format("{0}([](double x) {{ return x != x || x < -{2} ? {1}(({3}(1) << {4})) : x >= {2} ? {1}(~({3}(1) << {4})) : {1}(x); }}(double({5})))",
                                T, S, limit, "uint64_t", 8 * os - 1, fvalue(in(0), isz(0)));
                break;
            }
            case Op::FloatCeil: e = fbits(std::format("({})__builtin_ceil({})", ftype(os), fvalue(in(0), isz(0))), os); break;
            case Op::FloatFloor: e = fbits(std::format("({})__builtin_floor({})", ftype(os), fvalue(in(0), isz(0))), os); break;
            case Op::FloatRound: e = fbits(std::format("({})__builtin_round({})", ftype(os), fvalue(in(0), isz(0))), os); break;
            default: throw Decline{std::string("the operation ") + sl::op_name(op.op)};
        }
        return write(*op.output, e);
    }

    const sl::Reader& reader_;
    const std::function<const Translator::Cell*(std::uint64_t)>& cell_at_;
    const Names& names_;
    std::uint32_t address_;
    bool fpu_ = false;
    std::map<std::uint64_t, unsigned> uniques_;   // the temporaries written: offset -> size
    std::map<std::uint64_t, unsigned> dropped_;   // the dropped registers written and read again in the instruction: offset -> size
    bool flow_ = false;                            // it has a way out (a branch, call or return to an address)
    std::size_t ops_count_ = 0;

    // A branch to the instruction after this one: no way out, only the end of this instruction.
    bool to_next(const sl::Varnode& v) const { return v.kind == sl::Space::Memory && v.offset == static_cast<std::uint64_t>(address_) + 4; }
    bool mmio_ = false;                            // its store is to memory-mapped I/O
    bool vmx_ = false;                             // it computes with the vector unit's floating point
    std::set<std::size_t> inlined_ops_;            // the operations whose temporary is the expression at its one use
    std::set<std::size_t> guarded_;                // conditional branches over the one way out that follows them
    bool branched_ = false;                        // the instruction branches inside itself (labels between its operations)
    std::set<std::uint64_t> multi_def_;            // temporaries written by more than one operation
    std::map<std::uint64_t, sl::Varnode> copy_of_;  // inlined temporaries that are a copy of a register
    std::set<std::size_t> inlined_dropped_ops_;    // the operations whose dropped register is the expression at its one use

    // A dropped register (fcmpu's fp_cc bits) written once and read once, with nothing between that writes a register, a temporary its
    // writer reads, or memory: its expression where it is read.
    std::set<std::size_t> inlinable_dropped(const std::vector<sl::PcodeOp>& ops, const std::vector<bool>& live) const {
        std::set<std::size_t> out;
        for (std::size_t i = 0; i < ops.size(); ++i) {
            if (!live[i] || !ops[i].output || ops[i].output->kind != sl::Space::Register) continue;
            const sl::Varnode& o = *ops[i].output;
            const Translator::Cell* c = holder(o);
            if (c == nullptr || c->kind != Kind::Dropped || ops[i].op == Op::Load || ops[i].op == Op::CallOther) continue;
            std::size_t reads = 0, at = 0;
            bool clean = true, open = true;
            for (std::size_t j = i + 1; j < ops.size() && clean; ++j) {
                if (!live[j]) continue;
                for (const sl::Varnode& v : ops[j].inputs) {
                    if (v.kind != sl::Space::Register || !(v.offset < o.offset + o.size && o.offset < v.offset + v.size)) continue;
                    if (v.offset != o.offset || v.size != o.size) clean = false;
                    if (open) {
                        ++reads;
                        at = j;
                    } else {
                        clean = false;   // (read after its one reader: kept)
                    }
                }
                if (!clean) break;
                if (reads != 0) open = false;   // (its reader found: what follows may do anything but read it again)
                if (open) {
                    const sl::PcodeOp& m = ops[j];
                    if (m.op == Op::Store || m.op == Op::CallOther || m.op == Op::Call || m.op == Op::CallInd || m.op == Op::BranchInd ||
                        m.op == Op::Branch || m.op == Op::CBranch || m.op == Op::Return) clean = false;
                    if (m.output && m.output->kind == sl::Space::Register) {
                        const Translator::Cell* w = holder(*m.output);
                        bool reads_it = w == nullptr || w->kind != Kind::Dropped;
                        for (const sl::Varnode& v : ops[i].inputs) {
                            if (v.kind == sl::Space::Unique) reads_it = true;
                            if (v.kind == sl::Space::Register && v.offset < m.output->offset + m.output->size && m.output->offset < v.offset + v.size) reads_it = true;
                        }
                        if (reads_it) clean = false;
                    }
                    if (m.output && m.output->kind == sl::Space::Unique) {
                        for (const sl::Varnode& v : ops[i].inputs) {
                            if (v.kind == sl::Space::Unique && v.offset < m.output->offset + m.output->size && m.output->offset < v.offset + v.size) clean = false;
                        }
                    }
                }
                if (!open && ops[j].output && ops[j].output->kind == sl::Space::Register && ops[j].output->offset < o.offset + o.size &&
                    o.offset < ops[j].output->offset + ops[j].output->size) break;   // (written again: later reads are of that)
            }
            if (clean && reads == 1 && at > i) out.insert(i);
        }
        return out;
    }
    std::map<std::uint64_t, std::pair<std::string, unsigned>> inlined_;   // such a temporary: offset -> (expression, size)
    std::size_t current_ = 0;                      // the operation being written

    // An operation on 4 or 8 bytes whose inputs are all of its size: its C++ needs no cast (the operands are of its type, and a word
    // or doubleword is not promoted).
    static bool plain(const sl::PcodeOp& op) {
        if (!op.output || (op.output->size != 4 && op.output->size != 8)) return false;
        if (op.op == Op::IntLeft || op.op == Op::IntRight) return op.inputs.at(0).size == op.output->size;
        return std::all_of(op.inputs.begin(), op.inputs.end(), [&](const sl::Varnode& v) { return v.size == op.output->size; });
    }

    // Whether an operation reads each of its inputs once in the C++ it is written as (so an input's expression can stand in it).
    bool takes_inline(const sl::PcodeOp& op, const std::set<std::uint64_t>& constants) const {
        switch (op.op) {
            case Op::Copy: case Op::IntZext: case Op::IntSext: case Op::IntAdd: case Op::IntSub: case Op::IntMult: case Op::IntAnd:
            case Op::IntOr: case Op::IntXor: case Op::IntNegate: case Op::Int2Comp: case Op::IntEqual: case Op::IntNotEqual:
            case Op::IntLess: case Op::IntLessEqual: case Op::IntSLess: case Op::IntSLessEqual: case Op::BoolNegate: case Op::BoolAnd:
            case Op::BoolOr: case Op::BoolXor: case Op::Piece: case Op::Subpiece: case Op::CBranch: case Op::FloatAdd: case Op::FloatSub:
            case Op::FloatMult: case Op::FloatDiv: case Op::FloatNeg: case Op::FloatAbs: case Op::FloatFloat2Float: case Op::FloatInt2Float:
            case Op::FloatEqual: case Op::FloatNotEqual: case Op::FloatLess: case Op::FloatLessEqual: case Op::FloatNan:
                return true;
            case Op::Load: return op.output && op.output->size <= 8;
            case Op::Store: return !mmio_ && op.inputs.size() == 3 && op.inputs[2].size <= 8;   // (PPC_MM_STORE_* reads its address twice)
            case Op::IntLeft: case Op::IntRight: {
                const sl::Varnode& by = op.inputs.at(1);
                return by.kind == sl::Space::Constant || (by.kind == sl::Space::Unique && constants.count(by.offset) != 0);
            }
            default: return false;
        }
    }

    // The live operations whose temporary output is written once and read once, by an operation that can take the expression in its
    // place: nothing between them writes a register the expression reads, and nothing between them stores, calls or branches when it
    // loads (a load stays where it is in the order of memory accesses).
    std::set<std::size_t> inlinable(const std::vector<sl::PcodeOp>& ops, const std::vector<bool>& live) const {
        std::map<std::uint64_t, std::vector<std::size_t>> defs;
        std::map<std::uint64_t, std::vector<std::pair<std::size_t, unsigned>>> uses;
        std::vector<std::tuple<std::size_t, std::uint64_t, std::uint64_t>> unique_reads;   // every read: (operation, range) (a partial read keeps its writer)
        for (std::size_t i = 0; i < ops.size(); ++i) {
            if (!live[i]) continue;
            if (ops[i].output && ops[i].output->kind == sl::Space::Unique) defs[ops[i].output->offset].push_back(i);
            for (const sl::Varnode& v : ops[i].inputs) {
                if (v.kind != sl::Space::Unique) continue;
                uses[v.offset].push_back({i, v.size});
                unique_reads.emplace_back(i, v.offset, v.offset + v.size);
            }
        }
        struct Reads {
            std::vector<std::pair<std::uint64_t, std::uint64_t>> registers;
            bool memory = false;   // it loads (or is a user operation)
        };
        std::map<std::size_t, Reads> reads;   // an inlined operation's reads, its inlined inputs' included
        // the temporaries the writer will fold to constants (every input a constant or one of these; one definition)
        std::set<std::uint64_t> constants;   // (every definition of the temporary has constant inputs)
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto& [offset, at] : defs) {
                if (constants.count(offset) || multi_def_.count(offset)) continue;
                const bool all = std::all_of(at.begin(), at.end(), [&](std::size_t i) {
                    const sl::PcodeOp& d = ops[i];
                    return d.output->size <= 8 && d.op != Op::Load && d.op != Op::CallOther &&
                           std::all_of(d.inputs.begin(), d.inputs.end(), [&](const sl::Varnode& v) {
                               return v.kind == sl::Space::Constant || (v.kind == sl::Space::Unique && constants.count(v.offset) != 0);
                           });
                });
                if (all) changed = constants.insert(offset).second || changed;
            }
        }
        std::set<std::size_t> out;
        const auto ends_memory_order = [](const sl::PcodeOp& op) {
            return op.op == Op::Store || op.op == Op::CallOther || op.op == Op::Call || op.op == Op::CallInd || op.op == Op::BranchInd ||
                   op.op == Op::Branch || op.op == Op::CBranch || op.op == Op::Return;
        };
        std::map<std::uint64_t, std::size_t> def_of;   // a unique -> its inlined defining operation
        std::set<std::uint64_t> cheap_values;          // inlined temporaries that are a register widened or copied (taken at every read)
        for (std::size_t i = 0; i < ops.size(); ++i) {
            if (!live[i] || !ops[i].output || ops[i].output->kind != sl::Space::Unique) continue;
            const sl::Varnode& o = *ops[i].output;
            const auto& d = defs[o.offset];
            const auto later = std::upper_bound(d.begin(), d.end(), i);
            const std::size_t until = later == d.end() ? ops.size() : *later;   // (an operation reading and redefining it reads this one)
            def_of.erase(o.offset);
            std::vector<std::pair<std::size_t, unsigned>> mine;
            if (const auto u = uses.find(o.offset); u != uses.end()) {
                for (const auto& use : u->second) {
                    if (use.first > i && use.first <= until) mine.push_back(use);
                }
            }
            if (multi_def_.count(o.offset)) continue;   // (with branches, a temporary written twice across them is a variable)
            const bool cheap = (ops[i].op == Op::IntZext || ops[i].op == Op::IntSext || ops[i].op == Op::Copy || ops[i].op == Op::Subpiece ||
                                ops[i].op == Op::IntLeft || ops[i].op == Op::IntRight || ops[i].op == Op::IntAnd || ops[i].op == Op::IntOr ||
                                ops[i].op == Op::IntAdd || ops[i].op == Op::IntSub) &&
                               std::all_of(ops[i].inputs.begin(), ops[i].inputs.end(), [&](const sl::Varnode& v) {
                                   return v.kind == sl::Space::Register || v.kind == sl::Space::Constant ||
                                          (v.kind == sl::Space::Unique && constants.count(v.offset) != 0) ||
                                          (v.kind == sl::Space::Unique && def_of.count(v.offset) != 0 && cheap_values.count(v.offset) != 0);
                               });
            const bool register_copy = ops[i].op == Op::Copy && ops[i].inputs[0].kind == sl::Space::Register && ops[i].inputs[0].size == o.size;
            if (register_copy) {
                // (its reads, of any part: each is the register's part)
                mine.clear();
                for (const auto& [at, lo, hi] : unique_reads) {
                    if (at > i && at <= until && lo < o.offset + o.size && o.offset < hi) {
                        if (lo < o.offset || hi > o.offset + o.size) {
                            mine.clear();
                            break;
                        }
                        mine.emplace_back(at, o.size);
                    }
                }
            }
            if (mine.empty() && ops[i].op != Op::Load && ops[i].op != Op::CallOther && ops[i].op != Op::Store &&
                std::none_of(unique_reads.begin(), unique_reads.end(), [&](const auto& r) {
                    const auto& [at, lo, hi] = r;
                    return at > i && at <= until && lo < o.offset + o.size && o.offset < hi;
                })) {
                out.insert(i);   // (read by nothing: written as nothing)
                continue;
            }
            if (mine.empty() || (mine.size() != 1 && !cheap)) continue;
            if (std::any_of(mine.begin(), mine.end(), [&](const auto& use) { return use.second != o.size; })) continue;
            const std::size_t j = mine.back().first;
            if (!cheap && !takes_inline(ops[j], constants)) continue;
            // no other read touching part of it, no other temporary written over it
            const std::size_t overlapping_reads = std::count_if(unique_reads.begin(), unique_reads.end(), [&](const auto& r) {
                const auto& [at, lo, hi] = r;
                return at > i && at <= until && lo < o.offset + o.size && o.offset < hi;
            });
            if (overlapping_reads != mine.size()) continue;
            Reads r;
            r.memory = ops[i].op == Op::Load || ops[i].op == Op::CallOther;
            for (const sl::Varnode& v : ops[i].inputs) {
                if (v.kind == sl::Space::Register) r.registers.emplace_back(v.offset, v.offset + v.size);
                if (v.kind == sl::Space::Unique) {
                    if (const auto dd = def_of.find(v.offset); dd != def_of.end()) {
                        const Reads& inner = reads[dd->second];
                        r.registers.insert(r.registers.end(), inner.registers.begin(), inner.registers.end());
                        r.memory = r.memory || inner.memory;
                    }
                }
            }
            bool ok = true;
            for (std::size_t k = i + 1; k < j && ok; ++k) {
                if (!live[k]) continue;
                const sl::PcodeOp& between = ops[k];
                if (r.memory && ends_memory_order(between)) ok = false;
                if (between.output && between.output->kind == sl::Space::Register) {
                    const sl::Varnode& w = *between.output;
                    for (const auto& [lo, hi] : r.registers) {
                        if (w.offset < hi && lo < w.offset + w.size) ok = false;
                    }
                }
            }
            if (!ok) continue;
            out.insert(i);
            reads[i] = std::move(r);
            def_of[o.offset] = i;
            if (cheap) cheap_values.insert(o.offset);
            else cheap_values.erase(o.offset);
        }
        return out;
    }

    // The user operations the writer serves.
    static bool served(const std::string& name) {
        static const std::set<std::string, std::less<>> names = {
            "fusedMultiplyAdd", "fusedMultiplySubtract", "fusedNegativeMultiplyAdd", "fusedNegativeMultiplySubtract", "fusedMultiplyAddSingle",
            "fusedMultiplySubtractSingle", "fusedNegativeMultiplyAddSingle", "fusedNegativeMultiplySubtractSingle", "loadWordAndReserve",
            "loadDoublewordAndReserve", "storeWordConditional", "storeDoublewordConditional", "dataCacheBlockClearToZero", "dataCacheLineClearToZero",
            "moveFromFPSCR", "moveToFPSCR",
            // no effect a title sees (XenonRecomp writes them as nothing too)
            "sync", "enforceInOrderExecutionIO", "dataCacheBlockTouch", "DataCacheBlockTouch2" /* dcbt with a TH hint */, "dataCacheBlockTouchForStore", "dataCacheBlockFlush", "dataCacheBlockStore",
            "instructionCacheBlockInvalidate", "trapWord", "trapDoubleWord", "trapDoubleWordImmediate", "dataStreamStop", "dataStreamStopAll",
            "dataStreamTouch", "dataStreamTouchSoon", "dataStreamTouchForStore", "dataStreamTouchForStoreTransient",
            "instructionSynchronize"};   // (isync, which XenonRecomp did not write: Terraria's RuntimeHost.xex has one)
        return names.contains(name) || vmx::known(name);
    }
    // Whether a user operation with an output also changes memory (a conditional store).
    bool effects(const sl::PcodeOp& op) const {
        const std::string name = reader_.user_op_name(op.inputs[0].offset);
        return name.starts_with("store") || name.find("Reserve") != std::string::npos || name == "moveFromFPSCR";
    }

    // A branch's or call's target address.
    static std::uint32_t target(const sl::Varnode& v) {
        if (v.kind != sl::Space::Memory) throw Decline{"a way out to a place that is no address"};
        return static_cast<std::uint32_t>(v.offset);
    }

    // The recompiler's lines (each starting with a tab, ending with a newline) as statements of this writer, `extra` tabs in.
    static std::string recompiler_text(const std::string& text, unsigned extra = 0) {
        std::string out;
        for (std::size_t at = 0; at < text.size();) {
            std::size_t end = text.find('\n', at);
            if (end == std::string::npos) end = text.size();
            std::string_view line(text.data() + at, end - at);
            if (!line.empty() && line.front() == '\t') line.remove_prefix(1);
            if (!line.empty()) {
                out.append(extra, '\t');
                out.append(line);
                out += '\n';
            }
            at = end + 1;
        }
        if (!out.empty() && extra == 0) out.pop_back();   // (the last line's newline is the writer's)
        return out;
    }
    std::map<std::uint64_t, std::pair<std::uint64_t, unsigned>> consts_;   // the temporaries whose value is known: offset -> (value, size)
    bool fold_ = false;                                // straight-line p-code: constants are folded as they are written
    // The condition fields' bits (3 lt, 2 gt, 1 eq, 0 so), followed through the description's shifts and masks so that they are read and
    // written as the context's fields (ctx.cr6.eq = ...) and not packed into a byte and out again:
    std::map<std::uint64_t, std::map<unsigned, std::string>> bits_;   // a temporary that is bits at places: offset -> bit -> its 0/1 value
    std::set<std::uint64_t> boolean_;                                  // temporaries whose value is 0 or 1
    std::set<std::uint64_t> boolean_dropped_;                          // dropped registers written 0 or 1 (fcmpu's fp_cc bits)
    std::map<std::uint64_t, std::string> inlined_dropped_;             // a dropped register's value as its one reader takes it
    std::map<std::uint64_t, std::pair<unsigned, unsigned>> cr_shift_;   // a temporary that is a field shifted right: offset -> (field, by)
    std::optional<unsigned> cleared_;                                  // a field whose bits the operation before cleared (setCrBit's AND)
    struct Compare {
        std::string type, a, b;   // the type the compare is made in (signed or not; empty for ==), its operands
        char op = '<';            // '<' or '='
        std::string ua, ub;       // the operands as read (unsigned): the same pair in the three compares of a field
    };
    std::map<std::string, Compare> compares_;                         // the compares written, by their text
    struct Widened {
        std::string value;   // the 32-bit value widened
        bool sign = false;   // sign-extended (else zero-extended)
    };
    std::map<std::string, Widened> widened_;   // the 64-bit values written as a 32-bit value widened, by their text
    struct Narrowed {
        std::string type, a, b;
    };
    // A compare of two widened 32-bit values (or one and a constant that is one widened) as the compare of the 32-bit values: cmpwi's
    // and cmplwi's compare<int32_t> / compare<uint32_t>. `sign` is the compare's signedness (nullopt for ==: either, as the values are).
    std::optional<Narrowed> narrowed(const sl::PcodeOp& op, std::optional<bool> sign) {
        if (op.inputs.size() != 2 || op.inputs[0].size != 8 || op.inputs[1].size != 8) return std::nullopt;
        const auto side = [&](const sl::Varnode& v) -> std::optional<Widened> {
            if (known(v)) return std::nullopt;
            const auto w = widened_.find(strip(read(v)));
            if (w == widened_.end()) return std::nullopt;
            return w->second;
        };
        std::optional<Widened> a = side(op.inputs[0]), b = side(op.inputs[1]);
        if (!a && !b) return std::nullopt;
        const bool s = a ? a->sign : b->sign;
        if ((a && a->sign != s) || (b && b->sign != s) || (sign && *sign != s)) return std::nullopt;
        const auto text = [&](const sl::Varnode& v, const std::optional<Widened>& w) -> std::optional<std::string> {
            if (w) {
                if (!s) return w->value;
                if (w->value.size() > 4 && w->value.ends_with(".u32") && w->value.find_first_of("()+-*&|^<> ") == std::string::npos) {
                    return w->value.substr(0, w->value.size() - 4) + ".s32";
                }
                return "int32_t(" + w->value + ")";
            }
            const std::optional<std::uint64_t> k = known(v);
            if (!k) return std::nullopt;
            if (!s) return *k <= 0xFFFFFFFFu ? std::optional<std::string>(std::format("{}u", *k)) : std::nullopt;
            const std::int64_t x = static_cast<std::int64_t>(*k);
            if (x < INT32_MIN || x > INT32_MAX) return std::nullopt;
            return x == INT32_MIN ? std::string("INT32_MIN") : std::format("{}", x);
        };
        const std::optional<std::string> ta = text(op.inputs[0], a), tb = text(op.inputs[1], b);
        if (!ta || !tb) return std::nullopt;
        return Narrowed{s ? "int32_t" : "uint32_t", *ta, *tb};
    }
    std::map<unsigned, std::map<unsigned, std::string>> pending_bits_;   // setCrBit's bits not yet written: field -> bit -> value
    struct Shift {
        sl::Varnode of;
        std::uint64_t by = 0;
        bool left = true;
    };
    std::map<std::uint64_t, Shift> shifts_;   // temporaries that are a value shifted by a constant
    struct Masked {
        sl::Varnode of;
        std::uint64_t mask = 0;
    };
    std::map<std::uint64_t, Masked> ands_;          // temporaries that are a value ANDed with a constant
    std::map<std::string, std::string> words_;      // 64-bit values whose low word is a 32-bit value doubled -> that word (by their text)

    // (x << 32) | (x & 0xFFFFFFFF) of a 64-bit register x: its low word doubled, as the description rotates a word.
    std::optional<std::string> doubled(const sl::PcodeOp& op) {
        if (op.inputs.size() != 2 || op.output->size != 8 || op.inputs[0].kind != sl::Space::Unique || op.inputs[1].kind != sl::Space::Unique) return std::nullopt;
        const auto s = shifts_.find(op.inputs[0].offset);
        const auto a = ands_.find(op.inputs[1].offset);
        if (s == shifts_.end() || a == ands_.end() || !s->second.left || s->second.by != 32 || a->second.mask != 0xFFFFFFFFu) return std::nullopt;
        if (!(s->second.of == a->second.of) || s->second.of.size != 8 || s->second.of.kind != sl::Space::Register) return std::nullopt;
        sl::Varnode low = s->second.of;
        low.offset += 4;   // (big-endian: the low word is the second)
        low.size = 4;
        const std::string word = read(low);
        std::string e = std::format("({} | (uint64_t({}) << 32))", word, word);
        words_[strip(e)] = word;
        return e;
    }

    // (x << k) | (x >> (n - k)) of one value x of n bits: a rotation.
    std::optional<std::string> rotate(const sl::PcodeOp& op) {
        if (op.inputs.size() != 2 || op.inputs[0].kind != sl::Space::Unique || op.inputs[1].kind != sl::Space::Unique) return std::nullopt;
        const auto a = shifts_.find(op.inputs[0].offset), b = shifts_.find(op.inputs[1].offset);
        if (a == shifts_.end() || b == shifts_.end() || a->second.left == b->second.left || !(a->second.of == b->second.of)) return std::nullopt;
        const Shift& left = a->second.left ? a->second : b->second;
        const Shift& right = a->second.left ? b->second : a->second;
        const unsigned n = 8 * op.output->size;
        if (left.of.size != op.output->size || (n != 32 && n != 64) || left.by + right.by != n || left.by == 0) return std::nullopt;
        const std::string of = read(left.of);
        if (const auto w = words_.find(strip(of)); w != words_.end() && n == 64) {
            const std::string r = std::format("__builtin_rotateleft32({}, {})", w->second, left.by % 32);
            std::string e = std::format("({} | (uint64_t({}) << 32))", r, r);
            words_[strip(e)] = r;
            return e;
        }
        return std::format("__builtin_rotateleft{}({}, {})", n, of, left.by);
    }

    // A field's four bits as the runtime's compare, when they are the three compares of one pair and SO.
    std::optional<std::string> as_compare(unsigned n, const std::map<unsigned, std::string>& b) {
        if (b.size() != 4) return std::nullopt;
        const auto lt = compares_.find(strip(b.at(3))), gt = compares_.find(strip(b.at(2))), eq = compares_.find(strip(b.at(1)));
        const std::string so = strip(b.at(0));
        if (lt == compares_.end() || gt == compares_.end() || eq == compares_.end()) return std::nullopt;
        if (lt->second.op != '<' || gt->second.op != '<' || eq->second.op != '=' || lt->second.type != gt->second.type) return std::nullopt;
        if (lt->second.a != gt->second.b || lt->second.b != gt->second.a || eq->second.ua != lt->second.ua || eq->second.ub != lt->second.ub) return std::nullopt;
        if (lt->second.type == "double") {
            // (the unordered bit: either operand a NaN, as compare(double, double) sets it)
            if (so.find("__builtin_isnan") == std::string::npos) return std::nullopt;
            return std::format("{}.compare({}, {});", names_.cr(n), lt->second.a, lt->second.b);
        }
        if (so.find(names_.xer() + ".so") == std::string::npos) return std::nullopt;
        return std::format("{}.compare<{}>({}, {}, {});", names_.cr(n), lt->second.type, lt->second.a, lt->second.b, names_.xer());
    }
    // The waiting bits written: of one field, or of all.
    std::string flush_bits(std::optional<unsigned> only = std::nullopt) {
        std::string text;
        for (auto it = pending_bits_.begin(); it != pending_bits_.end();) {
            if (only && it->first != *only) {
                ++it;
                continue;
            }
            std::optional<std::string> c = as_compare(it->first, it->second);
            if (c) text += (text.empty() ? "" : "\n") + *c;
            else {
                for (auto b = it->second.rbegin(); b != it->second.rend(); ++b) {
                    text += std::format("{}{}.{} = {};", text.empty() ? "" : "\n", names_.cr(it->first), bit_name(b->first), b->second);
                }
            }
            it = pending_bits_.erase(it);
        }
        return text;
    }

    // An expression without the one pair of parentheses around it.
    static std::string strip(const std::string& e) { return parenthesized(e) ? e.substr(1, e.size() - 2) : e; }
    // `type(e)`, without doubling the parentheses of a parenthesized e.
    // (a parenthesized comma expression keeps its parentheses: `T(a, b)` would be a cast of two arguments)
    static std::string cast(const std::string& type, const std::string& e) {
        if (!parenthesized(e) || comma_inside(e)) return type + "(" + e + ")";
        return type + e;
    }
    // Whether a parenthesized expression is a comma expression (its parentheses are needed as a macro's or function's argument).
    static bool comma_inside(const std::string& e) {
        int depth = 0;
        for (const char c : e) {
            depth += c == '(' ? 1 : c == ')' ? -1 : 0;
            if (c == ',' && depth == 1) return true;
        }
        return false;
    }
    // An expression without its one pair of parentheses where it stands alone (an argument, a condition, a value assigned).
    static std::string bare(const std::string& e) { return parenthesized(e) && !comma_inside(e) ? e.substr(1, e.size() - 2) : e; }
    // A branch's condition: uint8_t(!x) is !x there.
    // The negation of a condition: !x, x for !x, a != b for a == b.
    static std::string negated(const std::string& c) {
        if (c.starts_with("!") && simple(c.substr(1))) return c.substr(1);
        if (c.starts_with("!(") && parenthesized(c.substr(1))) return condition(c.substr(1));
        if (simple(c)) return "!" + c;
        return "!(" + c + ")";
    }
    static std::string condition(const std::string& e) {
        const std::string b = bare(e);
        if (b.starts_with("uint8_t(!") && parenthesized(b.substr(7))) return b.substr(8, b.size() - 9);
        if (b.starts_with("uint8_t(") && parenthesized(b.substr(7))) {
            const std::string x = b.substr(8, b.size() - 9);
            if (one_compare(x)) return x;
        }
        if (b.starts_with("uint8_t(") && parenthesized(b.substr(7))) {
            // (a condition field's or XER's bit, 0 or 1: itself)
            const std::string x = b.substr(8, b.size() - 9);
            for (const char* bit : {".lt", ".gt", ".eq", ".so", ".un", ".ca", ".ov"}) {
                if (simple(x) && x.ends_with(bit)) return x;
            }
        }
        return b;
    }
    // Whether an expression is one compare of two operands at its top level (a == b, a < b; no && || ?: beside it): a bool.
    static bool one_compare(const std::string& x) {
        int depth = 0, compares = 0;
        for (std::size_t i = 0; i < x.size(); ++i) {
            const char c = x[i];
            if (c == '(') ++depth;
            else if (c == ')') --depth;
            else if (depth == 0) {
                const char n = i + 1 < x.size() ? x[i + 1] : '\0';
                if (c == '?' || c == ',' || ((c == '&' || c == '|') && n == c)) return false;
                if ((c == '=' || c == '!') && n == '=') {
                    ++compares;
                    ++i;
                } else if ((c == '<' || c == '>') && n != c && (i == 0 || x[i - 1] != c)) {
                    ++compares;
                    if (n == '=') ++i;
                }
            }
        }
        return compares == 1;
    }
    // A name or a member (ctx.cr6.eq): no parentheses needed around it.
    static bool simple(const std::string& e) {
        return !e.empty() && std::all_of(e.begin(), e.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; });
    }
    // A constant of a 64-bit operation that fits an int, as the int literal (C++ converts it to the operation's uint64_t as the bits).
    std::optional<std::string> small(const sl::Varnode& v) const {
        if (v.size != 8) return std::nullopt;
        const std::optional<std::uint64_t> k = known(v);
        if (!k) return std::nullopt;
        const std::int64_t s = static_cast<std::int64_t>(*k);
        if (s <= INT32_MIN || s > INT32_MAX) return std::nullopt;
        return std::to_string(s);
    }
    // A constant written to a whole register: an int literal when it fits one, else a word's hexadecimal, else the constant.
    static std::string assigned_constant(std::uint64_t k, unsigned size) {
        if (size == 8) {
            const std::int64_t s = static_cast<std::int64_t>(k);
            if (s > INT32_MIN && s <= INT32_MAX) return std::to_string(s);
            if (k <= 0xFFFFFFFFu) return std::format("0x{:X}", k);   // (an unsigned int, as a hexadecimal literal that fits no int is)
        }
        return constant(k, size);
    }
    // A value assigned to a whole 64-bit register: an integer's uint64_t(...) is the assignment's own conversion.
    static std::string assigned64(const std::string& e) {
        if (e.starts_with("uint64_t(") && parenthesized(e.substr(8)) && !comma_inside(e.substr(8))) return e.substr(9, e.size() - 10);
        return bare(e);
    }
    std::map<unsigned, std::uint64_t> cleared_mask_;
    const std::vector<sl::PcodeOp>* ops_ = nullptr;
    const std::vector<bool>* live_ = nullptr;

    static const char* bit_name(unsigned bit) {
        static const char* const names[] = {"so", "eq", "gt", "lt"};
        return names[bit & 3];
    }
    std::optional<unsigned> cr_index(const sl::Varnode& v) const {
        if (v.kind != sl::Space::Register) return std::nullopt;
        const Translator::Cell* c = holder(v);
        if (c == nullptr || c->kind != Kind::Cr || v.size != 1) return std::nullopt;
        return c->index;
    }
    bool is_boolean(const sl::Varnode& v) const {
        if (v.kind == sl::Space::Constant) return v.offset <= 1;
        if (v.kind == sl::Space::Unique) return boolean_.count(v.offset) != 0;
        if (v.kind == sl::Space::Register) {
            const Translator::Cell* c = holder(v);
            return c != nullptr && (c->kind == Kind::XerBit || (c->kind == Kind::Dropped && boolean_dropped_.count(v.offset) != 0));
        }
        return false;
    }
    // The bits a varnode holds at places, when known: a temporary of bits, a 0/1 value (bit 0).
    std::optional<std::map<unsigned, std::string>> bits_of(const sl::Varnode& v) {
        if (v.kind == sl::Space::Unique) {
            if (const auto b = bits_.find(v.offset); b != bits_.end()) return b->second;
        }
        if (v.size == 1 && is_boolean(v)) return std::map<unsigned, std::string>{{0, read(v)}};
        return std::nullopt;
    }
    // The next live operation after `index`.
    const sl::PcodeOp* next_live(std::size_t index) const {
        if (ops_ == nullptr) return nullptr;
        for (std::size_t k = index + 1; k < ops_->size(); ++k) {
            if ((*live_)[k]) return &(*ops_)[k];
        }
        return nullptr;
    }

    // The condition fields' forms of an operation, or nullopt for the plain form. Called before the plain form is written.
    std::optional<std::string> condition_field(const sl::PcodeOp& op, std::size_t index) {
        if (!fold_ || !op.output) return std::nullopt;
        if (op.output->kind == sl::Space::Unique && fold(op)) return std::nullopt;   // (a constant: folded as any)
        const sl::Varnode& o = *op.output;
        const bool deferred = o.kind == sl::Space::Unique && inlined_ops_.count(index) != 0;   // (its value is taken where it is read)
        // a 0/1 value shifted to a place: a bit there
        if (op.op == Op::IntLeft && deferred && o.size == 1 && is_boolean(op.inputs[0])) {
            if (const std::optional<std::uint64_t> k = known(op.inputs[1]); k && *k <= 3) {
                const std::string bit = read(op.inputs[0]);
                bits_[o.offset] = {{static_cast<unsigned>(*k), bit}};
                inlined_[o.offset] = {std::format("uint8_t({} << {})", bit, *k), o.size};
                return std::string();
            }
        }
        // bits at different places put together
        if (op.op == Op::IntOr && deferred && o.size == 1) {
            const auto a = bits_of(op.inputs[0]), b = bits_of(op.inputs[1]);
            if (a && b) {
                std::map<unsigned, std::string> both = *a;
                bool disjoint = true;
                for (const auto& [bit, e] : *b) disjoint = both.emplace(bit, e).second && disjoint;
                if (disjoint) {
                    inlined_[o.offset] = {std::format("uint8_t({} | {})", read(op.inputs[0]), read(op.inputs[1])), o.size};
                    bits_[o.offset] = std::move(both);
                    return std::string();
                }
            }
        }
        // a field shifted right (its bit at k then masked with 1 is that bit)
        if (op.op == Op::IntRight && deferred && o.size == 1) {
            if (const auto n = cr_index(op.inputs[0])) {
                if (const std::optional<std::uint64_t> k = known(op.inputs[1]); k && *k <= 3) {
                    cr_shift_[o.offset] = {*n, static_cast<unsigned>(*k)};
                    inlined_[o.offset] = {std::format("uint8_t({} >> {})", read(op.inputs[0]), *k), o.size};
                    return std::string();
                }
            }
        }
        if (op.op == Op::IntAnd && o.size == 1) {
            const std::optional<std::uint64_t> m = known(op.inputs[1]);
            // the bit of a field: (field >> k) & 1, or field & 1
            if (m && *m == 1) {
                std::optional<std::pair<unsigned, unsigned>> at;
                if (op.inputs[0].kind == sl::Space::Unique) {
                    if (const auto s = cr_shift_.find(op.inputs[0].offset); s != cr_shift_.end()) at = s->second;
                }
                if (const auto n = cr_index(op.inputs[0])) at = std::pair<unsigned, unsigned>{*n, 0};
                if (at) {
                    const std::string field = names_.cr(at->first) + "." + bit_name(at->second);
                    if (o.kind == sl::Space::Unique) boolean_.insert(o.offset);
                    return write(o, field);
                }
            }
            // setCrBit: the field with bits cleared, then those bits ORed in (the next operation): only the bits are written
            if (m && cr_index(o) && cr_index(op.inputs[0]) == cr_index(o)) {
                const sl::PcodeOp* next = next_live(index);
                if (next && next->op == Op::IntOr && next->output && *next->output == o && next->inputs[0] == o) {
                    if (const auto b = bits_of(next->inputs[1])) {
                        std::uint64_t cleared = ~*m & 0xF, set = 0;
                        for (const auto& [bit, e] : *b) set |= std::uint64_t{1} << bit;
                        if (cleared == set && (*m & 0xF0) == 0xF0) {
                            cleared_ = *cr_index(o);
                            return std::string();
                        }
                    }
                }
            }
        }
        if (op.op == Op::IntOr && cleared_ && cr_index(o) == cleared_ && op.inputs[0] == o) {
            const auto b = bits_of(op.inputs[1]);
            cleared_.reset();
            if (b) {
                for (const auto& [bit, e] : *b) pending_bits_[*cr_index(o)][bit] = e;
                return std::string();
            }
        }
        // a whole field written from its four bits (a compare)
        if (const auto n = cr_index(o); n && (op.op == Op::IntOr || op.op == Op::Copy)) {
            std::optional<std::map<unsigned, std::string>> b;
            if (op.op == Op::Copy) b = bits_of(op.inputs[0]);
            else {
                const auto x = bits_of(op.inputs[0]), y = bits_of(op.inputs[1]);
                if (x && y) {
                    b = *x;
                    for (const auto& [bit, e] : *y) {
                        if (!b->emplace(bit, e).second) b.reset();
                        if (!b) break;
                    }
                }
            }
            pending_bits_.erase(*n);   // (overwritten whole)
            if (b && b->size() == 4) {
                if (std::optional<std::string> c = as_compare(*n, *b)) return *c;
            }
            if (false) {
                const auto lt = compares_.find(strip((*b)[3])), gt = compares_.find(strip((*b)[2])), eq = compares_.find(strip((*b)[1]));
                const std::string so = strip((*b)[0]);
                if (lt != compares_.end() && gt != compares_.end() && eq != compares_.end() && lt->second.op == '<' && gt->second.op == '<' &&
                    eq->second.op == '=' && lt->second.type == gt->second.type && lt->second.a == gt->second.b && lt->second.b == gt->second.a &&
                    eq->second.ua == lt->second.ua && eq->second.ub == lt->second.ub && so.find(names_.xer() + ".so") != std::string::npos) {
                    // (lt: a < b, gt: b < a, eq: a == b of the same pair: the eq's operands are the unsigned forms of the same values)
                    return std::format("{}.compare<{}>({}, {}, {});", names_.cr(*n), lt->second.type, lt->second.a, lt->second.b, names_.xer());
                }
            }
            if (b) {
                std::string text;
                for (unsigned bit = 4; bit-- > 0;) {
                    const auto e = b->find(bit);
                    text += std::format("{}{}.{} = {};", text.empty() ? "" : "\n", names_.cr(*n), bit_name(bit), e == b->end() ? std::string("0") : e->second);
                }
                return text;
            }
        }
        return std::nullopt;
    }

    // A varnode's value when it is known while writing: a constant, or a temporary folded to one.
    std::optional<std::uint64_t> known(const sl::Varnode& v) const {
        if (v.kind == sl::Space::Constant) return v.size >= 8 ? v.offset : v.offset & ((std::uint64_t{1} << (8 * v.size)) - 1);
        if (v.kind == sl::Space::Unique && fold_) {
            const auto k = containing(consts_, v);
            if (k == consts_.end() || v.size > 8) return std::nullopt;
            const unsigned base_size = k->second.second;
            if (base_size > 8) return std::nullopt;
            const unsigned shift = static_cast<unsigned>(8 * ((k->first + base_size) - (v.offset + v.size)));
            const std::uint64_t value = shift >= 64 ? 0 : k->second.first >> shift;
            return v.size >= 8 ? value : value & ((std::uint64_t{1} << (8 * v.size)) - 1);
        }
        return std::nullopt;
    }

    // The written temporary holding all of `v` (its own place or a bigger one around it), or end().
    template <typename Map>
    static typename Map::const_iterator containing(const Map& m, const sl::Varnode& v) {
        auto it = m.upper_bound(v.offset);
        if (it == m.begin()) return m.end();
        --it;
        const unsigned size = size_of(it->second);
        return v.offset + v.size <= it->first + size ? it : m.end();
    }
    static unsigned size_of(unsigned size) { return size; }
    static unsigned size_of(const std::pair<std::uint64_t, unsigned>& c) { return c.second; }

    // The value of an integer operation of at most 8 bytes whose inputs are known, or nullopt.
    std::optional<std::uint64_t> fold(const sl::PcodeOp& op) const {
        const unsigned os = op.output->size;
        if (os > 8) return std::nullopt;
        if ((op.op == Op::IntLeft || op.op == Op::IntRight) && op.inputs.size() == 2) {
            if (const std::optional<std::uint64_t> by = known(op.inputs[1]); by && *by >= 8 * op.inputs[0].size) return 0;
        }
        std::uint64_t in[2] = {};
        for (std::size_t k = 0; k < op.inputs.size(); ++k) {
            if (k >= 2 || op.inputs[k].size > 8) return std::nullopt;
            const std::optional<std::uint64_t> v = known(op.inputs[k]);
            if (!v) return std::nullopt;
            in[k] = *v;
        }
        const auto mask = [](std::uint64_t v, unsigned size) { return size >= 8 ? v : v & ((std::uint64_t{1} << (8 * size)) - 1); };
        const unsigned is = op.inputs.empty() ? 0 : op.inputs[0].size;
        const auto sx = [&](std::uint64_t v) {
            const unsigned bits = 8 * is;
            return bits >= 64 ? v : ((v >> (bits - 1)) & 1) != 0 ? v | ~((std::uint64_t{1} << bits) - 1) : v;
        };
        std::uint64_t r = 0;
        switch (op.op) {
            case Op::Copy:
            case Op::IntZext: r = in[0]; break;
            case Op::IntSext: r = sx(in[0]); break;
            case Op::IntAdd: r = in[0] + in[1]; break;
            case Op::IntSub: r = in[0] - in[1]; break;
            case Op::IntMult: r = in[0] * in[1]; break;
            case Op::IntAnd: r = in[0] & in[1]; break;
            case Op::IntOr: r = in[0] | in[1]; break;
            case Op::IntXor: r = in[0] ^ in[1]; break;
            case Op::IntNegate: r = ~in[0]; break;
            case Op::Int2Comp: r = 0 - in[0]; break;
            case Op::IntLeft: r = in[1] >= 64 ? 0 : in[0] << in[1]; break;
            case Op::IntRight: r = in[1] >= 64 ? 0 : in[0] >> in[1]; break;
            case Op::IntEqual: r = in[0] == in[1]; break;
            case Op::IntNotEqual: r = in[0] != in[1]; break;
            case Op::IntLess: r = in[0] < in[1]; break;
            case Op::BoolNegate: r = !in[0]; break;
            case Op::Subpiece: r = in[1] >= 8 ? 0 : in[0] >> (8 * in[1]); break;
            default: return std::nullopt;
        }
        return mask(r, os);
    }
};

}  // namespace

Translator::Translator(const std::filesystem::path& sla) : reader_(sla, {}) {
    const auto add = [&](const std::string& name, Kind kind, unsigned index, std::string member = {}) {
        const std::optional<sl::Varnode> v = reader_.register_named(name);
        if (!v) throw std::runtime_error(sla.string() + ": no register " + name);
        cells_.push_back(Cell{kind, v->offset, v->size, index, member.empty() && kind == Kind::Dropped ? name : std::move(member)});
    };
    for (unsigned n = 0; n < 32; ++n) add(std::format("r{}", n), Kind::Gpr, n);
    for (unsigned n = 0; n < 32; ++n) add(std::format("f{}", n), Kind::Fpr, n);
    for (unsigned n = 32; n < 64; ++n) add(std::format("vs{}", n), Kind::Vector, n - 32);   // AltiVec's vr0..vr31
    for (unsigned n = 32; n < 128; ++n) add(std::format("v{}", n), Kind::Vector, n);       // VMX128's own
    for (unsigned n = 0; n < 8; ++n) add(std::format("cr{}", n), Kind::Cr, n);
    add("CTR", Kind::Ctr, 0);
    add("LR", Kind::Lr, 0);
    add("xer_so", Kind::XerBit, 0, "so");
    add("xer_ov", Kind::XerBit, 0, "ov");
    add("xer_ca", Kind::XerBit, 0, "ca");
    add("MSR", Kind::Msr, 0);
    add("XER", Kind::XerWord, 0);
    add("TBLr", Kind::TimeBase, 0);
    add("TBUr", Kind::TimeBase, 1);
    // written by the description, kept by no context: their writes are dropped, a read declines the instruction. (The FPSCR's
    // controls -- the enables, NI and the rounding mode, fp_ve to fp_drn -- are not among them: the context keeps them in ctx.fpscr, so
    // an instruction that writes them, mtfsf, mtfsfi, mtfsb0/1, is XenonRecomp's.)
    for (const char* name : {"xer_ov32", "xer_ca32", "r2Save", "fp_fx", "fp_fex", "fp_vx", "fp_ox", "fp_ux", "fp_zx", "fp_xx", "fp_vxsnan", "fp_vxisi", "fp_vxidi",
                             "fp_vxzdz", "fp_vximz", "fp_vxvc", "fp_fr", "fp_fi", "fp_c", "fp_cc0", "fp_cc1", "fp_cc2", "fp_cc3", "fp_reserve1", "fp_vxsoft", "fp_vxsqrt",
                             "fp_vxcvi"}) {
        add(name, Kind::Dropped, 0);
    }
    std::sort(cells_.begin(), cells_.end(), [](const Cell& a, const Cell& b) { return a.offset < b.offset; });
}

std::string Translator::mnemonic(std::uint32_t address, std::uint32_t word) const { return read(address, word).mnemonic; }

decompile::sleigh::Instruction Translator::read(std::uint32_t address, std::uint32_t word) const {
    const std::uint8_t bytes[4] = {static_cast<std::uint8_t>(word >> 24), static_cast<std::uint8_t>(word >> 16), static_cast<std::uint8_t>(word >> 8),
                                   static_cast<std::uint8_t>(word)};
    return reader_.at(bytes, sizeof bytes, address, address);
}

const Translator::Cell* Translator::cell_at(std::uint64_t offset) const {
    auto it = std::upper_bound(cells_.begin(), cells_.end(), offset, [](std::uint64_t o, const Cell& c) { return o < c.offset; });
    if (it == cells_.begin()) return nullptr;
    --it;
    return offset < it->offset + it->size ? &*it : nullptr;
}

std::optional<Statements> Translator::instruction(std::uint32_t address, std::uint32_t word, std::uint32_t next_word, const Names& names, std::string* why) const {
    if (word == kDb16cyc) return Statements{"\tPPC_SPIN_HINT();\n", false};   // (or r31,r31,r31 changes nothing; the hint lets the runtime yield)
    const std::uint8_t bytes[4] = {static_cast<std::uint8_t>(word >> 24), static_cast<std::uint8_t>(word >> 16), static_cast<std::uint8_t>(word >> 8),
                                   static_cast<std::uint8_t>(word)};
    const sl::Lifted lifted = reader_.pcode(bytes, sizeof bytes, address, address);
    if (lifted.length == 0) {
        // primary opcode 0 is no PowerPC instruction (a word of data the function's bounds take in, or POWER's attn): nothing to do,
        // as XenonRecomp writes it
        if ((word >> 26) == 0) return Statements{"\t// (no instruction: primary opcode 0)\n", false, false};
        if (why) *why = std::format("no instruction of the description ({:08X})", word);
        return std::nullopt;
    }
    const std::function<const Cell*(std::uint64_t)> cells = [this](std::uint64_t offset) { return cell_at(offset); };
    try {
        const bool flow = std::any_of(lifted.ops.begin(), lifted.ops.end(), [address](const sl::PcodeOp& op) {
            return op.op == Op::Call || op.op == Op::CallInd || op.op == Op::BranchInd || op.op == Op::Return ||
                   ((op.op == Op::Branch || op.op == Op::CBranch) && op.inputs[0].kind != sl::Space::Constant &&
                    op.inputs[0].offset != static_cast<std::uint64_t>(address) + 4);
        });
        if (flow && names.jump) {
            // (the recompiler's ways out change its state -- a switch table taken, the flush mode forgotten -- so they are asked only
            // once the instruction is known to be written)
            Names dry = names;
            dry.jump = dry.call = [](std::uint32_t) { return std::string("\t;\n"); };
            dry.call_indirect = dry.jump_indirect = [](const std::string&) { return std::string("\t;\n"); };
            Writer(reader_, cells, dry, address).write(lifted, next_word);
        }
        Writer writer(reader_, cells, names, address);
        return writer.write(lifted, next_word);
    } catch (const Decline& d) {
        if (why) *why = d.why;
        return std::nullopt;
    }
}

}  // namespace cb::recompile::pcode_emit
