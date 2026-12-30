// The form of Visual C++ 2.0's listings.
#include <algorithm>
#include <array>
#include <format>
#include <map>

#include "build/front/listing_writer.hpp"

namespace cb::build::front {
namespace {

using Operand = Instruction::Operand;

class Writer32 final : public ListingWriter {
public:
    using ListingWriter::ListingWriter;

    std::string run() {
        header();
        names();
        for (std::size_t i = 0; i < object_.sections.size(); ++i)
            if (is_data(object_.sections[i]) && object_.sections[i].size() != 0) data_section(static_cast<int>(i));
        for (std::size_t i = 0; i < object_.sections.size(); ++i)
            if (object_.sections[i].kind == Section::Kind::Code) code_section(static_cast<int>(i));
        line("END");
        return std::move(out_);
    }

private:
    static constexpr int kNote = 56, kValueNote = 48;       // the columns of comments

    static bool is_data(const Section& s) { return s.kind == Section::Kind::Data || s.kind == Section::Kind::Constants || s.kind == Section::Kind::Zero; }

    // The segments have the names they have in OMF, not COFF's.
    static std::string segment_name(const Section& s) {
        static const std::map<std::string, std::string> kNames = {{".text", "_TEXT"}, {".data", "_DATA"}, {".rdata", "CONST"}, {".bss", "_BSS"}, {".tls$", "_TLS"}};
        const auto known = kNames.find(s.name);
        return known != kNames.end() ? known->second : s.name.starts_with('.') ? s.name.substr(1) : s.name;
    }
    static std::string segment(const Section& s) {
        const std::string name = segment_name(s);
        std::string class_name = s.class_name;
        if (class_name.empty()) class_name = name == "_TEXT" ? "CODE" : name == "_DATA" || name.starts_with("CRT$") ? "DATA" : name == "CONST" ? "CONST" : name == "_BSS" ? "BSS" : name == "_TLS" ? "TLS" : "";
        return up_to(name, 8) + "SEGMENT " + (s.kind == Section::Kind::Code || s.alignment > 4 ? "PARA" : "DWORD") + " USE32 PUBLIC '" + class_name + "'";
    }
    std::string common_name(int section) const {
        const std::vector<int> all = module_.symbols_at(section, 0);
        return all.empty() ? segment_name(object_.sections[static_cast<std::size_t>(section)]) : object_.symbols[static_cast<std::size_t>(all.front())].name;
    }

