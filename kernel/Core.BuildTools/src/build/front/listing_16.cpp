// The form of Visual C++ 1.52c's listings.
#include <algorithm>
#include <array>
#include <cmath>
#include <format>

#include "build/front/listing_writer.hpp"

namespace cb::build::front {
namespace {

using Operand = Instruction::Operand;

class Writer16 final : public ListingWriter {
public:
    using ListingWriter::ListingWriter;

    std::string run() {
        header();
        names();
        for (std::size_t i = 0; i < object_.sections.size(); ++i)
            if (is_data(object_.sections[i]) && object_.sections[i].size() != 0) {
                open(static_cast<int>(i));
                data(static_cast<int>(i), 0, object_.sections[i].size());
            }
        for (std::size_t i = 0; i < object_.sections.size(); ++i)
            if (object_.sections[i].kind == Section::Kind::Code && object_.sections[i].size() != 0) code_section(static_cast<int>(i));
        close();
        line("END");
        return std::move(out_);
    }

private:
    static bool is_data(const Section& s) { return s.kind == Section::Kind::Data || s.kind == Section::Kind::Constants || s.kind == Section::Kind::Zero; }
    bool is_386() const { return text_.processor >= 3; }

    void header() {
        line("\tTITLE   " + text_.source);
        // (with .386 alone every segment would be one of 32 bits)
        line(is_386() ? "\t.386p" : "\t.286p");
        line(is_386() ? "\t.387" : "\t.287");
        for (const std::string& l : text_.libraries) line("INCLUDELIB      " + l);
        std::vector<std::string> met;
        std::string group;
        for (const Section& s : object_.sections) {
            if ((!is_data(s) && s.kind != Section::Kind::Code) || std::ranges::find(met, s.name) != met.end()) continue;
            met.push_back(s.name);
            const char* const alignment = s.alignment == 1 ? "BYTE" : s.alignment == 2 ? "WORD" : s.alignment == 4 ? "DWORD" : "PARA";
            line(s.name + "\tSEGMENT  " + alignment + (is_386() ? " USE16" : "") + " PUBLIC '" + s.class_name + "'");
            line(s.name + "\tENDS");
            if (s.in_group) group += (group.empty() ? "" : ", ") + s.name;
        }
        line("DGROUP\tGROUP\t" + group);
        line("\tASSUME DS: DGROUP, SS: DGROUP");
    }

    static std::string noted(const std::string& s, const std::string& decorated) {
        const std::string note = readable_name(decorated);
        return note.empty() ? s : s + "\t; " + note;
    }

    void names() {
        for (const Symbol& s : object_.symbols)
            if (s.kind == Symbol::Kind::Defined && !s.is_local && !s.is_function) line("PUBLIC  " + s.name);
        for (std::size_t i = 0; i < object_.symbols.size(); ++i) {
            const Symbol& s = object_.symbols[i];
            const std::string type = s.kind == Symbol::Kind::External ? type_of(static_cast<int>(i)) : "";
            if (!type.empty()) line("EXTRN\t" + s.name + ":" + type);
        }
        for (const Symbol& s : object_.symbols) {
            if (s.kind != Symbol::Kind::Common) continue;
            const std::string of = s.element == s.size ? ":\tBYTE:\t " + std::to_string(s.size) : ":\t " + std::to_string(s.element) + ":\t " + std::to_string(s.size / s.element);
            line((s.is_far ? "COMM FAR\t" : "COMM NEAR\t") + s.name + of);
        }
    }
    // Empty: a mark for the emulator, which the assembler makes itself.
    std::string type_of(int symbol) const {
        const Symbol& s = object_.symbols[static_cast<std::size_t>(symbol)];
        if (s.name == "__acrtused" || s.name == "__fltused") return "ABS";
        if (s.name.size() == 6 && s.name.ends_with("RQQ")) return {};
        if (s.name == "__fac") return "QWORD";
        if (const auto known = notes_.sizes.find(symbol); known != notes_.sizes.end()) return std::string(directive(known->second) != nullptr ? size_name(static_cast<int>(known->second)) : "BYTE");
        return is_far(symbol) || s.name.starts_with("__aF") ? "FAR" : "NEAR";
    }
    bool is_far(int symbol) const { return notes_.far.contains(symbol); }

