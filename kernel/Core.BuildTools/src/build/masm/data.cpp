// Data: values, repetitions, texts, structures and records.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <iterator>
#include <set>
#include <utility>

#include "build/masm/assembler.hpp"
#include "build/masm/instructions.hpp"

namespace cb::build::own_masm {

namespace {

using Kind = Value::Kind;
using Part = Value::Part;

// `10 dup (`: where the word stands, at the outside of every bracket and quote; npos when there is none.
std::size_t find_dup(std::string_view text) {
    int depth = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '"' || c == '\'') i = end_of_quoted(text, i) - 1;
        else if (c == '(' || c == '<' || c == '{') ++depth;
        else if (c == ')' || c == '>' || c == '}') --depth;
        else if (depth == 0 && starts_name(c)) {
            const std::size_t start = i;
            while (i < text.size() && is_in_name(text[i])) ++i;
            if (same_name(text.substr(start, i - start), "dup")) return start;
            --i;
        } else if (c >= '0' && c <= '9') {
            while (i < text.size() && is_in_name(text[i])) ++i;
            --i;
        }
    }
    return std::string_view::npos;
}

// The parts of a list, at the commas outside every bracket.
std::vector<std::string_view> parts_of(std::string_view list) {
    std::vector<std::string_view> out;
    int depth = 0;
    std::size_t from = 0;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const char c = list[i];
        if (c == '"' || c == '\'') i = end_of_quoted(list, i) - 1;
        else if (c == '(' || c == '<' || c == '{' || c == '[') ++depth;
        else if (c == ')' || c == '>' || c == '}' || c == ']') --depth;
        else if (c == ',' && depth == 0) {
            out.push_back(trimmed(list.substr(from, i - from)));
            from = i + 1;
        }
    }
    out.push_back(trimmed(list.substr(from)));
    return out;
}

bool is_quoted_whole(std::string_view text) { return text.size() >= 2 && (text[0] == '"' || text[0] == '\'') && end_of_quoted(text, 0) == text.size(); }

std::string unquoted(std::string_view text) {
    std::string out;
    for (std::size_t i = 1; i + 1 < text.size(); ++i) {
        out += text[i];
        if (text[i] == text[0]) ++i;
    }
    return out;
}

bool is_bracketed(std::string_view text) { return text.size() >= 2 && ((text.front() == '<' && text.back() == '>') || (text.front() == '{' && text.back() == '}')); }

}  // namespace

void Assembler::put_bytes(std::span<const std::uint8_t> bytes, bool is_number) {
    if (bytes.empty()) return;
    Segment& s = here();
    const std::size_t end = std::size_t{s.at} + bytes.size();
    if (is_beyond(s, end)) throw Fault{2103, s.name};
    // (ORG below 0 ends here: in a pass whose jumps are still short, `org $ - 5` can go there for a while)
    if (end > kMostBytes) throw Fault{1004, ""};
    if (s.bytes.size() < end) {
        s.bytes.resize(end);
        s.is_written.resize(end);
        s.is_instruction.resize(end);
    }
    if (open_piece_ && (open_piece_->segment != &s || open_piece_->end != s.at)) end_piece();
    if (open_data_ && (in_instruction_ || open_data_->segment != &s || open_data_->end != s.at)) end_data();
    for (std::uint32_t at = s.at; at < end;) {
        if (!open_piece_) open_piece_ = {&s, at, at};
        if (!in_instruction_ && !open_data_) open_data_ = {&s, at, at, true};
        const std::uint32_t stop = std::min(static_cast<std::uint32_t>(end), open_piece_->start + kLongestPiece);
        open_piece_->end = at = stop;
        if (open_data_) open_data_->end = stop;
        if (at - open_piece_->start == kLongestPiece) {
            end_piece();
            end_data();
        }
    }
    if (listing_) {
        listing_->place(s.at, s.is_32);
        if (is_number) listing_->number(s.at, bytes);
        else listing_->bytes(s.at, bytes, in_instruction_);
    }
    if (const auto from = s.is_written.begin() + s.at; std::find(from, from + static_cast<std::ptrdiff_t>(bytes.size()), true) != from + static_cast<std::ptrdiff_t>(bytes.size())) {
        // (what is written last stands: a place the linker was to fill in there is none any more)
        s.is_written_twice = true;
        std::erase_if(s.fixups, [&](const Fixup& f) { return f.at < end && f.at + f.width() > s.at; });
    }
    std::ranges::copy(bytes, s.bytes.begin() + s.at);
    std::fill_n(s.is_written.begin() + s.at, bytes.size(), true);
    std::fill_n(s.is_instruction.begin() + s.at, bytes.size(), in_instruction_);
    if (settings_.has_lines && source_ != nullptr && settings_.is_for_builds && s.line_seen != source_->line) {
        s.lines.push_back({s.at, source_->line});
        s.line_seen = source_->line;
    }
    if (settings_.has_lines && source_ != nullptr && !settings_.is_for_builds && in_instruction_) {
        code_goes_on(s.at);
        const Source& from = file_source();
        const Segment::Line now = is_before_first_ ? Segment::Line{s.at, procedure_->line, procedure_->file} : Segment::Line{s.at, from.line, from.file};
        if (s.lines.empty() || s.lines.back().line != now.line || s.lines.back().file != now.file) s.lines.push_back(now);
    }
    s.at = static_cast<std::uint32_t>(end);
    s.size = std::max(s.size, s.at);
}