    void header() {
        line("\tTITLE\t" + text_.source);
        look_at_code();
        line(is_pentium_ ? "\t.586P" : is_486_ ? "\t.486P" : "\t.386P");
        line("include listing.inc");
        line("if @Version gt 510");
        line(".model FLAT");
        if (uses_fs_) line("\tASSUME\tFS: NOTHING, GS: NOTHING");     // (else ML refuses them)
        if (is_entered_) line("\tOPTION NOSCOPED");                    // (a label in a PROC is known in there only, for ML)
        line("else");
        std::vector<std::string> grouped = {"_DATA", "CONST", "_BSS"}, met;
        const auto pair = [&](const Section& s) {
            line(segment(s));
            line(up_to(segment_name(s), 8) + "ENDS");
        };
        const auto usual = [&](const char* name, Section::Kind kind) {
            Section s;
            s.name = name;
            s.kind = kind;
            s.alignment = 4;
            pair(s);
            met.emplace_back(segment_name(s));
        };
        usual("_TEXT", Section::Kind::Code);
        usual("_DATA", Section::Kind::Data);
        usual("CONST", Section::Kind::Constants);
        usual("_BSS", Section::Kind::Zero);
        usual("_TLS", Section::Kind::Data);
        for (std::size_t i = 0; i < object_.sections.size(); ++i) {
            const Section& s = object_.sections[i];
            if (!is_data(s) && s.kind != Section::Kind::Code) continue;
            const std::string name = segment_name(s);
            if (s.is_common) line(";\tCOMDAT " + common_name(static_cast<int>(i)));
            else if (std::ranges::find(met, name) != met.end()) continue;
            pair(s);
            if (std::ranges::find(met, name) != met.end()) continue;
            met.push_back(name);
            if (is_data(s)) grouped.push_back(name);
        }
        std::string group = "FLAT\tGROUP ";
        for (const std::string& g : grouped) group += (g == grouped.front() ? "" : ", ") + g;
        line(group);
        line("\tASSUME\tCS: FLAT, DS: FLAT, SS: FLAT");
        line("endif");
    }
    // What the assembler has to be told of: 2.0 says .386P whatever the code has.
    void look_at_code() {
        constexpr std::array<std::string_view, 6> k486 = {"bswap", "cmpxchg", "xadd", "invlpg", "invd", "wbinvd"};
        constexpr std::array<std::string_view, 5> kPentium = {"cmpxchg8b", "cpuid", "rdtsc", "rdmsr", "wrmsr"};
        for (std::size_t i = 0; i < object_.sections.size(); ++i) {
            if (!is_data(object_.sections[i])) continue;
            // (the tables of a __try name places in the function)
            for (const auto& [at, r] : module_.references(static_cast<int>(i)))
                if (const ListedModule::Goal g = module_.goal(static_cast<int>(i), *r); g.section >= 0 && object_.sections[static_cast<std::size_t>(g.section)].kind == Section::Kind::Code) is_entered_ |= module_.label_at(g.section, g.at) != nullptr;
        }
        for (std::size_t i = 0; i < object_.sections.size(); ++i)
            for (const ListedModule::Function& f : module_.functions(static_cast<int>(i)))
                for (const Item& item : f.items) {
                    is_486_ |= std::ranges::find(k486, item.code.name) != k486.end();
                    is_pentium_ |= std::ranges::find(kPentium, item.code.name) != kPentium.end();
                    for (const Operand& o : item.code.operands) uses_fs_ |= o.segment_register == "fs" || o.segment_register == "gs";
                }
    }

    // A name of C++ is said again as the source has it.
    static std::string noted(const std::string& s, const std::string& decorated, std::string_view more = {}) {
        std::string note = readable_name(decorated);
        if (!more.empty()) note += (note.empty() ? "" : ", ") + std::string(more);
        return note.empty() ? s : up_to(s, kNote) + "; " + note;
    }

    void names() {
        for (const Symbol& s : object_.symbols)
            if (s.kind == Symbol::Kind::Defined && !s.is_local && !s.is_function && is_data(object_.sections[static_cast<std::size_t>(s.section)])) line(noted("PUBLIC\t" + s.name, s.name));
        for (std::size_t i = 0; i < object_.symbols.size(); ++i) {
            const Symbol& s = object_.symbols[i];
            if (s.kind == Symbol::Kind::External) line(noted("EXTRN\t" + s.name + ":" + type_of(static_cast<int>(i)), s.name));
        }
        if (std::ranges::none_of(object_.symbols, [](const Symbol& s) { return s.kind == Symbol::Kind::Common; })) return;
        line("_DATA\tSEGMENT");
        for (const Symbol& s : object_.symbols) {
            if (s.kind != Symbol::Kind::Common) continue;
            const std::string_view element = directive(s.element) != nullptr ? size_name(static_cast<int>(s.element)) : std::string_view("BYTE");
            const std::uint32_t count = s.size / (directive(s.element) != nullptr ? s.element : 1);
            line("COMM\t" + s.name + ":" + std::string(element) + (count == 1 ? "" : ":" + hex(count)));
        }
        line("_DATA\tENDS");
    }
    std::string type_of(int symbol) const {
        const Symbol& s = object_.symbols[static_cast<std::size_t>(symbol)];
        const auto known = notes_.sizes.find(symbol);
        if (s.name == "__except_list" || s.name == "__tls_array" || s.name == "__tls_index") return "DWORD";
        if (s.is_function || known == notes_.sizes.end()) return "NEAR";
        return std::string(directive(known->second) != nullptr ? size_name(static_cast<int>(known->second)) : "BYTE");
    }