    // ---- segments
    void open(int section) {
        const Section& s = object_.sections[static_cast<std::size_t>(section)];
        if (open_ == s.name) return;
        close();
        open_ = s.name;
        line(s.name + "      SEGMENT");
        if (s.kind == Section::Kind::Code) line("\tASSUME\tCS: " + s.name);
    }
    void close() {
        if (!open_.empty()) line(open_ + "      ENDS");
        open_.clear();
    }

    // ---- data
    void put_value(const std::string& name, const char* directive, const std::string& value, const std::string& comment) override {
        line(name + "\t" + directive + "\t" + value + (comment.empty() ? "" : (std::string_view(directive) == "DQ" ? "    ;\t" : "   ;\t") + comment));
    }
    void put_text(const std::string& name, std::span<const std::uint8_t> bytes) override {
        constexpr std::size_t kWidth = 60;
        bool is_first = true;
        for (const std::string& p : text_pieces(bytes, kWidth, " ", "  ")) line((std::exchange(is_first, false) ? name : "") + "\tDB\t" + p);
    }
    void put_nothing(const std::string& name, std::uint32_t size) override { line((name.empty() ? " " : name) + "\tDB\t" + std::to_string(size) + " DUP(0)"); }
    void put_room(const std::string& name, std::uint32_t size) override {
        const std::uint32_t unit = size % 2 == 0 ? 2 : 1;
        line(name + "\t" + directive(unit) + " " + hex(size / unit) + " DUP (?)");
    }
    std::string address(int section, const Reference& r) const override {
        const ListedModule::Goal g = module_.goal(section, r);
        const std::string name = module_.name_of(g).whole();
        if (g.symbol < 0 && g.section < 0) return name;
        if (r.kind == Reference::Kind::Segment) return "SEG " + name;
        return (is_in_group(g) ? "DGROUP:" : "") + name;
    }
    bool is_in_group(const ListedModule::Goal& g) const {
        if (g.section >= 0) return object_.sections[static_cast<std::size_t>(g.section)].in_group;
        if (g.symbol < 0) return true;
        const Symbol& s = object_.symbols[static_cast<std::size_t>(g.symbol)];
        return !s.is_function && !is_far(g.symbol) && (notes_.sizes.contains(g.symbol) || s.name == "__fac");
    }
    // 16 digits of a double and 8 of a float, without the 0 of a number below 1.
    std::string real_comment(double v, int size) const override {
        const int digits = size == 4 ? 8 : 16;
        if (!std::isfinite(v)) return {};
        const int power = v == 0 ? -1 : static_cast<int>(std::floor(std::log10(std::fabs(v))));
        if (power < -1 || power >= digits) return std::format("{:.{}E}", v, digits - 1);
        std::string s = std::format("{:.{}f}", v, digits - 1 - power);
        if (const std::size_t zero = s.find("0."); power < 0 && zero != std::string::npos && zero <= 1) s.erase(zero, 1);
        return s;
    }

    // ---- code
    void code_section(int section) {
        const Section& s = object_.sections[static_cast<std::size_t>(section)];
        open(section);
        std::uint32_t at = 0;
        const auto& all = module_.functions(section);
        for (const ListedModule::Function& f : all) {
            if (at < f.begin) between(section, at, f.begin);
            function(f);
            at = f.end;
        }
        if (at < s.size()) between(section, at, s.size());
    }
    void between(int section, std::uint32_t begin, std::uint32_t end) {
        constexpr std::uint8_t kNop = 0x90;
        const std::span<const std::uint8_t> bytes = std::span(object_.sections[static_cast<std::size_t>(section)].bytes).subspan(begin, end - begin);
        if (!all_are(bytes, kNop)) return data(section, begin, end);
        for (std::uint32_t at = begin; at < end; ++at) code_line(section, at, 1, "nop\t");
    }

