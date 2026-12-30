#include "build/front/source_listing.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>

namespace cb::build::front {
namespace {

constexpr std::size_t kWidth = 79;

class Pages {
public:
    explicit Pages(const std::tm& when) : when_(when) { begin("  Line#  Source Line                  "); }

    void line(std::string_view s) {
        constexpr int kLines = 64;
        if (used_ == kLines) begin(std::string(38, ' '));
        (out_ += s) += '\n';
        ++used_;
    }
    std::string take() { return std::move(out_); }

private:
    void begin(std::string_view title) {
        constexpr int kHead = 8;
        const std::string margin(71, ' ');
        out_ += "\f\n\n";
        out_ += margin + std::format("PAGE {:3}\n", ++number_);
        out_ += margin + std::format("{:02}-{:02}-{:02}\n", when_.tm_mon + 1, when_.tm_mday, when_.tm_year % 100);
        out_ += margin + std::format("{:02}:{:02}:{:02}\n\n", when_.tm_hour, when_.tm_min, when_.tm_sec);
        (out_ += title) += "CodeBreaker C/C++ Compiler\n";
        used_ = kHead;
    }
    std::tm when_;
    std::string out_;
    int number_ = 0, used_ = 0;
};

// `name. . . . `: the dots stand in the same columns in all lines.
std::string dotted(std::string name) {
    constexpr std::size_t kName = 26;
    name.resize(std::min(name.size(), kName));
    while (name.size() < kName) name += name.size() % 2 == 0 && name.size() + 1 < kName ? '.' : ' ';
    return name;
}

class Writer {
public:
    explicit Writer(const SourceListing& l) : l_(l), pages_(l.when) {}

    std::string run() {
        pages_.line("");
        source();
        if (l_.object != nullptr && l_.notes != nullptr && l_.errors == 0) {
            globals();
            sizes();
        }
        pages_.line("");
        pages_.line(l_.errors == 0 ? "No errors detected" : std::format("{} error{} detected", l_.errors, l_.errors == 1 ? "" : "s"));
        return pages_.take();
    }

private:
    void source() {
        std::string_view rest = l_.text;
        for (std::uint32_t number = 1; !rest.empty(); ++number) {
            const std::size_t end = rest.find('\n');
            std::string_view one = rest.substr(0, end);
            rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
            if (one.ends_with('\r')) one.remove_suffix(1);
            source_line(number, one);
            for (const SourceListing::Said& s : l_.said)
                if (s.line == number) pages_.line("***** " + s.text);
            if (l_.notes == nullptr || l_.errors != 0) continue;
            for (const ListingNotes::Function& f : l_.notes->functions)
                if (f.last_line == number && f.is_of_source && !f.variables.empty()) locals(f);
        }
        for (const SourceListing::Said& s : l_.said)
            if (s.line == 0) pages_.line("***** " + s.text);
        pages_.line("");
    }
    void source_line(std::uint32_t number, std::string_view text) {
        constexpr std::size_t kTab = 8;
        std::string s = std::format("{:7} ", number);
        const std::size_t start = s.size();
        for (const char c : text) {
            if (s.size() == kWidth) {
                pages_.line(s);
                s = std::string(start + 1, ' ');
            }
            if (c != '\t') s += c;
            else do s += ' '; while ((s.size() - start) % kTab != 0 && s.size() < kWidth);
        }
        pages_.line(s);
    }

    void locals(const ListingNotes::Function& f) {
        for (const std::string& s : {std::string(), std::string(), f.name + "  Local Symbols", std::string(), std::string("Name                      Class   Type              Size   OffsetRegister"), std::string()}) pages_.line(s);
        constexpr std::array<std::string_view, 8> kWords = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"}, kBytes = {"al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"};
        for (auto v = f.variables.rbegin(); v != f.variables.rend(); ++v) {
            const std::string start = dotted(v->name) + std::format("{:<33}", v->at >= 0 && !v->in_register ? "param" : "auto");
            if (v->in_register) pages_.line(start + "***       " + std::string((v->size == 1 ? kBytes : kWords).at(static_cast<std::size_t>(v->at) & 7)));
            else pages_.line(start + (v->at < 0 ? std::format("-{:04x} ", -v->at) : std::format(" {:04x}", v->at)));
        }
        pages_.line("");
    }

    void globals() {
        std::vector<const ListingNotes::Name*> all;
        for (const ListingNotes::Name& n : l_.notes->names) all.push_back(&n);
        std::ranges::stable_sort(all, {}, [](const ListingNotes::Name* n) -> const std::string& { return n->name; });
        if (all.empty()) return;
        for (const std::string_view s : {"Global Symbols", "", "Name                      Class   Type              Size   Offset", ""}) pages_.line(s);
        for (const ListingNotes::Name* const n : all) {
            const ObjectFile::Symbol& s = l_.object->symbols.at(static_cast<std::size_t>(n->symbol));
            using Kind = ObjectFile::Symbol::Kind;
            const std::string_view its_class = s.kind == Kind::External ? "extern" : s.kind == Kind::Common ? "common" : s.is_local ? "static" : "global";
            const std::string size = n->size == 0 ? "***" : std::to_string(n->size);
            pages_.line(dotted(n->name) + std::format("{:<8}{:<14}{:>8}    {:>4}", its_class, n->type, size, s.kind == Kind::Defined ? std::format("{:04x}", s.offset) : "***"));
        }
        pages_.line("");
    }
    void sizes() {
        using Kind = ObjectFile::Section::Kind;
        std::uint32_t code = 0, data = 0, zeros = 0;
        for (const ObjectFile::Section& s : l_.object->sections) {
            if (s.kind == Kind::Code) code += s.size();
            if (s.kind == Kind::Data || s.kind == Kind::Constants) data += s.size();
            if (s.kind == Kind::Zero) zeros += s.size();
        }
        pages_.line(std::format("Code size = {:04x} ({})", code, code));
        pages_.line(std::format("Data size = {:04x} ({})", data, data));
        pages_.line(std::format("Bss size  = {:04x} ({})", zeros, zeros));
    }

    const SourceListing& l_;
    Pages pages_;
};

}  // namespace

std::string source_listing(const SourceListing& listing) { return Writer(listing).run(); }

}  // namespace cb::build::front