    // ---- data
    void data_section(int section) {
        const Section& s = object_.sections[static_cast<std::size_t>(section)];
        if (s.is_common) line(";\tCOMDAT " + common_name(section));
        line(up_to(segment_name(s), 8) + "SEGMENT");
        data(section, 0, s.size());
        line(up_to(segment_name(s), 8) + "ENDS");
    }
    static std::string define(const std::string& name, const char* directive) { return name + (name.size() < 8 ? "\t" : " ") + directive; }
    void put_value(const std::string& name, const char* directive, const std::string& value, const std::string& comment) override {
        const std::string s = define(name, directive) + "\t" + value;
        line(!comment.empty() ? up_to(s, kValueNote) + "; " + comment : name.empty() ? s : noted(s, name));
    }
    void put_text(const std::string& name, std::span<const std::uint8_t> bytes) override {
        constexpr std::size_t kWidth = 56;
        bool is_first = true;
        for (const std::string& p : text_pieces(bytes, kWidth, " ", " ")) line(define(std::exchange(is_first, false) ? name : "", "DB") + "\t" + p);
    }
    void put_nothing(const std::string& name, std::uint32_t size) override {
        line(name.empty() ? "\tORG $+" + std::to_string(size) : define(name, "DB") + "\t" + hex(size) + " DUP (00H)");
    }
    void put_room(const std::string& name, std::uint32_t size) override {
        if (name.empty()) return line("\tORG $+" + std::to_string(size));
        const std::uint32_t unit = size == 8 ? 8 : size % 4 == 0 ? 4 : size % 2 == 0 ? 2 : 1;
        line(noted(define(name, directive(unit)) + "\t" + hex(size / unit) + " DUP (?)", name));
    }
    std::string address(int section, const Reference& r) const override { return "FLAT:" + module_.name_of(module_.goal(section, r)).whole(); }
    std::string real_comment(double v, int) const override { return std::format("{:g}", v); }

    // ---- code
    void code_section(int section) {
        const Section& s = object_.sections[static_cast<std::size_t>(section)];
        std::uint32_t at = 0;
        const auto& all = module_.functions(section);
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (at < all[i].begin) between(section, at, all[i].begin);
            const std::uint32_t next = i + 1 < all.size() ? all[i + 1].begin : s.size();
            at = all[i].end;
            // (what fills up to the next function is told as this one's)
            const bool is_fill = next > at && all_are(std::span(s.bytes).subspan(at, next - at), kNop);
            function(all[i], is_fill ? next - at : 0);
            if (is_fill) at = next;
        }
        if (at < s.size()) between(section, at, s.size());
    }
    void between(int section, std::uint32_t begin, std::uint32_t end) {
        const std::string name = up_to(segment_name(object_.sections[static_cast<std::size_t>(section)]), 8);
        line(name + "SEGMENT");
        data(section, begin, end);
        line(name + "ENDS");
    }

    void function(const ListedModule::Function& f, std::uint32_t fill) {
        f_ = &f;
        const Section& s = object_.sections[static_cast<std::size_t>(f.section)];
        const Symbol& symbol = object_.symbols[static_cast<std::size_t>(f.notes->symbol)];
        const std::string name = symbol.name, segment = up_to(segment_name(s), 8);
        if (!symbol.is_local) line(noted("PUBLIC\t" + name, name));
        if (s.is_common) line(";\tCOMDAT " + name);
        line(segment + "SEGMENT");
        begin_lines();
        name_variables();
        line(noted(define(name, "PROC NEAR"), name, s.is_common ? "COMDAT" : ""));
        for (const Item& item : f.items) {
            if (const std::string* const label = module_.label_at(f.section, item.at)) line(*label + ":");
            lines_before(item.at - f.begin);
            put(item);
        }
        if (fill != 0) code_line(f.end, fill, "DB\t" + std::to_string(fill) + " DUP (090H)", {});
        line(noted(define(name, "ENDP"), name));
        line(segment + "ENDS");
    }