    void function(const ListedModule::Function& f) {
        f_ = &f;
        next_line_ = 0;
        const Symbol& symbol = object_.symbols[static_cast<std::size_t>(f.notes->symbol)];
        if (!symbol.is_local) line("\tPUBLIC\t" + symbol.name);
        const std::string note = readable_name(symbol.name);
        const bool is_common = object_.sections[static_cast<std::size_t>(f.section)].is_common;
        line(symbol.name + "\tPROC " + (f.notes->is_far ? "FAR" : "NEAR") + (note.empty() ? is_common ? "\t;  COMDAT" : "" : "\t; " + note + (is_common ? " COMDAT" : "")));
        bool are_told = false;
        for (std::size_t i = 0; i < f.items.size(); ++i) {
            const Item& item = f.items[i];
            if (!are_told && item.at - f.begin >= f.notes->body) {
                are_told = true;
                tell_variables();
            }
            if (const std::string* const label = module_.label_at(f.section, item.at)) line((text_.form.with_bytes ? "\t\t\t\t\t" : "") + *label + ":");
            lines_before(item.at - f.begin);
            // (NOP and FWAIT are one: room for an interrupt of the emulator)
            const bool is_wait = item.code.name == "nop" && i + 1 < f.items.size() && f.items[i + 1].code.name == "fwait" && module_.label_at(f.section, f.items[i + 1].at) == nullptr;
            if (is_wait) code_line(f.section, item.at, 2, "fwait\t");
            else put(item);
            if (is_wait) ++i;
        }
        line("");
        line(symbol.name + "\tENDP");
    }
    void tell_variables() {
        constexpr std::array<std::string_view, 8> kWords = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"}, kBytes = {"al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"};
        for (const ListingNotes::Variable& v : f_->notes->variables) {
            if (!v.in_register) line(";\t" + v.name + " = " + std::to_string(v.at));
            else if (v.at >= 0 && v.at < 8) line(";\tregister " + std::string((v.size == 1 ? kBytes : kWords)[static_cast<std::size_t>(v.at)]) + " = " + v.name);
        }
    }
    void lines_before(std::uint32_t at) {
        const auto& all = f_->notes->lines;
        for (; next_line_ < all.size() && all[next_line_].at <= at; ++next_line_) {
            const ListingNotes::Line& l = all[next_line_];
            const bool is_first = next_line_ == 0;
            if (!is_first && l.line == line_ && l.file == file_) continue;
            line_ = l.line;
            file_ = l.file;
            if (text_.form.with_source) {
                std::uint32_t& shown = shown_[l.file];
                for (const std::string_view s : source_lines(l.file, shown + 1, l.line)) line(";|*** " + std::string(s));
                shown = std::max(shown, l.line);
            }
            line("; Line " + std::to_string(l.line));
        }
    }

    // ---- instructions
    void put(const Item& item) {
        const std::vector<std::uint8_t>& bytes = object_.sections[static_cast<std::size_t>(f_->section)].bytes;
        if (item.kind == Item::Kind::Address) return code_line(f_->section, item.at, item.size, (item.size == 2 ? "DW\t" : "DD\t") + address(f_->section, *module_.reference(f_->section, item.at)));
        if (item.kind == Item::Kind::Bytes) {
            for (std::uint32_t i = 0; i < item.size; ++i) code_line(f_->section, item.at + i, 1, "DB\t" + hex(bytes[item.at + i]));
            return;
        }
        // Each prefix has a line of its own, as with 1.52c; but not in what is for an assembler, for ML would refuse that.
        std::uint32_t at = item.at, size = item.size;
        std::string text;
        for (const std::string_view p : item.code.prefixes) {
            if (!text_.form.with_bytes) {
                (text += p) += ' ';
                continue;
            }
            code_line(f_->section, at++, 1, std::string(p) + "\t");
            --size;
        }
        std::string note;
        (text += item.code.name) += '\t';
        for (std::size_t i = 0; i < item.code.operands.size(); ++i) (text += i == 0 ? "" : ",") += operand(item, item.code.operands[i], note);
        code_line(f_->section, at, size, text + note);
    }
    void code_line(int section, std::uint32_t at, std::uint32_t size, const std::string& text) {
        if (!text_.form.with_bytes) return line("\t" + text);
        constexpr int kText = 48;
        std::string s = std::format("\t*** {:06x}\t", at);
        for (std::uint32_t i = 0; i < size; ++i) s += std::format("{:02x} ", object_.sections[static_cast<std::size_t>(section)].bytes[at + i]);
        line(up_to(s, kText) + text);
    }