std::vector<Assembler::Piece> Assembler::pieces_to_write() const {
    std::vector<Piece> out;
    std::set<const Segment*> done;
    for (const Piece& p : pieces_) {
        if (p.is_data_place || !p.segment->is_written_twice) {
            out.push_back(p);
            continue;
        }
        if (!done.insert(p.segment).second) continue;
        // All of this segment at once, in the order of the places.
        std::vector<Piece> own;
        std::ranges::copy_if(pieces_, std::back_inserter(own), [&](const Piece& other) { return other.segment == p.segment && !other.is_data_place; });
        std::ranges::sort(own, {}, &Piece::start);
        std::vector<Fixup> fixups = p.segment->fixups;
        std::ranges::sort(fixups, {}, &Fixup::at);
        for (std::size_t i = 0; i < own.size();) {
            std::uint32_t start = own[i].start, end = own[i].end;
            for (++i; i < own.size() && own[i].start <= end; ++i) end = std::max(end, own[i].end);
            while (start < end) {
                std::uint32_t cut = std::min(end, start + kLongestPiece);
                const auto behind = std::ranges::lower_bound(fixups, cut, {}, &Fixup::at);
                if (behind != fixups.begin() && std::prev(behind)->at > start && std::prev(behind)->at + std::prev(behind)->width() > cut) cut = std::prev(behind)->at;
                out.push_back({p.segment, start, cut});
                start = cut;
            }
        }
    }
    return out;
}

// The file that is read, with its line: not the macro.
const Assembler::Source& Assembler::file_source() const {
    const Source* s = source_;
    while (s->file == nullptr && s->caller != nullptr) s = s->caller;
    return *s;
}

void Assembler::keep_whole(std::uint32_t from, std::uint32_t end) {
    std::uint32_t cut = 0;
    for (auto p = pieces_.rbegin(); p != pieces_.rend() && p - pieces_.rbegin() < 2; ++p)
        if (p->segment == segment_ && p->start <= from && from < p->end && p->end < end) {
            cut = p->end;
            p->end = end;
        }
    if (cut == 0) return;
    for (std::optional<Piece>* const open : {&open_piece_, &open_data_})
        if (*open && (*open)->start == cut) (*open)->start = end;
}

void Assembler::end_piece() {
    if (open_piece_ && open_piece_->start < open_piece_->end) pieces_.push_back(*open_piece_);
    open_piece_.reset();
}

void Assembler::end_data() {
    if (open_data_ && open_data_->start < open_data_->end) pieces_.push_back(*open_data_);
    open_data_.reset();
}

void Assembler::put_nothing(std::uint32_t size) {
    Segment& s = here();
    if (is_beyond(s, std::size_t{s.at} + size)) throw Fault{2103, s.name};
    list_place();
    s.at += size;
    s.size = std::max(s.size, s.at);
}

void Assembler::put_number(std::int64_t value, std::uint32_t size) {
    std::uint8_t bytes[16] = {};
    for (std::uint32_t i = 0; i < size && i < 16; ++i) bytes[i] = static_cast<std::uint8_t>(i < 8 ? value >> (8 * i) : value < 0 ? -1 : 0);
    put_bytes(std::span(bytes).first(std::min(size, 16u)), true);
}