    // The names of the parameters and variables are numbers: their places from EBP, or from where it would point.
    void name_variables() {
        places_.clear();
        for (const ListingNotes::Variable& v : f_->notes->variables) {
            if (v.in_register) continue;
            std::string name = "_" + v.name + "$";
            for (int i = 2; std::ranges::any_of(places_, [&](const Place& p) { return p.name == name; }); ++i) name = "_" + v.name + "$" + std::to_string(i);
            places_.push_back({name, v.at, std::max(v.size, 1U)});
            line(name + " = " + std::to_string(v.at));
        }
    }

    // ---- the source's lines
    void begin_lines() {
        next_line_ = 0;
        shown_ = 0;
        if (!f_->notes->lines.empty()) name_file(f_->notes->lines.front().file);
    }
    void name_file(std::uint32_t file) {
        if (file_ == static_cast<int>(file)) return;
        file_ = static_cast<int>(file);
        line("; File " + notes_.files[file]);
    }
    void lines_before(std::uint32_t at) {
        const auto& all = f_->notes->lines;
        for (; next_line_ < all.size() && all[next_line_].at <= at; ++next_line_) {
            const ListingNotes::Line& l = all[next_line_];
            const bool is_other = file_ != static_cast<int>(l.file);
            if (l.line == shown_ && !is_other) continue;
            name_file(l.file);
            if (!text_.form.with_source) {
                line("; Line " + std::to_string(l.line));
            } else {
                const std::uint32_t first = shown_ == 0 || is_other || l.line < shown_ ? l.line : shown_ + 1;
                line("");
                std::uint32_t n = first;
                for (const std::string_view s : source_lines(l.file, first, l.line)) line(std::format("; {:<5}: {}", n++, s));
                line("");
            }
            shown_ = l.line;
        }
    }

    // ---- instructions
    void put(const Item& item) {
        if (item.kind == Item::Kind::Address) return code_line(item.at, item.size, "DD\tOFFSET " + address(f_->section, *module_.reference(f_->section, item.at)), {});
        if (item.kind == Item::Kind::Bytes) {
            for (std::uint32_t i = 0; i < item.size; ++i) code_line(item.at + i, 1, "DB\t" + hex(object_.sections[static_cast<std::size_t>(f_->section)].bytes[item.at + i]), {});
            return;
        }
        std::string text, note;
        for (const std::string_view p : item.code.prefixes) (text += p) += '\t';
        text += item.code.name;
        for (std::size_t i = 0; i < item.code.operands.size(); ++i) (text += i == 0 ? "\t" : ", ") += operand(item, item.code.operands[i], note);
        if (item.code.name == "ret" && item.code.operands.empty()) text += "\t0";
        code_line(item.at, item.size, text, note);
    }
    void code_line(std::uint32_t at, std::uint32_t size, const std::string& text, const std::string& note) {
        constexpr int kText = 24;
        constexpr std::uint32_t kInRow = 5;
        std::string s;
        if (text_.form.with_bytes) {
            const std::vector<std::uint8_t>& bytes = object_.sections[static_cast<std::size_t>(f_->section)].bytes;
            s = std::format("  {:05x}\t", at);
            for (std::uint32_t i = 0; i < size; ++i) {
                if (i != 0 && i % kInRow == 0) {
                    line(s);
                    s = "\t";
                }
                s += std::format("{}{:02x}", i % kInRow == 0 ? "" : " ", bytes[at + i]);
            }
            s = up_to(s, kText);
        } else {
            s = "\t";
        }
        s += text;
        line(note.empty() ? s : up_to(s, kNote) + "; " + note);
    }

