// Numbers and operands: the operators in Microsoft's order, from OR down to a name.
#include <algorithm>
#include <array>
#include <format>

#include "build/masm/assembler.hpp"
#include "build/masm/registers.hpp"

namespace cb::build::own_masm {

namespace {

using Kind = Value::Kind;
using Part = Value::Part;

Value number_value(std::int64_t n) {
    Value v;
    v.number = n;
    return v;
}

// The operators with two sides, the weakest first; NOT stands between AND and the comparisons.
constexpr int kNot = 2, kFactor = 5, kSign = 6;
constexpr std::pair<std::string_view, int> kOperators[] = {{"or", 0},  {"xor", 0}, {"and", 1}, {"eq", 3}, {"ne", 3},  {"lt", 3},  {"le", 3}, {"gt", 3},
                                                           {"ge", 3},  {"+", 4},   {"-", 4},   {"*", 5},  {"/", 5},   {"mod", 5}, {"shl", 5}, {"shr", 5}};

std::optional<std::pair<std::string, int>> operator_at(const Word& w) {
    const std::string_view text = w.kind == Word::Kind::Name ? std::string_view(w.small) : w.kind == Word::Kind::Mark ? std::string_view(w.text) : std::string_view();
    const auto known = std::ranges::find(kOperators, text, &std::pair<std::string_view, int>::first);
    if (text.empty() || known == std::ranges::end(kOperators)) return std::nullopt;
    return std::pair{std::string(text), known->second};
}

constexpr std::string_view kNamedOperators[] = {"offset", "lroffset", "seg", "type", "this", "size", "sizeof", "length", "lengthof", "high", "low", "highword", "lowword",
                                                "short", "mask", "width", "opattr", ".type", "imagerel", "sectionrel"};

std::uint32_t size_of_pointer(Distance d) { return d == Distance::Near16 ? 2 : d == Distance::Far32 ? 6 : 4; }

bool is_place(const Value& v) { return v.kind == Kind::Address; }

// What OPATTR says of an operand.
std::int64_t attributes_of(const Value& v) {
    std::int64_t out = 0;
    if (v.is_unknown) return 0;
    const bool is_code = v.type != nullptr && v.type->kind == Type::Kind::Code;
    const bool is_label = is_place(v) && is_code && !v.is_memory;      // (its place is a number, as it is used in jumps)
    if (is_label) out |= 1 | 4;
    if (is_place(v) && (v.is_memory || (!is_code && v.part == Part::Place))) out |= 2;
    if (v.is_number() || v.kind == Kind::Type) out |= 4;
    if (is_place(v) && !is_label && !v.has_registers() && v.leads_somewhere() && v.part == Part::Place) out |= 8;
    if (v.kind == Kind::Register) out |= 16;
    if (is_place(v) && (v.base == x86asm::R_BP || v.base == x86asm::R_EBP)) out |= 64;
    if (v.external != nullptr) out |= 128;
    return out | 32;
}

}  // namespace

void Assembler::add_register(Value& v, int reg, int scale, bool has_scale) const {
    if (!is_general_register(reg)) throw Fault{2032, ""};
    v.kind = Kind::Address;
    v.is_memory = true;
    const bool is_wide = is_wide_register(reg);
    if (size_of_register(reg) == 1) throw Fault{2031, ""};
    if ((v.base != 0 && is_wide_register(v.base) != is_wide) || (v.index != 0 && is_wide_register(v.index) != is_wide)) throw Fault{2082, ""};
    if (!is_wide) {
        const bool is_base = reg == x86asm::R_BX || reg == x86asm::R_BP, is_index = reg == x86asm::R_SI || reg == x86asm::R_DI;
        if (scale != 1) throw Fault{2083, ""};
        if (!is_base && !is_index) throw Fault{2031, ""};
        int& to = is_base ? v.base : v.index;
        if (to != 0) throw Fault{is_base ? 2029 : 2030, ""};
        to = reg;
        return;
    }
    // (a scale that is written says which the index is, also *1)
    if (has_scale && !settings_.is_for_builds) {
        if (reg == x86asm::R_ESP) throw Fault{2032, ""};
        if (v.index != 0) throw Fault{2030, ""};
        v.index = reg;
        v.scale = scale;
        return;
    }
    if (scale == 1 && v.base == 0) {
        v.base = reg;
    } else if (v.index == 0) {
        v.index = reg;
        v.scale = scale;
        // (of two without a scale MASM takes the second for the base)
        if (scale == 1 && !settings_.is_for_builds) std::swap(v.base, v.index);
        if (v.index == x86asm::R_ESP) {
            if (scale != 1 || v.base == x86asm::R_ESP) throw Fault{2032, ""};
            std::swap(v.base, v.index);
        }
    } else {
        throw Fault{2030, ""};
    }
}

Value Assembler::sum(Value a, const Value& b) const {
    if (a.kind == Kind::Real || b.kind == Kind::Real) throw Fault{2050, ""};
    const auto as_address = [&](const Value& v) {
        if (v.kind != Kind::Register) return v;
        Value out;
        add_register(out, v.reg, v.scale, false);
        return out;
    };
    if (a.kind == Kind::Register || b.kind == Kind::Register) return sum(as_address(a), as_address(b));
    if (a.leads_somewhere() && b.leads_somewhere() && a.part == Part::Place && b.part == Part::Place) throw Fault{2101, ""};
    Value out = std::move(a);
    if (b.leads_somewhere()) {
        out.segment = b.segment;
        out.external = b.external;
        out.group = b.group;
        out.origin = b.origin;
        out.part = b.part;
        out.is_segment_itself = b.is_segment_itself;
    }
    if (is_place(b)) out.kind = Kind::Address;
    if (b.base != 0) add_register(out, b.base, 1, false);
    if (b.index != 0) add_register(out, b.index, b.scale, true);
    out.number += b.number;
    out.is_memory |= b.is_memory;
    out.is_unknown |= b.is_unknown;
    out.is_late |= b.is_late;
    if ((out.type == nullptr || b.has_own_type) && b.type != nullptr && b.kind != Kind::Number) {
        out.type = b.type;
        out.has_own_type = b.has_own_type;
    }
    if (out.symbol == nullptr) out.symbol = b.symbol;
    if (out.frame_register == 0) out.frame_register = b.frame_register;
    if (out.frame_group == nullptr) out.frame_group = b.frame_group;
    if (out.frame_segment == nullptr) out.frame_segment = b.frame_segment;
    out.is_flat |= b.is_flat;
    return out;
}

Value Assembler::combined(const std::string& how, Value a, Value b) {
    const bool is_late = a.is_late || b.is_late;
    const bool is_difference = a.is_difference || b.is_difference || (how == "-" && is_place(a) && is_place(b));
    Value out = joined(how, std::move(a), std::move(b));
    out.is_late = is_late;
    out.is_difference = is_difference && out.is_number();
    return out;
}

Value Assembler::joined(const std::string& how, Value a, Value b) {
    const auto as_number = [](Value& v) {
        if (v.kind == Kind::Type) v = number_value(v.type->size);
    };
    as_number(a);
    as_number(b);
    if (how == "+") return sum(std::move(a), b);
    if (how == "-") {
        if (is_place(b)) {
            if (a.is_unknown || b.is_unknown) {
                Value out = number_value(a.number - b.number);
                out.is_unknown = true;
                return out;
            }
            if (is_place(a) && a.segment == b.segment && a.external == b.external && !b.has_registers()) {
                const bool has_registers = a.has_registers();
                a.number -= b.number;
                if (!has_registers) return number_value(a.number);
                a.segment = nullptr;
                a.external = nullptr;
                return a;
            }
            throw Fault{2025, ""};
        }
        if (!b.is_number()) throw Fault{2032, ""};
        if (a.kind == Kind::Register) return sum(std::move(a), number_value(-b.number));
        a.number -= b.number;
        a.is_unknown |= b.is_unknown;
        return a;
    }
    // bx * 2
    if (how == "*" && (a.kind == Kind::Register) != (b.kind == Kind::Register)) {
        if (b.kind == Kind::Register) std::swap(a, b);
        if (!b.is_number() || !is_wide_register(a.reg) || (b.number != 1 && b.number != 2 && b.number != 4 && b.number != 8)) throw Fault{2083, ""};
        if (a.reg == x86asm::R_ESP && !settings_.is_for_builds) throw Fault{2032, ""};
        Value out;
        out.kind = Kind::Address;
        out.is_memory = true;
        out.index = a.reg;
        out.scale = static_cast<int>(b.number);
        return out;
    }
    const bool is_unknown = a.is_unknown || b.is_unknown;
    if (is_place(a) && is_place(b) && !is_unknown && a.segment == b.segment && a.external == b.external && a.part == b.part && !a.has_registers() && !b.has_registers()) {
        // (two places in one segment can be compared)
    } else if (is_place(a) && how == "and" && b.is_number() && !is_unknown && a.external == nullptr && !a.has_registers()) {
        return number_value(a.number & b.number);
    } else if ((!a.is_number() || !b.is_number()) && !is_unknown) {
        throw Fault{2026, ""};
    }
    const std::int64_t x = a.number, y = b.number;
    const auto low = [](std::int64_t n) { return static_cast<std::int64_t>(static_cast<std::int32_t>(n)); };
    Value out;
    out.is_unknown = is_unknown;
    if (how == "or") out.number = x | y;
    else if (how == "xor") out.number = x ^ y;
    else if (how == "and") out.number = x & y;
    else if (how == "*") out.number = x * y;
    else if (how == "/" || how == "mod") {
        if (y == 0) {
            if (is_unknown) return out;
            throw Fault{2094, ""};
        }
        out.number = how == "/" ? x / y : x % y;
    } else if (how == "shl") out.number = y < 0 || y > 63 ? 0 : static_cast<std::int64_t>(static_cast<std::uint64_t>(x) << y);
    else if (how == "shr") out.number = y < 0 || y > 31 ? 0 : static_cast<std::int64_t>(static_cast<std::uint32_t>(x) >> y);
    else {
        const std::int64_t p = low(x), q = low(y);
        const bool is_true = how == "eq" ? p == q : how == "ne" ? p != q : how == "lt" ? x < y : how == "le" ? x <= y : how == "gt" ? x > y : x >= y;
        out.number = is_true ? -1 : 0;
    }
    return out;
}

Value Assembler::expression(Cursor& c, int level) {
    if (level == kNot) {
        if (!c.take_name("not")) return expression(c, level + 1);
        Value v = expression(c, level);
        if (v.kind == Kind::Type) v = number_value(v.type->size);
        if (!v.is_number() && !v.is_unknown) throw Fault{2026, ""};
        v.number = ~v.number;
        return v;
    }
    if (level > kFactor) {
        if (level == kSign && (c.is_mark("+") || c.is_mark("-"))) {
            const bool is_negative = c.take().text == "-";
            Value v = expression(c, level);
            if (!is_negative) return v;
            if (v.kind == Kind::Type) v = number_value(v.type->size);
            if (v.kind == Kind::Real) {
                v.real = v.real.starts_with('-') ? v.real.substr(1) : "-" + v.real;
                return v;
            }
            if (!v.is_number() && !v.is_unknown) throw Fault{2026, ""};
            v.number = -v.number;
            return v;
        }
        return operand(c);
    }
    Value left = expression(c, level + 1);
    while (const auto next = operator_at(c.peek())) {
        if (next->second != level) break;
        c.take();
        left = combined(next->first, std::move(left), expression(c, level + 1));
    }
    return left;
}

// SHORT, HIGH and the like, OFFSET, then `x PTR y`, `x:y`, and what may follow a name.
Value Assembler::operand(Cursor& c) {
    const Word& w = c.peek();
    if (w.kind == Word::Kind::Name && is_among(kNamedOperators, std::string_view(w.small)) && !no_keywords_.contains(w.small) && !c.is_mark(":", 1)) {
        const std::string name = w.small;
        c.take();
        return operator_value(name, c);
    }
    // byte ptr x
    if (w.kind == Word::Kind::Name && c.is_name("ptr", 1)) {
        const std::string first = w.small;
        if (first == "ptr") throw Fault{2016, ""};
        const Type* const type = take_type(c);
        if (type == nullptr) throw Fault{2006, first};
        c.take();
        Value v = c.is_mark("-") || c.is_mark("+") ? expression(c, kSign) : operand(c);
        if (v.kind == Kind::Type) v = number_value(v.type->size);
        if (v.kind == Kind::Register && v.reg != 0) {
            if (type->size != size_of_register(v.reg)) throw Fault{2136, ""};
            v.type = type;
            return v;
        }
        v.type = type;
        v.has_own_type = true;
        return v;
    }
    Value left = primary(c);
    for (;;) {
        if (c.take_mark(":")) {
            left = with_segment(left, operand(c));
        } else if (c.is_mark("[") || c.is_mark("(")) {
            if (c.is_mark("(") && left.kind == Kind::Number) break;
            left = sum(std::move(left), primary(c));
        } else if (c.is_mark(".")) {
            c.take();
            left = field_of(std::move(left), c);
        } else if (c.peek().kind == Word::Kind::Name && c.peek().small.starts_with('.') && c.peek().small.size() > 1) {
            left = field_of(std::move(left), c);
        } else {
            break;
        }
    }
    return left;
}

Value Assembler::with_segment(const Value& frame, Value v) {
    if (v.kind == Kind::Number) v.kind = Kind::Address;     // es:12h
    if (v.kind == Kind::Type) {
        v = number_value(v.type->size);
        v.kind = Kind::Address;
    }
    if (!is_place(v)) throw Fault{2151, ""};
    if (frame.kind == Kind::Register) {
        if (!is_segment_register(frame.reg)) throw Fault{2074, ""};
        v.frame_register = frame.reg;
        if (v.type == nullptr || v.type->kind != Type::Kind::Code) v.is_memory = true;
        return v;
    }
    if (frame.is_flat) {
        v.is_flat = true;
        return v;
    }
    if (frame.group != nullptr) v.frame_group = frame.group;
    else if (frame.is_segment_itself) v.frame_segment = frame.segment;
    else if (!frame.is_unknown) throw Fault{2151, ""};
    return v;
}

Value Assembler::field_of(Value left, Cursor& c) {
    const Word w = c.take();
    if (w.kind == Word::Kind::Number) {     // [bx].4
        const auto n = number_of(w.text, radix_);
        if (!n) throw Fault{2048, w.text};
        return sum(std::move(left), number_value(*n));
    }
    if (c.is_mark("(") && w.kind == Word::Kind::End) throw Fault{2008, ""};
    if (w.kind == Word::Kind::Mark && w.text == "(") {      // [bx].(x)
        --c.at;
        return sum(std::move(left), primary(c));
    }
    if (w.kind != Word::Kind::Name) throw Fault{2008, w.text};
    const std::string name = w.text.substr(w.text.starts_with('.') ? 1 : 0);

    const std::function<const Field*(const Type&, std::uint32_t&)> find_field = [&](const Type& in, std::uint32_t& at) -> const Field* {
        for (const Field& f : in.fields) {
            if (!f.name.empty() && is_same(f.name, name)) {
                at += f.offset;
                return &f;
            }
            if (!f.is_group) continue;
            std::uint32_t inner = f.offset;
            if (const Field* const found = find_field(*f.type, inner)) {
                at += inner;
                return found;
            }
        }
        return nullptr;
    };
    const auto taken = [&](const Field& f, std::uint32_t at) {
        if (left.kind == Kind::Type) {      // POINT.y
            Value v = number_value(at);
            v.type = f.type;
            return v;
        }
        if (left.kind == Kind::Register) {
            const int reg = left.reg;
            left = Value{};
            add_register(left, reg, 1, false);
        }
        if (left.kind == Kind::Number) left.kind = Kind::Address;
        left.number += at;
        left.type = f.type;
        left.has_own_type = false;
        left.is_memory = true;
        return left;
    };
    // The structure it is known to be, or the one a register was said to point to.
    const Type* in = left.type;
    if (in == nullptr || !in->is_structure()) {
        const int reg = left.kind == Kind::Register ? left.reg : left.base;
        if (const auto known = assumed_types_.find(reg); reg != 0 && known != assumed_types_.end() && known->second != nullptr) in = known->second;
    }
    if (in != nullptr && in->is_structure()) {
        std::uint32_t at = 0;
        if (const Field* const f = find_field(*in, at)) return taken(*f, at);
    }
    // [bx].POINT.y
    if (const Type* const type = type_named(name, true)) {
        if (left.kind == Kind::Register) {
            const int reg = left.reg;
            left = Value{};
            add_register(left, reg, 1, false);
        }
        left.type = type;
        return left;
    }
    // A field of any structure (OPTION OLDSTRUCTS, and what MASM 5 allowed).
    for (const auto& type : types_) {
        if (!has_old_structures_ || !type->is_structure()) continue;
        std::uint32_t at = 0;
        if (const Field* const f = find_field(*type, at)) return taken(*f, at);
    }
    if (Symbol* const s = find_defined(name); s != nullptr && s->kind == Symbol::Kind::Number) return sum(std::move(left), number_value(s->value));
    if (pass_ == 1) {
        left.is_unknown = true;
        return left;
    }
    throw Fault{2006, w.text};
}

Value Assembler::primary(Cursor& c) {
    const Word w = c.take();
    switch (w.kind) {
    case Word::Kind::Number: {
        const auto n = number_of(w.text, radix_);
        if (!n) throw Fault{2048, w.text};
        return number_value(*n);
    }
    case Word::Kind::Real: {
        Value v;
        v.kind = Kind::Real;
        v.real = w.text;
        return v;
    }
    case Word::Kind::Text: {
        if (w.text.empty()) throw Fault{2047, ""};
        if (w.text.size() > 8) throw Fault{2084, ""};
        std::uint64_t n = 0;
        for (const char ch : w.text) n = n << 8 | static_cast<unsigned char>(ch);
        return number_value(static_cast<std::int64_t>(n));
    }
    case Word::Kind::Mark:
        if (w.text == "(") {
            Value v = expression(c);
            if (!c.take_mark(")")) throw Fault{2157, ""};
            return v;
        }
        if (w.text == "[") {
            Value v = expression(c);
            if (!c.take_mark("]")) throw Fault{2008, c.peek().text};
            if (v.kind == Kind::Register) return sum(std::move(v), number_value(0));
            if (v.kind == Kind::Type) v = number_value(v.type->size);
            if (is_place(v) && v.part == Part::Place) v.is_memory = true;
            if (is_place(v) && v.part == Part::Offset) {        // [offset x]
                v.part = Part::Place;
                v.is_memory = true;
            }
            return v;
        }
        throw Fault{2008, w.text};
    case Word::Kind::Name: return named(w, c);
    case Word::Kind::End: break;
    }
    throw Fault{2008, ""};
}

Value Assembler::named(const Word& w, Cursor& c) {
    if (w.text == "$") {
        Value v;
        v.kind = Kind::Address;
        v.segment = &here();
        v.number = v.origin = v.segment->at;
        static const Type kHere{.kind = Type::Kind::Code, .name = "near"};
        v.type = &kHere;
        return v;
    }
    if (w.text == "?") throw Fault{2009, ""};
    if (!no_keywords_.contains(w.small)) {
        if (const int reg = register_named(w.small)) {
            Value v;
            v.kind = Kind::Register;
            v.reg = reg;
            if (w.small == "st" && c.is_mark("(")) {
                c.take();
                const std::int64_t n = number(c);
                if (n < 0 || n > 7) throw Fault{2070, ""};
                if (!c.take_mark(")")) throw Fault{2157, ""};
                v.reg = x86asm::R_ST0 + static_cast<int>(n);
            }
            return v;
        }
        if (w.small == "flat") {
            Value v;
            v.kind = Kind::Address;
            v.is_flat = true;
            return v;
        }
        if (w.small == "@f" || w.small == "@b") {
            const int number = w.small == "@f" ? unnamed_ + 1 : unnamed_;
            return named(Word{Word::Kind::Name, "@@" + std::to_string(number), "@@" + std::to_string(number)}, c);
        }
    }
    --c.at;
    if (w.small == "ptr" && !no_keywords_.contains(w.small)) throw Fault{2016, ""};      // (of what size?)
    if (Symbol* const s = find(w.text); s == nullptr || s->kind == Symbol::Kind::None || s->kind == Symbol::Kind::Type) {
        if (const Type* const type = take_type(c)) {
            Value v;
            v.kind = Kind::Type;
            v.type = type;
            return v;
        }
    }
    c.take();
    Symbol* const s = find(w.text);
    if (s != nullptr && s->kind != Symbol::Kind::None && (s->pass == pass_ || s->pass == pass_ - 1)) {
        if (s->is_soft) use_external(*s);
        Value v;
        v.symbol = s;
        v.is_late = s->kind == Symbol::Kind::Label && s->pass != pass_;
        v.type = s->type;
        switch (s->kind) {
        case Symbol::Kind::Number:
            v.number = s->value;
            v.type = nullptr;
            v.is_difference = s->is_difference;
            // (one that changes says what it was made last)
            if (s->is_changeable && s->pass != pass_ && pass_ == 1) v.is_unknown = true;
            return v;
        case Symbol::Kind::Label:
            v.kind = Kind::Address;
            v.segment = s->segment;
            v.number = v.origin = s->value;
            v.is_memory = s->type != nullptr && s->type->kind != Type::Kind::Code;
            return v;
        case Symbol::Kind::External:
        case Symbol::Kind::Common:
            if (s->type == nullptr) {       // EXTERN x:ABS
                v.external = s;
                v.kind = Kind::Address;
                v.part = Part::Offset;
                return v;
            }
            v.kind = Kind::Address;
            v.external = s;
            v.is_memory = s->type->kind != Type::Kind::Code;
            return v;
        case Symbol::Kind::Segment:
            v.kind = Kind::Address;
            v.part = Part::Frame;
            v.segment = s->segment;
            v.is_segment_itself = true;
            return v;
        case Symbol::Kind::Group:
            v.kind = Kind::Address;
            v.is_flat = s->group->is_flat;
            if (!v.is_flat) {
                v.part = Part::Frame;
                v.group = s->group;
            }
            return v;
        case Symbol::Kind::Local:
            v.kind = Kind::Address;
            v.number = s->value;
            v.is_memory = true;
            v.base = is_wide() ? x86asm::R_EBP : x86asm::R_BP;
            return v;
        case Symbol::Kind::Text: {          // (a text that was not to be put in: in EQU's own line)
            Cursor inside{words_of(s->text)};
            return expression(inside);
        }
        default: break;
        }
        throw Fault{2148, w.text};
    }
    if (has_old_structures_)                // a field's name alone is how far it stands from the start
        for (const auto& type : types_)
            for (const Field& f : type->fields) {
                if (!type->is_structure() || !is_same(f.name, w.text)) continue;
                Value v;
                v.number = f.offset;
                v.type = f.type;
                return v;
            }
    if (pass_ > 1) throw Fault{2006, w.text};
    Value v;
    v.kind = Kind::Address;
    v.is_unknown = true;
    v.segment = segment_;
    v.number = segment_ != nullptr ? segment_->at : 0;
    return v;
}

Value Assembler::operator_value(const std::string& name, Cursor& c) {
    const auto place_of = [&](Value v) {
        if (v.kind == Kind::Register) throw Fault{2098, ""};
        return v;
    };
    if (name == "short") {
        Value v = operand(c);
        v.is_short = true;
        return v;
    }
    if (name == "this") {
        const Type* const type = take_type(c);
        if (type == nullptr) throw Fault{2008, c.peek().text};
        Value v;
        v.kind = Kind::Address;
        v.segment = &here();
        v.number = v.origin = v.segment->at;
        v.type = type;
        v.is_memory = type->kind != Type::Kind::Code;
        return v;
    }
    if (name == "mask" || name == "width") {
        const Word w = c.take();
        for (const auto& type : types_) {
            if (type->kind != Type::Kind::Record) continue;
            if (is_same(type->name, w.text)) {
                unsigned bits = 0;
                std::int64_t all = 0;
                for (const Field& f : type->fields) {
                    bits += f.width;
                    all |= ((std::int64_t{1} << f.width) - 1) << f.shift;
                }
                return number_value(name == "width" ? bits : all);
            }
            for (const Field& f : type->fields)
                if (is_same(f.name, w.text)) return number_value(name == "width" ? f.width : ((std::int64_t{1} << f.width) - 1) << f.shift);
        }
        if (pass_ > 1) throw Fault{2006, w.text};
        Value v;
        v.is_unknown = true;
        return v;
    }
    if (name == "type" || name == "size" || name == "sizeof" || name == "length" || name == "lengthof") {
        const Value v = operand(c);
        if (v.is_unknown) {
            Value out;
            out.is_unknown = true;
            return out;
        }
        const bool is_of_code = is_place(v) && v.type != nullptr && v.type->kind == Type::Kind::Code;
        if (is_of_code && name.ends_with("of")) throw Fault{2143, ""};
        if (name == "type" || (name == "size" && is_of_code)) {        // (the size of a place of code is how far away it is)
            if (v.kind == Kind::Register) return number_value(size_of_register(v.reg));
            if (v.is_number() || v.type == nullptr) return number_value(0);
            if (v.type->kind == Type::Kind::Code) {
                const bool is_far_place = is_far(v.type->distance);
                const bool is_wide_place = v.type->distance == Distance::None ? is_wide() : own_masm::is_wide(v.type->distance);
                return number_value((is_far_place ? (is_wide_place ? 0xFF06 : 0xFF05) : is_wide_place ? 0xFF04 : 0xFF02));
            }
            return number_value(v.type->size);
        }
        if (v.kind == Kind::Type) return number_value(name.starts_with("size") ? v.type->size : 1);
        if (v.kind == Kind::Register) {
            if (name != "sizeof") throw Fault{2098, ""};
            return number_value(size_of_register(v.reg));
        }
        if (v.type == nullptr) throw Fault{v.has_registers() ? 2081 : 2009, ""};
        const Symbol* const s = v.symbol;
        const bool is_whole = s != nullptr && s->type == v.type && !v.has_own_type;
        // (the old two know of the first repetition only)
        const std::uint32_t count = is_whole ? (name == "length" ? std::max(s->first_count, 1u) : s->count) : 1;
        if (name.starts_with("length")) return number_value(count);
        if (name == "size") return number_value(static_cast<std::int64_t>(is_whole ? std::max(s->first_count, 1u) : 1) * v.type->size);
        return number_value(static_cast<std::int64_t>(count) * v.type->size);
    }
    if (name == "opattr" || name == ".type") {
        if (c.is_end()) return number_value(0);
        Value out;
        try {
            const Value v = expression(c);
            out.number = attributes_of(v) & (name == ".type" ? 0xFF : 0xFFFF);
            out.is_unknown = v.is_unknown;
        } catch (const Fault&) {
            c.at = c.words.size() - 1;
        }
        return out;
    }

    // HIGH and LOW are weaker than OFFSET and SEG, which take a whole operand with its segment.
    Value v = place_of(operand(c));
    if (v.kind == Kind::Type) v = number_value(v.type->size);
    if (v.kind == Kind::Real) throw Fault{2050, ""};
    if (name == "offset" || name == "lroffset" || name == "imagerel" || name == "sectionrel") {
        if (v.has_registers()) throw Fault{2098, ""};
        if (v.is_number()) return v;
        v.part = Part::Offset;
        v.is_memory = false;
        v.type = nullptr;
        return v;
    }
    if (name == "seg") {
        if (v.is_number()) throw Fault{2098, ""};
        v.part = Part::Frame;
        v.number = 0;
        v.is_memory = false;
        v.type = nullptr;
        return v;
    }
    const auto of_number = [&](std::int64_t n) {
        return name == "low" ? n & 0xFF : name == "high" ? n >> 8 & 0xFF : name == "lowword" ? n & 0xFFFF : n >> 16 & 0xFFFF;
    };
    if (v.is_number()) {
        v.number = of_number(v.number);
        return v;
    }
    if (v.is_memory && v.has_registers()) throw Fault{2105, ""};
    v.part = name == "low" ? Part::Low : name == "high" ? Part::High : name == "lowword" ? Part::LowWord : Part::HighWord;
    v.is_memory = false;
    v.type = nullptr;
    return v;
}

std::int64_t Assembler::number(Cursor& c) {
    Value v = expression(c);
    if (v.kind == Kind::Type) return v.type->size;
    if (v.is_unknown) {
        if (pass_ > 1) throw Fault{2026, ""};
        return v.is_number() ? v.number : 0;
    }
    if (!v.is_number()) throw Fault{v.leads_somewhere() ? 2026 : 2026, ""};
    return v.number;
}

std::int64_t Assembler::number_in(std::string_view text) {
    Cursor c{words_of(text)};
    const std::int64_t n = number(c);
    if (!c.is_end()) throw Fault{2008, c.peek().text};
    return n;
}

const Type* Assembler::pointer_to(const Type* target, Distance distance) {
    const Type*& known = pointers_[{target, distance}];
    if (known == nullptr) {
        auto type = std::make_unique<Type>();
        type->kind = Type::Kind::Pointer;
        type->target = target;
        type->distance = distance;
        type->size = size_of_pointer(distance);
        known = type.get();
        types_.push_back(std::move(type));
    }
    return known;
}

const Type* Assembler::type_named(std::string_view name, bool late_too) const {
    const std::string small = in_small(name);
    if (!no_keywords_.contains(small))
        if (const auto basic = basic_types_.find(small); basic != basic_types_.end()) return basic->second;
    const auto known = symbols_.find(key(name));
    if (known == symbols_.end() || known->second->kind != Symbol::Kind::Type || known->second->pass < pass_ - (late_too ? 1 : 0)) return nullptr;
    return known->second->type;
}

// BYTE, a structure's name, NEAR, or [FAR] PTR [type] as in TYPEDEF and in parameters.
const Type* Assembler::take_type(Cursor& c) {
    const std::size_t start = c.at;
    Distance distance = Distance::None;
    if (c.peek().kind != Word::Kind::Name) return nullptr;
    if (c.is_name("ptr") || (takes_distance(c, distance) && c.is_name("ptr") && c.peek(1).kind == Word::Kind::Name && type_named(c.peek(1).text) != nullptr) ||
        (distance != Distance::None && c.is_name("ptr") && (c.is_mark(",", 1) || c.peek(1).kind == Word::Kind::End))) {
        c.take();
        const Type* target = nullptr;
        std::string later;                  // the name of a type that comes further down
        if (c.peek().kind == Word::Kind::Name) {
            target = take_type(c);
            if (target == nullptr && c.peek().small != "proto") {
                later = c.take().text;
                target = type_named(later, true);
                if (target == nullptr && pass_ > 1) throw Fault{2006, later};
            }
        }
        if (distance == Distance::None) {
            const bool is_far_data = model_ == Model::Compact || model_ == Model::Large || model_ == Model::Huge;
            distance = is_wide() ? Distance::Near32 : is_far_data ? Distance::Far16 : Distance::Near16;
            if (target != nullptr && target->kind == Type::Kind::Procedure) distance = target->prototype.distance != Distance::None ? target->prototype.distance : usual_distance();
        }
        if (!later.empty()) {
            types_.push_back(std::make_unique<Type>(Type{.kind = Type::Kind::Pointer, .size = size_of_pointer(distance), .target = target, .distance = distance}));
            later_targets_.emplace_back(types_.back().get(), later);
            return types_.back().get();
        }
        return pointer_to(target, distance);
    }
    if (c.at != start) {        // NEAR, FAR
        c.at = start;
        const std::string small = c.take().small;
        const auto known = basic_types_.find(small);
        return known != basic_types_.end() ? known->second : nullptr;
    }
    const Type* const type = type_named(c.peek().text);
    if (type != nullptr) c.take();
    return type;
}

}  // namespace cb::build::own_masm