void Assembler::put_real(std::string_view text, bool is_negative, std::uint32_t size) {
    if (size != 4 && size != 8 && size != 10) throw Fault{2050, ""};
    if (small_letter(text.back()) == 'r') {     // its bits
        text.remove_suffix(1);
        if (text.size() == size * 2 + 1 && text.front() == '0') text.remove_prefix(1);
        if (text.size() != size * 2) throw Fault{2104, std::string(text)};
        std::uint8_t bytes[10] = {};
        for (std::uint32_t i = 0; i < size; ++i) bytes[i] = static_cast<std::uint8_t>(number_of(std::string(text.substr(text.size() - 2 * i - 2, 2)), 16).value_or(0));
        put_bytes(std::span(bytes).first(size), true);
        return;
    }
    put_bytes(encoder_->real(text, is_negative, size), true);
}

void Assembler::put_value(const Value& v, std::uint32_t size) {
    if (v.kind == Kind::Type) return put_number(v.type->size, size);
    if (v.kind == Kind::Register || v.has_registers()) throw Fault{2032, ""};
    if (v.kind == Kind::Real) {
        const bool is_negative = v.real.starts_with('-');
        return put_real(std::string_view(v.real).substr(is_negative ? 1 : 0), is_negative, size);
    }
    if (v.is_unknown) return put_number(0, size);
    if (v.is_number() || (!v.leads_somewhere() && v.part != Part::Frame)) {
        if (size < 8) {
            const std::int64_t most = std::int64_t{1} << (8 * size);
            if (v.number >= most || v.number < -most) throw Fault{2071, ""};
        }
        return put_number(v.number, size);
    }
    const std::uint32_t at = here().at;
    const std::uint8_t kEmpty[8] = {};
    const auto refer_at = [&](Fixup::Kind kind, std::uint32_t width) {
        if (size < width) throw Fault{2071, ""};
        put_bytes(std::span(kEmpty).first(width), true);
        refer(v, at, kind, false);
        if (size > width) put_number(0, size - width);
    };
    switch (v.part) {
    case Part::Low: return refer_at(Fixup::Kind::Low8, 1);
    case Part::High: return refer_at(Fixup::Kind::High8, 1);
    case Part::LowWord: return refer_at(Fixup::Kind::Offset16, 2);
    case Part::HighWord: throw Fault{2199, "HIGHWORD"};
    case Part::Frame: return refer_at(Fixup::Kind::Segment, 2);
    default: break;
    }
    const bool is_wide_place = v.segment != nullptr ? v.segment->is_32 : v.external != nullptr && v.external->segment != nullptr ? v.external->segment->is_32 : is_wide();
    if (size == 1) throw Fault{2071, ""};
    if (size == 2) return refer_at(Fixup::Kind::Offset16, 2);
    if (size == 6) return refer_at(Fixup::Kind::Far32, 6);
    // (DD x: a far address in a segment of 16 bits, a place in one of 32, whatever x is; DD OFFSET x is as wide as the place is)
    if (v.part == Part::Offset && !is_wide_place && !v.is_flat) return refer_at(Fixup::Kind::Offset16, 2);
    if (v.part == Part::Offset || is_wide() || v.is_flat) return refer_at(Fixup::Kind::Offset32, 4);
    return refer_at(Fixup::Kind::Far16, 4);
}

std::vector<Assembler::Item> Assembler::items_of(std::string_view list) const {
    std::vector<Item> out;
    for (const std::string_view part : parts_of(list)) {
        Item one;
        const std::size_t dup = find_dup(part);
        if (dup != std::string_view::npos) {
            one.is_repetition = true;
            one.text = std::string(trimmed(part.substr(0, dup)));
            const std::string_view inside = trimmed(part.substr(dup + 3));
            if (inside.size() < 2 || inside.front() != '(' || inside.back() != ')') throw Fault{2008, "dup"};
            one.repeated = items_of(inside.substr(1, inside.size() - 2));
        } else if (part != "?") {
            if (part.empty()) throw Fault{2009, ""};
            one.text = std::string(part);
        }
        out.push_back(std::move(one));
    }
    return out;
}