    std::string operand(const Item& item, const Operand& o, std::string& note) {
        const Reference* const r = o.at < 0 ? nullptr : module_.reference(f_->section, item.at + static_cast<std::uint32_t>(o.at));
        std::optional<ListedModule::Name> name;
        if (r != nullptr) {
            const ListedModule::Goal g = module_.goal(f_->section, *r);
            name = module_.name_of(g);
            if (g.symbol >= 0) note = readable_name(name->name);
        }
        switch (o.kind) {
        case Operand::Kind::Register: return std::string(o.name);
        case Operand::Kind::Number:
            if (name) return (r->kind == Reference::Kind::Segment ? "SEG " : "OFFSET FLAT:") + name->whole();
            if ((o.number > 9 || o.number < -1) && note.empty()) note = std::format("{:08x}H", static_cast<std::uint32_t>(o.number));
            return std::to_string(o.number);
        case Operand::Kind::Target: return (item.code.is_short && item.code.name.starts_with('j') && !item.code.name.ends_with("cxz") ? "SHORT " : "") + (name ? name->whole() : target(item, o));
        case Operand::Kind::FarPointer: return "FAR PTR " + (name ? name->whole() : std::format("{:04x}H:{:08x}H", o.segment, static_cast<std::uint32_t>(o.number)));
        case Operand::Kind::Memory: return memory(item, o, name);
        }
        return {};
    }
    std::string target(const Item& item, const Operand& o) const {
        const auto to = static_cast<std::uint32_t>(o.number);
        if (to == f_->begin) return object_.symbols[static_cast<std::size_t>(f_->notes->symbol)].name;
        if (const std::string* const known = module_.label_at(f_->section, to)) return *known;
        return std::format("${:+}", o.number - static_cast<std::int64_t>(item.at));      // (into the middle of an instruction)
    }
    std::string memory(const Item& item, const Operand& o, const std::optional<ListedModule::Name>& name) const {
        std::string s;
        if (const std::string_view size = size_name(o.size); !size.empty()) s = std::string(size) + " PTR ";
        if (!o.segment_register.empty()) (s += o.segment_register) += ':';
        std::string registers(o.base);
        if (!o.index.empty()) {
            if (!registers.empty()) registers += '+';
            registers += o.index;
            if (o.scale != 1) registers += "*" + std::to_string(o.scale);
        }
        const auto with = [&](std::int64_t plus) { return "[" + registers + (plus == 0 ? "" : std::format("{:+}", plus)) + "]"; };
        if (name) return s + (registers.empty() ? name->whole() : name->name + with(name->plus));
        if (registers.empty()) return s + (o.segment_register.empty() ? "ds:" : "") + std::to_string(o.number);
        // A variable on the stack.
        const bool is_framed = f_->notes->has_frame && o.base == "ebp";
        if (is_framed || (!f_->notes->has_frame && o.base == "esp" && item.depth)) {
            constexpr std::int64_t kEbp = 4;        // (it would be kept right below the return address)
            const std::int64_t at = is_framed ? o.number : o.number - *item.depth + kEbp;
            const Place* best = nullptr;
            for (const Place& p : places_)
                if (p.at <= at && at < p.at + static_cast<std::int64_t>(p.size) && (best == nullptr || p.size < best->size)) best = &p;
            if (best != nullptr) return s + best->name + with(o.number - best->at);
            if (is_framed && o.number != 0) return s + std::to_string(o.number) + "+" + with(0);
        }
        return s + with(o.number);
    }

    struct Place {
        std::string name;
        std::int32_t at = 0;
        std::uint32_t size = 0;
    };
    static constexpr std::uint8_t kNop = 0x90;
    const ListedModule::Function* f_ = nullptr;     // the one that is written now
    std::vector<Place> places_;                     // its variables
    std::size_t next_line_ = 0;                     // of its lines
    std::uint32_t shown_ = 0;                       // the source's line that was named last
    int file_ = -1;
    bool is_486_ = false, is_pentium_ = false, uses_fs_ = false;
    bool is_entered_ = false;                       // data leads to a place in a function
};

}  // namespace

std::string listing_of_32(const ListedModule& module, const ListingText& text) { return Writer32(module, text).run(); }

}  // namespace cb::build::front
