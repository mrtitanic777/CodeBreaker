#include "build/link/directives.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <span>
#include <string_view>

#include "build/link/fault.hpp"

namespace cb::build::linking {
namespace {

constexpr std::string_view kBlanks = " \t\r\n\x1A";

bool is_blank(char c) { return kBlanks.find(c) != std::string_view::npos; }
char lower(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

// A word of the language and how many of its letters are enough.
struct Word {
    std::string_view full;
    std::size_t least;
};
bool is(std::string_view said, const Word& word) {
    return said.size() >= word.least && said.size() <= word.full.size() && std::ranges::equal(said, word.full.substr(0, said.size()), {}, lower);
}

class Directives {
public:
    Directives(Plan& plan, const ReadFile& read) : plan_(plan), read_(read) {}

    void run(const std::string& text) {
        const std::string outer = std::exchange(text_, text);
        const std::size_t was = std::exchange(at_, 0);
        while (!at_end()) one();
        text_ = outer;
        at_ = was;
    }

private:
    struct Directive {
        Word word;
        void (Directives::*read)();
    };
    struct Option {
        Word word;
        void (Directives::*read)();
    };

    // Text.
    void skip_blanks() {
        while (at_ < text_.size()) {
            if (text_[at_] == '#') at_ = std::min(text_.find('\n', at_), text_.size());
            else if (is_blank(text_[at_])) ++at_;
            else break;
        }
    }
    bool at_end() {
        skip_blanks();
        return at_ >= text_.size();
    }
    bool takes(char c) {
        skip_blanks();
        if (at_ >= text_.size() || text_[at_] != c) return false;
        ++at_;
        return true;
    }
    // Up to a blank, a comma or one of `stops`; or a text in marks.
    std::string word(std::string_view stops = {}) {
        skip_blanks();
        if (at_ < text_.size() && (text_[at_] == '\'' || text_[at_] == '"')) {
            const std::size_t end = text_.find(text_[at_], at_ + 1);
            if (end == std::string::npos) throw Fault(fault::kUnknownDirective, "a text without its closing mark");
            const std::string out = text_.substr(at_ + 1, end - at_ - 1);
            at_ = end + 1;
            return out;
        }
        const std::size_t begin = at_;
        while (at_ < text_.size() && !is_blank(text_[at_]) && text_[at_] != ',' && stops.find(text_[at_]) == std::string_view::npos) ++at_;
        if (at_ == begin) throw Fault(fault::kUnknownDirective, at_ < text_.size() ? "a word is missing before " + text_.substr(at_, 20) : "a word is missing at the end");
        return text_.substr(begin, at_ - begin);
    }
    // The next word is this one: it is taken.
    bool takes(const Word& wanted) {
        skip_blanks();
        const std::size_t was = at_;
        if (at_ < text_.size() && text_[at_] != ',' && is(word("=.({"), wanted)) return true;
        at_ = was;
        return false;
    }
    std::uint32_t number(const std::string& said) {
        const bool is_hex = said.starts_with("0x") || said.starts_with("0X");
        std::uint32_t v = 0;
        const char* const end = said.data() + said.size();
        auto [rest, error] = std::from_chars(said.data() + (is_hex ? 2 : 0), end, v, is_hex ? 16 : 10);
        if (error == std::errc() && rest + 1 == end && (lower(*rest) == 'k' || lower(*rest) == 'm')) v <<= lower(*rest) == 'k' ? 10 : 20, ++rest;
        if (error != std::errc() || rest != end) throw Fault(fault::kUnknownDirective, said + " is not a number");
        return v;
    }
    std::uint32_t value() {
        if (!takes('=')) throw Fault(fault::kUnknownDirective, "a value is missing after an option");
        return number(word());
    }
    std::string text_value() {
        if (!takes('=')) throw Fault(fault::kUnknownDirective, "a value is missing after an option");
        return word();
    }
    template <class One>
    void each(One one) {
        do one();
        while (takes(','));
    }

    // Directives.
    void one() {
        if (takes('@')) {
            const std::string name = word();
            const auto file = read_(name);
            if (!file) throw Fault(fault::kNotFound, "cannot open " + name);
            return run(std::string(as_text(*file)));
        }
        const std::string said = word("=");
        const std::span<const Directive> all = directives();
        const auto found = std::ranges::find_if(all, [&](const Directive& d) { return is(said, d.word); });
        if (found == all.end()) throw Fault(fault::kUnknownDirective, "the directive " + said + " is not known");
        (this->*found->read)();
    }
    static std::span<const Directive> directives() {
        static constexpr Directive kAll[] = {
            {{"format", 4}, &Directives::format},      {{"name", 1}, &Directives::name},           {{"file", 1}, &Directives::file},       {{"library", 1}, &Directives::library},
            {{"libpath", 4}, &Directives::libpath},    {{"option", 2}, &Directives::options},      {{"import", 3}, &Directives::import},   {{"export", 3}, &Directives::exported},
            {{"segment", 3}, &Directives::segment},    {{"order", 3}, &Directives::order},         {{"disable", 4}, &Directives::disable},
        };
        return kAll;
    }

    void format() {
        const std::string said = word();
        if (is(said, {"dos", 3})) {
            plan_.format = takes({"com", 3}) ? Format::DosCom : Format::Dos;
        } else if (is(said, {"raw", 3}) && takes({"bin", 3})) {
            plan_.format = Format::RawBinary;
        } else if (is(said, {"windows", 3})) {
            if (takes({"nt", 2})) plan_.format = takes({"dll", 3}) ? Format::NtLibrary : Format::Nt;
            else if (takes({"vxd", 3})) plan_.format = Format::WindowsDriver;
            else plan_.format = takes({"dll", 3}) ? Format::WindowsLibrary : Format::Windows;
        } else {
            throw Fault(fault::kNotSupported, "this linker does not know the format " + said);
        }
    }
    void name() { plan_.output = word(); }
    void file() {
        each([&] { plan_.objects.push_back(word()); });
    }
    void library() {
        each([&] { plan_.libraries.push_back(word()); });
    }
    void libpath() {
        std::string all = word(";");
        do {
            plan_.library_folders.push_back(all);
        } while (takes(';') && (all = word(";"), true));
    }
    void disable() {
        each([&] { plan_.disabled.insert(static_cast<int>(number(word()))); });
    }
    // a name = module.entry, where the entry is a number or a name
    void import() {
        each([&] {
            ImportedName i;
            i.name = word();
            i.module = word(".");
            if (!takes('.')) i.entry = i.name;
            else if (const std::string which = word(); !which.empty() && std::ranges::all_of(which, [](char c) { return c >= '0' && c <= '9'; })) i.ordinal = static_cast<std::uint16_t>(number(which));
            else i.entry = which;
            plan_.imports.push_back(std::move(i));
        });
    }
    void exported() {
        each([&] {
            PlannedExport e;
            e.name = e.internal = word(".=");
            if (takes('.')) e.ordinal = static_cast<std::uint16_t>(number(word("=")));
            if (takes('=')) e.internal = word();
            for (;;) {
                if (takes({"resident", 3})) e.is_resident = true;
                else if (takes({"nodata", 6})) e.has_no_data = true;
                else if (takes({"internal", 8})) e.is_entry_only = true;
                else break;
            }
            plan_.exports.push_back(std::move(e));
        });
    }
    void segment() {
        each([&] {
            SegmentRule r;
            if (takes({"class", 5})) r.by = SegmentRule::By::Class;
            else if (takes({"type", 4})) r.by = SegmentRule::By::Type;
            r.name = word();
            SegmentTraits& t = r.traits;
            const std::pair<Word, std::pair<std::optional<bool> SegmentTraits::*, bool>> kTraits[] = {
                {{"preload", 2}, {&SegmentTraits::is_preloaded, true}},        {{"loadoncall", 1}, {&SegmentTraits::is_preloaded, false}},
                {{"moveable", 4}, {&SegmentTraits::is_moveable, true}},        {{"fixed", 3}, {&SegmentTraits::is_moveable, false}},
                {{"discardable", 3}, {&SegmentTraits::is_discardable, true}},  {{"nondiscardable", 6}, {&SegmentTraits::is_discardable, false}},
                {{"shared", 2}, {&SegmentTraits::is_shared, true}},            {{"nonshared", 6}, {&SegmentTraits::is_shared, false}},
                {{"readonly", 5}, {&SegmentTraits::is_read_only, true}},       {{"readwrite", 5}, {&SegmentTraits::is_read_only, false}},
                {{"executeonly", 8}, {&SegmentTraits::is_read_only, true}},    {{"executeread", 8}, {&SegmentTraits::is_read_only, false}},
                {{"iopl", 1}, {&SegmentTraits::is_io_privileged, true}},       {{"noiopl", 3}, {&SegmentTraits::is_io_privileged, false}},
                {{"use32", 5}, {&SegmentTraits::is_32, true}},
            };
            for (bool found = true; found;) {
                found = false;
                for (const auto& [w, trait] : kTraits)
                    if (takes(w)) t.*trait.first = trait.second, found = true;
            }
            plan_.segment_rules.push_back(std::move(r));
        });
    }
    void order() {
        while (takes({"clname", 3})) {
            ClassOrder c{.name = word(), .segments = {}};
            while (takes({"segment", 3})) c.segments.push_back(word());
            plan_.order.push_back(std::move(c));
        }
    }

    // Options.
    template <auto Member, auto Value>
    void set() {
        plan_.*Member = Value;
    }
    template <auto Member>
    void set_number() {
        plan_.*Member = value();
    }
    template <auto Member>
    void set_text() {
        plan_.*Member = text_value();
    }
    void map() {
        plan_.map = takes('=') ? word() : std::string();
    }
    void description() { plan_.description = word(); }
    void version() {
        if (!takes('=')) throw Fault(fault::kUnknownDirective, "a value is missing after an option");
        Version v;
        v.major = static_cast<std::uint16_t>(number(word(".")));
        if (takes('.')) v.minor = static_cast<std::uint16_t>(number(word(".")));
        plan_.version = v;
    }
    static std::span<const Option> all_options() {
        using D = Directives;
        static constexpr Option kAll[] = {
            {{"quiet", 1}, &D::set<&Plan::is_quiet, true>},
            {{"map", 1}, &D::map},
            {{"caseexact", 1}, &D::set<&Plan::is_case_exact, true>},
            {{"nocaseexact", 3}, &D::set<&Plan::is_case_exact, false>},
            {{"nodefaultlibs", 3}, &D::set<&Plan::uses_default_libraries, false>},
            {{"undefsok", 3}, &D::set<&Plan::allows_undefined, true>},
            {{"modname", 4}, &D::set_text<&Plan::module_name>},
            {{"description", 3}, &D::description},
            {{"version", 4}, &D::version},
            {{"heapsize", 1}, &D::set_number<&Plan::heap_size>},
            {{"stack", 2}, &D::set_number<&Plan::stack_size>},
            {{"start", 3}, &D::set_text<&Plan::start>},
            {{"alignment", 1}, &D::set_number<&Plan::alignment>},
            {{"resalignment", 8}, &D::set_number<&Plan::resource_alignment>},
            {{"packcode", 5}, &D::set_number<&Plan::packed_code>},
            {{"packdata", 5}, &D::set_number<&Plan::packed_data>},
            {{"resource", 3}, &D::set_text<&Plan::resources>},
            {{"dosseg", 4}, &D::set<&Plan::has_dos_order, true>},
            {{"stub", 4}, &D::set_text<&Plan::stub>},
            {{"stubverbatim", 12}, &D::set<&Plan::stub_as_it_is, true>},
            {{"protmode", 4}, &D::set<&Plan::is_protected_mode_only, true>},
            {{"realmode", 8}, &D::set<&Plan::is_real_mode, true>},
            {{"noapptype", 9}, &D::set<&Plan::has_no_application_type, true>},
            {{"noautodata", 3}, &D::set<&Plan::automatic_data, Plan::AutomaticData::None>},
            {{"oneautodata", 3}, &D::set<&Plan::automatic_data, Plan::AutomaticData::One>},
            {{"manyautodata", 4}, &D::set<&Plan::automatic_data, Plan::AutomaticData::Many>},
            {{"selectorfixups", 14}, &D::set<&Plan::fixes_selectors_only, true>},
            {{"entryoffsets", 12}, &D::set<&Plan::fixes_offsets_by_entry, true>},
        };
        return kAll;
    }
    void options() {
        each([&] {
            const std::string said = word("=");
            const std::span<const Option> all = all_options();
            const auto found = std::ranges::find_if(all, [&](const Option& o) { return is(said, o.word); });
            if (found == all.end()) throw Fault(fault::kUnknownDirective, "the option " + said + " is not known");
            (this->*found->read)();
        });
    }

    Plan& plan_;
    const ReadFile& read_;
    std::string text_;
    std::size_t at_ = 0;
};

}  // namespace

Plan read_directives(const std::string& text, const ReadFile& read) {
    Plan plan;
    Directives(plan, read).run(text);
    return plan;
}

}  // namespace cb::build::linking
