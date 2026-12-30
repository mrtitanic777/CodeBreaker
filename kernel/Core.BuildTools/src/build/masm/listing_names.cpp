// What the assembler tells its listing (listing.hpp), and the listing's last part: the names of the source with what they are.
#include <algorithm>
#include <format>

#include "build/masm/assembler.hpp"

namespace cb::build::own_masm {

namespace {

std::string_view language_name(Convention c) {
    switch (c) {
    case Convention::C: return "C";
    case Convention::SysCall: return "SYSCALL";
    case Convention::StdCall: return "STDCALL";
    case Convention::Pascal: return "PASCAL";
    case Convention::Fortran: return "FORTRAN";
    case Convention::Basic: return "BASIC";
    default: return "";
    }
}

std::string type_name(const Type* type) {
    if (type == nullptr) return "";
    if (type->is_structure() || type->kind == Type::Kind::Record) return type->name;
    if (type->kind == Type::Kind::Code || type->kind == Type::Kind::Procedure) return is_far(type->distance) ? "L Far" : "L Near";
    switch (type->size) {
    case 1: return "Byte";
    case 2: return "Word";
    case 4: return "DWord";
    case 6: return "FWord";
    case 8: return "QWord";
    case 10: return "TWord";
    case 16: return "OWord";
    default: return "";
    }
}

// Several columns: each begins at its place, or one blank behind what is too long.
std::string row(std::initializer_list<std::pair<std::size_t, std::string>> cells) {
    std::string out;
    for (const auto& [at, text] : cells) {
        if (text.empty()) continue;
        if (out.size() < at) out.append(at - out.size(), ' ');
        else if (!out.empty()) out += ' ';
        out += text;
    }
    return out;
}

}  // namespace

// ---- Telling it

Assembler::Listed::Listed(Assembler& of, std::string text, bool is_written) : listing_(of.listing_ ? &*of.listing_ : nullptr) {
    if (listing_ != nullptr) before_ = listing_->open(std::move(text), of.origin_now(is_written));
}

Assembler::Listed::~Listed() {
    if (listing_ != nullptr) listing_->close(before_);
}

Listing::Origin Assembler::origin_now(bool is_written) const {
    Listing::Origin out{.is_written = is_written};
    for (const Source* s = source_; s != nullptr; s = s->caller) {
        if (s->file == nullptr) {
            ++out.depth;
            continue;
        }
        out.is_included = s->file != &settings_.source_name;
        break;
    }
    return out;
}

void Assembler::write(const std::string& line) {
    const Listed listed(*this, line, true);
    active_statement(line, 0);
}

void Assembler::list_place() {
    if (listing_ && segment_ != nullptr) listing_->place(segment_->at, segment_->is_32);
}

void Assembler::list_value(std::string_view name, bool is_worth_showing) {
    if (!listing_) return;
    const Symbol* const s = find_defined(name);
    if (s == nullptr) return;
    if (s->kind == Symbol::Kind::Text) listing_->value(" " + s->text, false);
    else if (s->kind == Symbol::Kind::Number) listing_->value((s->value < 0 ? "" : " ") + listed_number(s->value, are_places_wide()), is_worth_showing);
    else if (s->kind == Symbol::Kind::Label) listing_->value(" " + listed_number(s->value, are_places_wide()), is_worth_showing);
}

void Assembler::list_reference(const Fixup& f) {
    if (!listing_) return;
    const std::string mark = f.external != nullptr ? " E" : " R";
    switch (f.kind) {
    case Fixup::Kind::Low8: return listing_->refer(f.at, std::format("{:02X}", f.plus & 0xFF) + mark);
    case Fixup::Kind::High8: return listing_->refer(f.at, std::format("{:02X}", f.plus >> 8 & 0xFF) + mark);
    case Fixup::Kind::Offset16: return listing_->refer(f.at, std::format("{:04X}", f.plus & 0xFFFF) + mark);
    case Fixup::Kind::Segment: return listing_->refer(f.at, "----" + mark);
    case Fixup::Kind::Far16: return listing_->refer(f.at, std::format("---- {:04X}", f.plus & 0xFFFF) + mark);
    case Fixup::Kind::Offset32: return listing_->refer(f.at, std::format("{:08X}", f.plus) + mark);
    case Fixup::Kind::Far32: return listing_->refer(f.at, std::format("---- {:08X}", f.plus) + mark);
    }
}

// The first values of a structure's field: they are written into a segment that is nobody's.
void Assembler::list_field(const Field& f) {
    if (!listing_) return;
    listing_->place(f.offset, are_places_wide());
    Segment aside;
    aside.name = "?";
    aside.is_32 = is_wide();
    Segment* const segment = std::exchange(segment_, &aside);
    const std::vector<Piece> pieces = pieces_;
    const std::optional<Piece> piece = std::exchange(open_piece_, std::nullopt), data = std::exchange(open_data_, std::nullopt);
    const std::size_t externals = externals_.size();
    try {
        put_field(f, {});
    } catch (const Fault&) {                // (said when the structure is used)
    }
    externals_.resize(externals);
    pieces_ = pieces;
    open_piece_ = piece;
    open_data_ = data;
    segment_ = segment;
}

// ---- The names

std::vector<std::string> Assembler::listed_names() {
    const bool is_wide_place = are_places_wide();
    const auto number = [&](std::int64_t n) { return listed_number(n, is_wide_place); };
    std::vector<std::pair<std::string, const Symbol*>> all;     // by their names; those of a procedure with its key before them
    std::map<std::string, std::vector<const Symbol*>> inner;
    std::set<std::string> of_records;       // (a record's fields are numbers, too)
    for (const auto& type : types_)
        if (type->kind == Type::Kind::Record)
            for (const Field& f : type->fields) of_records.insert(key(f.name));
    std::set<const void*> seen;             // (OPTION CASEMAP may have given a segment a second name)
    for (const auto& [k, s] : symbols_) {
        if (s->pass != pass_ || s->kind == Symbol::Kind::None || listing_->is_left_out(k) || (s->kind == Symbol::Kind::Number && of_records.contains(k))) continue;
        if (s->kind == Symbol::Kind::Segment && !seen.insert(s->segment).second) continue;
        if (s->kind == Symbol::Kind::Group && !seen.insert(s->group).second) continue;
        if (const std::size_t end = k.find('\x01'); end != std::string::npos) inner[k.substr(0, end)].push_back(s.get());
        else if (!s->name.starts_with("@@") && !(s->is_soft && !is_among(externals_, s.get()) && s->prototype == nullptr)) all.emplace_back(k, s.get());
    }
    std::ranges::sort(all, {}, [](const auto& one) -> const std::string& { return one.second->name; });

    std::vector<std::string> out;
    const auto part = [&](std::string_view title, std::initializer_list<std::string_view> columns, const auto& takes, const auto& write) {
        const std::size_t before = out.size();
        for (const auto& [k, s] : all) {
            if (!takes(*s)) continue;
            if (out.size() == before) {
                out.insert(out.end(), {"", "", std::string(title), ""});
                out.insert(out.end(), columns.begin(), columns.end());
                out.emplace_back();
            }
            write(k, *s);
        }
    };
    const auto attributes = [&](const Symbol& s) {
        std::string text = s.kind == Symbol::Kind::External || s.kind == Symbol::Kind::Common ? "External" : s.is_public ? "Public" : "";
        if (!text.empty() && s.kind != Symbol::Kind::Number && s.convention != Convention::None) text += " " + std::string(language_name(s.convention));
        return text;
    };

    part("Macros:", {"                N a m e                 Type"}, [](const Symbol& s) { return s.kind == Symbol::Kind::Macro; },
         [&](const std::string&, const Symbol& s) { out.push_back(row({{0, listed_name(s.name)}, {40, s.macro->is_function ? "Func" : "Proc"}})); });

    const auto is_written_within = [&](const Type& type) {      // (not a type of its own)
        const Symbol* const s = find_defined(type.name);
        return s == nullptr || s->type != &type;
    };
    const auto fields = [&](const auto& self, const Type& type) -> void {
        for (const Field& f : type.fields) {
            if (!f.name.empty()) out.push_back(row({{0, listed_name(f.name, 1)}, {41, number(f.offset)}, {57, f.type->is_structure() && is_written_within(*f.type) ? "Struct" : type_name(f.type)}}));
            if (f.type->is_structure() && (f.is_group || is_written_within(*f.type))) self(self, *f.type);
        }
    };
    part("Structures and Unions:", {"                N a m e                  Size", "                                         Offset      Type"},
         [](const Symbol& s) { return s.kind == Symbol::Kind::Type && s.type != nullptr && s.type->is_structure() && s.type->name == s.name; },
         [&](const std::string&, const Symbol& s) {
             out.push_back(row({{0, listed_name(s.name)}, {41, number(s.type->size)}}));
             fields(fields, *s.type);
         });

    part("Records:", {"                N a m e                  Width     # fields", "                                         Shift     Width     Mask      Initial"},
         [](const Symbol& s) { return s.kind == Symbol::Kind::Type && s.type != nullptr && s.type->kind == Type::Kind::Record && s.type->name == s.name; },
         [&](const std::string&, const Symbol& s) {
             unsigned width = 0;
             for (const Field& f : s.type->fields) width += f.width;
             out.push_back(row({{0, listed_name(s.name)}, {41, number(width)}, {51, number(static_cast<std::int64_t>(s.type->fields.size()))}}));
             for (const Field& f : s.type->fields)
                 out.push_back(row({{0, listed_name(f.name, 1)}, {41, number(f.shift)}, {51, number(f.width)}, {61, number(((std::int64_t{1} << f.width) - 1) << f.shift)},
                                    {71, f.start.empty() ? "?" : f.start}}));
         });

    part("Types:", {"                N a m e                  Size     Attr"},
         [](const Symbol& s) { return s.kind == Symbol::Kind::Type && s.type != nullptr && (s.type->name != s.name || !(s.type->is_structure() || s.type->kind == Type::Kind::Record)); },
         [&](const std::string&, const Symbol& s) {
             const Type& t = *s.type;
             const auto name = [](const Type* type) { return type != nullptr && (type->kind == Type::Kind::Procedure || type->kind == Type::Kind::Code) ? "CODE" : type_name(type); };
             const std::string attribute = t.kind != Type::Kind::Pointer ? name(&t) : "PTR " + name(t.target);
             out.push_back(row({{0, listed_name(s.name)}, {41, number(t.size)}, {50, attribute}}));
         });

    part("Segments and Groups:", {"                N a m e                 Size     Length   Align   Combine Class"},
         [](const Symbol& s) { return s.kind == Symbol::Kind::Segment || s.kind == Symbol::Kind::Group; },
         [&](const std::string&, const Symbol& s) {
             if (s.kind == Symbol::Kind::Group) {
                 out.push_back(row({{0, listed_name(s.name)}, {40, "GROUP"}}));
                 return;
             }
             const Segment& g = *s.segment;
             constexpr std::string_view kAligned[] = {"Byte", "Word", "DWord", "8", "Para", "32", "64", "128", "Page"};
             const std::string aligned = g.is_absolute ? "Abs" : g.alignment < std::size(kAligned) ? std::string(kAligned[g.alignment]) : std::to_string(1u << g.alignment);
             const char* const combined = g.combine == Segment::Combine::Public ? "Public" : g.combine == Segment::Combine::Stack ? "Stack" : g.combine == Segment::Combine::Common ? "Common" : "Private";
             out.push_back(row({{0, listed_name(g.name)}, {40, g.is_32 ? "32 Bit" : "16 Bit"}, {49, number(g.size)}, {58, aligned}, {66, combined},
                                {74, g.class_name.empty() ? "" : "'" + g.class_name + "'"}, {88, g.is_read_only ? "ReadOnly" : ""}}));
         });

    const auto is_procedure = [](const Symbol& s) { return s.is_procedure || (s.prototype != nullptr && s.kind == Symbol::Kind::External); };
    part("Procedures, parameters and locals:", {"                N a m e                 Type     Value    Attr"}, is_procedure, [&](const std::string& k, const Symbol& s) {
        const std::string language(language_name(s.convention));
        out.push_back(row({{0, listed_name(s.name)}, {40, s.type != nullptr && is_far(s.type->distance) ? "P Far" : "P Near"}, {49, number(s.kind == Symbol::Kind::Label ? s.value : 0)},
                           {58, s.kind == Symbol::Kind::Label ? s.segment->name : ""},
                           {64, std::format("Length= {} {}{}{}", number(s.size), s.kind == Symbol::Kind::External ? "External" : s.is_public ? "Public" : "Private", language.empty() ? "" : " ", language)}}));
        const auto known = inner.find(k);
        if (known == inner.end()) return;
        // The parameters, the variables from BP down, the labels.
        std::vector<const Symbol*>& own = known->second;
        const auto order = [](const Symbol* one) { return one->kind != Symbol::Kind::Local ? 2 : one->value < 0 ? 1 : 0; };
        std::ranges::sort(own, [&](const Symbol* a, const Symbol* b) {
            if (order(a) != order(b)) return order(a) < order(b);
            return order(a) == 1 ? a->value > b->value : a->value < b->value;
        });
        for (const Symbol* const one : own) {
            if (one->name.starts_with("@@")) continue;
            if (one->kind == Symbol::Kind::Local)
                out.push_back(row({{0, listed_name(one->name, 1)}, {40, type_name(one->type)}, {49, std::format("bp {} {}", one->value < 0 ? '-' : '+', number(std::abs(one->value)))}}));
            else if (one->kind == Symbol::Kind::Label)
                out.push_back(row({{0, listed_name(one->name, 1)}, {40, type_name(one->type)}, {49, number(one->value)}, {58, one->segment->name}}));
        }
    });

    // The assembler's own, then the source's.
    std::vector<std::string> own;
    for (const std::string_view name : {"@CodeSize", "@DataSize", "@Interface", "@Model"})
        if (const auto text = known_text(name)) own.push_back(row({{0, listed_name(name)}, {40, "Number"}, {49, number(number_of(*text, 10).value_or(0)) + "h"}}));
    for (const std::string_view name : {"@code", "@data", "@fardata", "@fardata?", "@stack"})
        if (const auto text = known_text(name)) own.push_back(row({{0, listed_name(name)}, {40, "Text"}, {49, *text}}));
    const auto is_symbol = [&](const Symbol& s) {
        return !is_procedure(s) && s.kind != Symbol::Kind::Macro && s.kind != Symbol::Kind::Type && s.kind != Symbol::Kind::Segment && s.kind != Symbol::Kind::Group && s.kind != Symbol::Kind::Local;
    };
    constexpr std::string_view kColumns = "                N a m e                 Type     Value    Attr";
    if (!own.empty() && std::ranges::none_of(all, [&](const auto& one) { return is_symbol(*one.second); })) out.insert(out.end(), {"", "", "Symbols:", "", std::string(kColumns), ""});
    part("Symbols:", {kColumns}, is_symbol, [&](const std::string&, const Symbol& s) {
        std::string kind, value, place;
        switch (s.kind) {
        case Symbol::Kind::Number: kind = "Number", value = number(s.value) + "h"; break;
        case Symbol::Kind::Text: kind = "Text", value = s.text; break;
        case Symbol::Kind::Common: kind = "COMM", value = number(s.type != nullptr ? s.type->size : 1), place = "Count " + number(s.count); break;
        default:
            kind = s.type != nullptr ? type_name(s.type) : "Number";
            value = number(s.value) + (s.type != nullptr ? "" : "h");
            if (s.kind == Symbol::Kind::External && model_ == Model::Flat) place = "FLAT";
            else if (s.segment != nullptr && s.type != nullptr && !is_far(s.type->distance)) place = s.segment->name;
        }
        out.push_back(row({{0, listed_name(s.name)}, {40, kind}, {49, value}, {58, place}, {64, attributes(s)}}));
    });
    out.insert(out.end(), own.begin(), own.end());
    return out;
}

void Assembler::listing_directive(std::string_view name, std::string_view rest) {
    if (name != ".cref" && name != ".nocref" && name != ".xcref") return listing_->directive(name, rest);
    if (rest.empty()) return listing_->lists_names(name == ".cref");
    if (name == ".cref") return;
    while (!rest.empty()) {
        const std::size_t comma = std::min(rest.find(','), rest.size());
        listing_->leave_out(key(trimmed(rest.substr(0, comma))));
        rest.remove_prefix(std::min(comma + 1, rest.size()));
    }
}

std::string Assembler::listing(const Listing::Heading& heading, const std::function<std::string(const Message&)>& text_of) {
    std::vector<std::string> names;
    if (settings_.listing.has_names) {
        names = listed_names();
        const auto errors = std::ranges::count_if(messages_, &Message::is_error);
        names.emplace_back();
        names.push_back(std::format("           {} Warnings", static_cast<std::ptrdiff_t>(messages_.size()) - errors));
        names.push_back(std::format("           {} Errors", errors));
    }
    return listing_->written(heading, [&](std::size_t number) { return text_of(messages_[number]); }, names);
}

}  // namespace cb::build::own_masm
