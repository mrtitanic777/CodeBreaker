// decompile/engine/sleigh_detail.hh -- an instruction's detail made from that of one read before with other numbers in it.
//
// Reader::detail() reads the runtime's parse tree and p-code. Two instructions of one shape (sleigh_compiled.hh) differ only in their
// numbers, so their details do too: the registers, the kinds of the operands and the places of the fields are the same. DetailShape
// keeps one, with a rule for each number in it. The rules are not known beforehand: the runtime reads the instruction several times
// with other values in the bytes that did not decide its shape, and a rule is one that gives the runtime's number each time. A
// detail that no rules give exactly has none, and is read by the runtime each time.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "decompile/engine/sleigh_reader.hh"

namespace cb::decompile::sleigh {

inline std::uint64_t cut_to(std::uint64_t value, unsigned bytes) { return bytes > 0 && bytes < 8 ? value & ((std::uint64_t{1} << (8 * bytes)) - 1) : value; }

// A 1- or 2-byte displacement the description prints unsigned (16-bit code's [BP + 0xff62]) is the field's signed value; an absolute
// address ([0xfffe]) stays as it is.
inline void sign_displacement(MemoryParts& m, const std::vector<Field>& fields) {
    if (m.base.empty() && m.index.empty()) return;
    for (const Field& f : fields) {
        if (!f.address || f.size > 2) continue;
        const std::uint64_t mask = (std::uint64_t{1} << (8 * f.size)) - 1;
        if (static_cast<std::uint64_t>(m.displacement) == (static_cast<std::uint64_t>(f.value) & mask) && (static_cast<std::uint64_t>(f.value) & (mask ^ (mask >> 1))) != 0)
            m.displacement = f.size == 1 ? static_cast<std::int8_t>(f.value) : static_cast<std::int16_t>(f.value);
    }
}

inline bool same(const Operand& a, const Operand& b) {
    return a.kind == b.kind && a.text == b.text && a.size == b.size && a.reg == b.reg && a.at == b.at && a.value == b.value && a.read == b.read && a.written == b.written &&
           a.memory.segment == b.memory.segment && a.memory.base == b.memory.base && a.memory.index == b.memory.index && a.memory.scale == b.memory.scale && a.memory.displacement == b.memory.displacement;
}
inline bool same(const Field& a, const Field& b) { return a.offset == b.offset && a.size == b.size && a.value == b.value && a.address == b.address; }
inline bool same(const RegisterUse& a, const RegisterUse& b) { return a.name == b.name && a.at == b.at; }
inline bool same(const Instruction& a, const Instruction& b) {
    return a.address == b.address && a.length == b.length && a.mnemonic == b.mnemonic && a.operands == b.operands && a.flow == b.flow && a.target == b.target;
}
template <class T>
bool same(const std::vector<T>& a, const std::vector<T>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const T& x, const T& y) { return same(x, y); });
}
inline bool same(const Detail& a, const Detail& b) {
    return same(a.instruction, b.instruction) && same(a.operands, b.operands) && same(a.reads, b.reads) && same(a.writes, b.writes) && same(a.fields, b.fields);
}

class DetailShape {
public:
    struct Sample {
        Detail detail;
        const std::uint8_t* code = nullptr;   // (used by learn() only)
    };

    // The rules that give every sample's detail (all of one shape); false when there are none.
    bool learn(const std::vector<Sample>& samples) {
        kept_ = samples.front().detail;
        places_.assign(kept_.operands.size(), {});
        reads_.assign(kept_.fields.size(), {});
        for (const Sample& s : samples)
            if (s.detail.fields.size() != reads_.size() || s.detail.operands.size() != places_.size()) return false;
        if (!place_operands()) return false;
        const auto each = [&](auto&& holds) { return std::all_of(samples.begin(), samples.end(), holds); };
        for (std::size_t k = 0; k < reads_.size(); ++k) {
            const Field& f = kept_.fields[k];
            bool found = false;
            for (int way = 0; way < 5 && !found; ++way) {
                const FieldRead read{(way & 1) != 0, (way & 2) != 0, way == 4};
                found = each([&](const Sample& s) { return s.detail.fields[k].value == field_value(read, f, s.code); });
                if (found) reads_[k] = read;
            }
            if (!found) return false;
        }
        for (std::size_t k = 0; k < places_.size(); ++k) {
            if (kept_.operands[k].kind != OperandKind::Immediate) continue;
            bool found = false;
            for (int way = Place::Printed; way <= Place::Fixed && !found; ++way) {
                const std::size_t choices = way == Place::OfField ? reads_.size() : 1;
                for (std::size_t field = 0; field < choices && !found; ++field) {
                    places_[k].way = static_cast<typename Place::Way>(way);
                    places_[k].field = field;
                    found = each([&](const Sample& s) { return s.detail.operands[k].value == immediate(k, s.detail.operands[k].text, s.detail.fields); });
                }
            }
            if (!found) return false;
            places_[k].cut_seen = std::any_of(samples.begin(), samples.end(), [&](const Sample& s) { return is_cut(printed(s.detail.operands[k].text), s.detail.operands[k].size); });
        }
        return each([&](const Sample& s) {   // (all of it, not only the numbers)
            Detail made;
            made.instruction = s.detail.instruction;
            return make(made, s.code) && same(made, s.detail);
        });
    }