    std::string operand(const Item& item, const Operand& o, std::string& note) {
        const Reference* const r = o.at < 0 ? nullptr : module_.reference(f_->section, item.at + static_cast<std::uint32_t>(o.at));
        ListedModule::Goal g;
        std::optional<ListedModule::Name> name;
        if (r != nullptr) {
            g = module_.goal(f_->section, *r);
            name = module_.name_of(g);
            if (const std::string readable = g.symbol >= 0 ? readable_name(name->name) : ""; !readable.empty()) note += "\t; " + readable;
        }
        switch (o.kind) {
        case Operand::Kind::Register: return std::string(o.name);
        case Operand::Kind::Number:
            if (name) return r->kind != Reference::Kind::Segment ? "OFFSET " + address(f_->section, *r) : address(f_->section, *r);
            return number(o, is_of_bytes(item), note);
        case Operand::Kind::Target: {
            if (name) return (item.code.name == "call" && is_far(g.symbol) ? "NEAR PTR " : "") + name->whole();
            const bool says_short = item.code.is_short && (item.code.name == "jmp" || (is_386() && item.code.name.starts_with('j') && !item.code.name.ends_with("cxz")));
            return (says_short ? "SHORT " : "") + target(item, o);
        }
        case Operand::Kind::FarPointer: return "FAR PTR " + (name ? name->whole() : std::format("0{:04x}H:0{:04x}H", o.segment, static_cast<std::uint32_t>(o.number)));
        case Operand::Kind::Memory: return memory(o, name, note);
        }
        return {};
    }
    static bool is_of_bytes(const Item& item) {
        const Operand& first = item.code.operands.front();
        return first.kind == Operand::Kind::Memory ? first.size == 1 : first.kind == Operand::Kind::Register && (first.name.ends_with('l') || first.name.ends_with('h'));
    }
    static std::string number(const Operand& o, bool is_byte, std::string& note) {
        const std::int64_t v = is_byte ? o.number & 0xFF : o.number;
        if (v > 9 || v < 0) note += std::format("\t;{:04x}H", static_cast<std::uint32_t>(v) & (o.width == 4 ? 0xFFFFFFFF : 0xFFFF));
        return std::to_string(v);
    }
    std::string target(const Item& item, const Operand& o) const {
        const auto to = static_cast<std::uint32_t>(o.number);
        if (to == f_->begin) return object_.symbols[static_cast<std::size_t>(f_->notes->symbol)].name;
        if (const std::string* const known = module_.label_at(f_->section, to)) return *known;
        return std::format("${:+}", o.number - static_cast<std::int64_t>(item.at));      // (into the middle of an instruction)
    }
    std::string memory(const Operand& o, const std::optional<ListedModule::Name>& name, std::string& note) const {
        std::string s;
        if (const std::string_view size = size_name(o.size); !size.empty()) s = std::string(size) + " PTR ";
        if (!o.segment_register.empty()) (s += o.segment_register) += ':';
        const auto plus = [](std::int64_t n) { return n == 0 ? "" : std::format("{:+}", n); };
        const std::string base(o.base), index = std::string(o.index) + (o.scale == 1 ? "" : "*" + std::to_string(o.scale));
        if (name) {
            if (base.empty() && index.empty()) return s + name->whole();
            return s + name->name + "[" + (base.empty() ? index : base) + plus(name->plus) + "]" + (base.empty() || index.empty() ? "" : "[" + index + "]");
        }
        if (base.empty() && index.empty()) return s + (o.segment_register.empty() ? "ds:" : "") + std::to_string(o.number);
        if (base == "bp" && index.empty()) {
            const auto v = std::ranges::find_if(f_->notes->variables, [&](const ListingNotes::Variable& one) { return !one.in_register && one.at == o.number; });
            if (v != f_->notes->variables.end()) note += "\t;" + v->name;
        }
        return s + "[" + (base.empty() ? index : base) + plus(o.number) + "]" + (base.empty() || index.empty() ? "" : "[" + index + "]");
    }

    std::string open_;                              // the segment that is written to
    const ListedModule::Function* f_ = nullptr;     // the function that is written now
    std::size_t next_line_ = 0;                     // of its lines
    std::uint32_t line_ = 0, file_ = 0;             // the one that was named last
    std::map<std::uint32_t, std::uint32_t> shown_;  // of each file: up to which line it was shown
};

}  // namespace

std::string listing_of_16(const ListedModule& module, const ListingText& text) { return Writer16(module, text).run(); }

}  // namespace cb::build::front