std::uint32_t Assembler::put_items(const Type& type, const std::vector<Item>& items) {
    std::uint32_t count = 0;
    for (const Item& one : items) {
        if (one.is_repetition) {
            const std::int64_t times = number_in(one.text);
            if (times < 0 || times > 0x7FFFFFFF) throw Fault{2066, ""};
            // (nothing at all, many times: no byte is written)
            if (one.repeated.size() == 1 && !one.repeated[0].is_repetition && one.repeated[0].text.empty() && !type.is_structure()) {
                if (listing_ && times != 0) {
                    list_place();
                    listing_->open_repetition(static_cast<std::uint32_t>(times), here().is_32);
                    list_nothing(type.size);
                    listing_->close_repetition();
                }
                put_nothing(static_cast<std::uint32_t>(times) * type.size);
                count += static_cast<std::uint32_t>(times);
                continue;
            }
            if (listing_ && times != 0) {   // (the first time is shown)
                list_place();
                listing_->open_repetition(static_cast<std::uint32_t>(times), here().is_32);
            }
            if (times != 0) count += put_items(type, one.repeated);
            if (listing_ && times != 0) listing_->close_repetition();
            const Listing::Silence silence(told());
            for (std::int64_t i = 1; i < times; ++i) count += put_items(type, one.repeated);
            continue;
        }
        if (type.size == 1 && !type.is_structure() && type.kind != Type::Kind::Record && is_quoted_whole(one.text)) {
            const std::string text = unquoted(one.text);
            if (text.empty()) throw Fault{2047, ""};
            put_bytes(std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
            count += static_cast<std::uint32_t>(text.size());
            continue;
        }
        put_item(type, one.text);
        ++count;
    }
    return count;
}

void Assembler::put_item(const Type& type, std::string_view text) {
    if (type.is_structure()) {
        if (text.empty() || text == "?") return put_structure(type, "");
        if (!is_bracketed(text)) throw Fault{2164, ""};
        return put_structure(type, trimmed(text.substr(1, text.size() - 2)));
    }
    if (type.kind == Type::Kind::Record && is_bracketed(text)) {
        const std::vector<std::string_view> values = parts_of(trimmed(text.substr(1, text.size() - 2)));
        std::int64_t all = 0;
        for (std::size_t i = 0; i < type.fields.size(); ++i) {
            const Field& f = type.fields[i];
            const std::string_view value = i < values.size() && !values[i].empty() ? values[i] : std::string_view(f.start);
            const std::int64_t mask = (std::int64_t{1} << f.width) - 1;
            const std::int64_t n = value.empty() || value == "?" ? 0 : number_in(value);
            if (n > mask || n < -mask - 1) throw Fault{2071, ""};
            all |= (n & mask) << f.shift;
        }
        return put_number(all, type.size);
    }
    if (text.empty() || text == "?") {
        list_nothing(type.size);
        return put_nothing(type.size);
    }
    Cursor c{words_of(text)};
    // (DT 1234 is in packed decimals when it is written so: a whole number is one)
    if (type.size == 10 && type.kind == Type::Kind::Number && c.peek().kind == Word::Kind::Number && c.peek(1).kind == Word::Kind::End && radix_ == 10 &&
        std::ranges::all_of(c.peek().text, [](char d) { return d >= '0' && d <= '9'; })) {
        std::uint8_t bytes[10] = {};
        std::string_view digits = c.peek().text;
        for (std::size_t i = 0; i < digits.size() && i < 18; ++i) bytes[i / 2] = static_cast<std::uint8_t>(bytes[i / 2] | (digits[digits.size() - 1 - i] - '0') << (i % 2 * 4));
        return put_bytes(bytes, true);
    }
    if (is_quoted_whole(text) && type.size > 1) {
        const std::string characters = unquoted(text);
        if (characters.size() > type.size) throw Fault{2071, ""};
    }
    const Value v = expression(c);
    if (!c.is_end()) throw Fault{2008, c.peek().text};
    put_value(v, type.size);
}

void Assembler::put_structure(const Type& type, std::string_view inside) {
    const std::vector<std::string_view> values = parts_of(inside);
    if (!trimmed(inside).empty() && values.size() > type.fields.size()) throw Fault{2036, ""};
    Segment& s = here();
    const std::uint32_t start = s.at;
    const std::size_t count = type.kind == Type::Kind::Union ? std::min<std::size_t>(1, type.fields.size()) : type.fields.size();
    for (std::size_t i = 0; i < count; ++i) {
        const Field& f = type.fields[i];
        const std::string_view given = i < values.size() ? values[i] : std::string_view();
        const std::uint32_t at = start + f.offset;
        fill_up_to(at);
        put_field(f, given);
    }
    fill_up_to(start + type.size);
}

void Assembler::put_field(const Field& f, std::string_view given) {
    if (f.type->is_structure() && f.count == 1) {
        // (a structure's own first values stand where it was made part of this one)
        put_item(*f.type, !given.empty() ? given : trimmed(f.start));
        return;
    }
    Segment& s = here();
    std::string kept(given.empty() ? std::string_view(f.start) : given);
    if (!given.empty() && is_bracketed(given) && f.type->kind != Type::Kind::Record) kept = std::string(trimmed(given.substr(1, given.size() - 2)));
    const bool is_text = is_quoted_whole(trimmed(kept));
    // (the listing shows a text as something said once)
    const bool is_said_once = listing_ && is_text && f.type->size == 1 && f.count > 1;
    if (is_said_once) {
        list_place();
        listing_->open_repetition(1, s.is_32);
    }
    const std::uint32_t before = s.at;
    put_items(*f.type, items_of(kept));
    const std::uint32_t put = s.at - before;
    if (put > f.size) throw Fault{2036, f.name};
    // A shorter text is filled up with blanks, other values with nothing.
    if (!given.empty() && is_text) {
        for (std::uint32_t k = put; k < f.size; ++k) put_number(' ', 1);
    } else if (put < f.size) {
        if (listing_) {
            listing_->open_repetition((f.size - put) / f.type->size, s.is_32);
            list_nothing(f.type->size);
            listing_->close_repetition();
        }
        fill_up_to(before + f.size);
    }
    if (is_said_once) listing_->close_repetition();
}

// Bytes of nothing that the listing does not show.
void Assembler::fill_up_to(std::uint32_t at) {
    const Listing::Silence silence(told());
    while (here().at < at) put_number(0, 1);
}

// Shows a place without a value.
void Assembler::list_nothing(std::uint32_t size) {
    if (!listing_) return;
    list_place();
    const std::vector<std::uint8_t> nothing(size);
    listing_->number(here().at, nothing);
}

std::uint32_t Assembler::length_of(const Type& type, const std::vector<Item>& items) const {
    std::uint32_t count = 0;
    for (const Item& one : items) {
        if (one.is_repetition) count += static_cast<std::uint32_t>(const_cast<Assembler*>(this)->number_in(one.text)) * length_of(type, one.repeated);
        else if (type.size == 1 && is_quoted_whole(one.text)) count += static_cast<std::uint32_t>(unquoted(one.text).size());
        else ++count;
    }
    return count;
}

void Assembler::data(const std::string& label, const Type& type, std::string_view list, bool is_new_label) {
    const std::vector<Item> items = items_of(list);
    if (!is_new_label) {
        put_items(type, items);
        return;
    }
    const std::uint32_t count = length_of(type, items);
    define_label(label, &type, count, false);
    list_place();
    if (listing_) listing_->names_data();
    Symbol& s = symbol(label);
    const std::uint32_t first = items[0].is_repetition ? static_cast<std::uint32_t>(number_in(items[0].text)) : 1;
    s.first_count = first;
    put_items(type, items);
}

// ---- Structures

void Assembler::structure_statement(const std::string& name, bool is_union, Cursor& c) {
    unsigned alignment = settings_.packing;
    while (!c.is_end()) {
        if (c.take_name("nonunique") || c.take_mark(",")) continue;
        alignment = static_cast<unsigned>(number(c));
    }
    auto type = std::make_unique<Type>();
    type->kind = is_union ? Type::Kind::Union : Type::Kind::Structure;
    type->name = name;
    if (open_types_.empty()) {
        // (each pass makes it anew: what was known of it before stays until then)
        Symbol& s = symbol(name);
        if (s.pass == pass_ && s.kind != Symbol::Kind::None && s.kind != Symbol::Kind::Type) throw Fault{2005, name};
        s.kind = Symbol::Kind::Type;
        s.name = name;
        s.pass = pass_;
        s.type = type.get();
    }
    open_types_.push_back({type.get(), name, alignment, listing_ ? listing_->current() : nullptr});
    types_.push_back(std::move(type));
}

bool Assembler::in_structure(const std::string& line, Cursor& c) {
    const Word first = c.peek(), second = c.peek(1);
    if (first.kind == Word::Kind::Name && (first.small == "ends" || (second.kind == Word::Kind::Name && second.small == "ends"))) {
        const bool is_outer = first.small != "ends";
        if (is_outer == (open_types_.size() > 1) || (is_outer && !is_same(first.text, open_types_[0].type->name))) throw Fault{1010, open_types_.back().type->name};
        end_structure();
        return true;
    }
    // STRUCT [name] within another
    if (first.kind == Word::Kind::Name && (first.small == "struct" || first.small == "struc" || first.small == "union")) {
        const bool is_union = first.small == "union";
        c.at = 1;
        const std::string name = c.peek().kind == Word::Kind::Name ? c.take().text : std::string();
        const unsigned alignment = open_types_.back().alignment;
        structure_statement(name, is_union, c);
        open_types_.back().alignment = alignment;
        return true;
    }
    if (first.kind == Word::Kind::Name && (first.small == "org" || first.small == "align" || first.small == "even")) {
        c.take();
        Type& in = *open_types_.back().type;
        const std::uint32_t to = first.small == "even" ? 2 : c.is_end() ? 2 : static_cast<std::uint32_t>(number(c));
        if (first.small == "org") in.size = to;
        else if (to != 0) in.size = (in.size + to - 1) / to * to;
        return true;
    }
    const auto field = [&](const std::string& name, const Word& kind, std::string_view rest) {
        const Type* type = data_type(kind.text);
        if (type == nullptr) {
            Cursor inside{words_of(std::string_view(line).substr(kind.at))};
            type = take_type(inside);
            if (type == nullptr) return false;
            rest = trimmed(std::string_view(line).substr(kind.at + inside.peek().at));
        }
        if (rest.empty()) throw Fault{2008, kind.text};
        add_field(name, *type, rest);
        return true;
    };
    if (first.kind == Word::Kind::Name && data_type(first.text) != nullptr && !(second.kind == Word::Kind::Name && data_type(second.text) != nullptr))
        return field("", first, trimmed(std::string_view(line).substr(first.end)));
    if (second.kind == Word::Kind::Name) return field(first.text, second, trimmed(std::string_view(line).substr(second.end)));
    return false;
}

void Assembler::add_field(const std::string& name, const Type& type, std::string_view list, bool is_whole_structure) {
    OpenType& open = open_types_.back();
    Type& in = *open.type;
    const std::vector<Item> items = items_of(list);
    Field f;
    f.name = name;
    f.type = &type;
    f.count = length_of(type, items);
    f.size = f.count * type.size;
    f.start = std::string(list);
    const std::uint32_t natural = type.is_structure() ? type.alignment : std::has_single_bit(type.size) ? type.size : type.size == 0 ? 1 : 2;
    const std::uint32_t to = std::max(1u, std::min(natural, open.alignment));
    if (in.kind == Type::Kind::Union) {
        f.offset = 0;
        in.size = std::max(in.size, f.size);
    } else {
        f.offset = (in.size + to - 1) / to * to;
        in.size = f.offset + f.size;
    }
    in.alignment = std::max(in.alignment, to);
    in.fields.push_back(std::move(f));
    if (!is_whole_structure) list_field(in.fields.back());
}

void Assembler::end_structure() {
    const OpenType done = open_types_.back();
    open_types_.pop_back();
    Type& type = *done.type;
    type.size = (type.size + type.alignment - 1) / type.alignment * type.alignment;
    if (open_types_.empty()) {
        if (listing_) listing_->place_of(done.listed, type.size, are_places_wide());
        return;
    }
    // A part of the one around it, or (without a name) its fields are that one's.
    add_field(done.field, type, "<>", true);
    open_types_.back().type->fields.back().is_group = done.field.empty();
}

void Assembler::record_statement(const std::string& name, std::string_view list) {
    auto type = std::make_unique<Type>();
    type->kind = Type::Kind::Record;
    type->name = name;
    unsigned width = 0;
    for (const std::string_view one : parts_of(list)) {
        const std::size_t colon = one.find(':');
        if (colon == std::string_view::npos) throw Fault{2008, std::string(one)};
        Field f;
        f.name = std::string(trimmed(one.substr(0, colon)));
        const std::size_t equals = one.find('=', colon);
        f.width = static_cast<unsigned>(number_in(trimmed(one.substr(colon + 1, equals == std::string_view::npos ? equals : equals - colon - 1))));
        if (equals != std::string_view::npos) f.start = std::string(trimmed(one.substr(equals + 1)));
        if (f.width == 0) throw Fault{2172, f.name};
        if (f.width > 32) throw Fault{2089, f.name};
        width += f.width;
        type->fields.push_back(std::move(f));
    }
    if (width == 0 || width > 32) throw Fault{2089, name};
    type->size = width <= 8 ? 1 : width <= 16 ? 2 : 4;
    unsigned shift = width;
    for (Field& f : type->fields) {
        shift -= f.width;
        f.shift = shift;
        f.type = type.get();
        // (a field's name alone is how far it is shifted)
        define_number(f.name, shift, false);
    }
    Symbol& s = symbol(name);
    s.kind = Symbol::Kind::Type;
    s.name = name;
    s.pass = pass_;
    s.type = type.get();
    types_.push_back(std::move(type));
}

}  // namespace cb::build::own_masm