    // The detail of `d.instruction`, whose bytes `code` begins with. False when its text is not as the shape's (nothing is made of it).
    bool make(Detail& d, const std::uint8_t* code) const {
        d.reads = kept_.reads;
        d.writes = kept_.writes;
        d.fields = kept_.fields;
        d.operands = kept_.operands;
        for (std::size_t k = 0; k < reads_.size(); ++k) d.fields[k].value = field_value(reads_[k], d.fields[k], code);
        const std::string_view text = d.instruction.operands;
        std::size_t at = 0;
        unsigned commas = 0;
        for (std::size_t k = 0; k < places_.size(); ++k) {
            const Place& p = places_[k];
            for (; commas < p.commas_before; ++commas) {
                at = text.find(',', at);
                if (at == std::string_view::npos) return false;
                ++at;
            }
            std::size_t end = at;
            for (unsigned inside = 0;; ++inside) {
                end = std::min(text.find(',', end), text.size());
                if (inside == p.commas_inside) break;
                if (end == text.size()) return false;
                ++end;
            }
            std::string_view part = text.substr(at, end - at);
            const std::size_t from = part.find_first_not_of(' ');
            if (from == std::string_view::npos) return false;
            part = part.substr(from, part.find_last_not_of(' ') - from + 1);
            Operand& o = d.operands[k];
            o.text.assign(part);
            if (o.kind == OperandKind::Immediate) {
                // (a number wider than the operand, as a jump's to before address 0 is: the rules for it differ, and no sample said which holds)
                if ((p.way == Place::Printed || p.way == Place::PrintedCut) && !p.cut_seen && is_cut(printed(part), o.size)) return false;
                o.value = immediate(k, part, d.fields);
            } else if (o.kind == OperandKind::Memory) {
                o.memory.displacement = displacement(part);
                sign_displacement(o.memory, d.fields);
            }
        }
        return true;
    }

private:
    struct FieldRead {
        bool negative = false, big = false, fixed = false;
    };
    struct Place {   // an operand's: where it is in the text, between which commas, and how its value is made
        enum Way : int { Printed, PrintedCut, OfField, Fixed };
        unsigned commas_before = 0, commas_inside = 0;
        Way way = Printed;
        std::size_t field = 0;
        bool cut_seen = false;   // (a sample's printed number did not fit the operand's size)
    };

    static std::int64_t field_value(const FieldRead& r, const Field& f, const std::uint8_t* code) {
        if (r.fixed || f.size == 0 || f.size > 8) return f.value;
        std::uint64_t raw = 0;
        for (unsigned i = 0; i < f.size; ++i) raw |= static_cast<std::uint64_t>(code[f.offset + i]) << (8 * (r.big ? f.size - 1 - i : i));
        const unsigned up = 64 - 8 * f.size;
        return r.negative ? static_cast<std::int64_t>(raw << up) >> up : static_cast<std::int64_t>(raw);
    }

    static std::uint64_t digits(std::string_view text) {   // "0x1f" or "31", up to the first character that is no digit
        std::uint64_t v = 0;
        if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
            for (const char c : text.substr(2)) {
                const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (digit < 0) break;
                v = v << 4 | static_cast<std::uint64_t>(digit);
            }
        } else {
            for (const char c : text) {
                if (c < '0' || c > '9') break;
                v = v * 10 + static_cast<std::uint64_t>(c - '0');
            }
        }
        return v;
    }

    static std::uint64_t printed(std::string_view text) {
        const bool minus = !text.empty() && text[0] == '-';
        const std::uint64_t v = digits(text.substr(minus ? 1 : 0));
        return minus ? 0 - v : v;
    }
    static bool is_cut(std::uint64_t value, unsigned bytes) { return cut_to(value, bytes) != value; }

    std::uint64_t immediate(std::size_t k, std::string_view text, const std::vector<Field>& fields) const {
        const Operand& o = kept_.operands[k];
        switch (places_[k].way) {
            case Place::Fixed: return o.value;
            case Place::OfField: return cut_to(static_cast<std::uint64_t>(fields[places_[k].field].value), o.size);
            default: return places_[k].way == Place::PrintedCut ? cut_to(printed(text), o.size) : printed(text);
        }
    }

    // The numbers of an address's text, added: "[EBP + -0x8]", "[EBX + ESI*0x4 + 0x10]" (a number after '*' is the scale).
    static std::int64_t displacement(std::string_view text) {
        const std::size_t open = text.find('['), close = text.rfind(']');
        if (open == std::string_view::npos || close == std::string_view::npos || close < open) return 0;
        const std::string_view inner = text.substr(open + 1, close - open - 1);
        std::uint64_t sum = 0;
        bool minus = false;
        for (std::size_t at = 0; at < inner.size();) {
            const std::size_t end = std::min(inner.find(' ', at), inner.size());
            std::string_view word = inner.substr(at, end - at);
            at = end + 1;
            if (word == "+" || word == "-") {
                minus = word == "-";
                continue;
            }
            bool less = minus;
            if (!word.empty() && word[0] == '-') less = !less, word.remove_prefix(1);
            if (word.size() > 1 && word[0] == '0' && (word[1] == 'x' || word[1] == 'X')) sum += less ? 0 - digits(word) : digits(word);
        }
        return static_cast<std::int64_t>(sum);
    }

    // Where each operand of kept_ is in its text.
    bool place_operands() {
        const std::string_view text = kept_.instruction.operands;
        std::size_t from = 0;
        for (std::size_t k = 0; k < places_.size(); ++k) {
            const std::string& part = kept_.operands[k].text;
            const std::size_t at = text.find(part, from);
            if (at == std::string_view::npos) return false;
            places_[k].commas_before = static_cast<unsigned>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), ','));
            places_[k].commas_inside = static_cast<unsigned>(std::count(part.begin(), part.end(), ','));
            from = at + part.size();
        }
        return true;
    }

    Detail kept_;
    std::vector<Place> places_;
    std::vector<FieldRead> reads_;
};

}  // namespace cb::decompile::sleigh
