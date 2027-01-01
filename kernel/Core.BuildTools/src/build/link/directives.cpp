#include "build/link/directives.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

#include "build/link/fault.hpp"
#include "build/link/library.hpp"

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
            else if (text_[at_] == '^' && (at_ + 1 == text_.size() || is_blank(text_[at_ + 1]))) ++at_;       // (the line goes on)
            else break;
        }
    }
    bool at_end() {
        skip_blanks();
        return at_ >= text_.size();
    }
    bool ends_line() const {
        const std::size_t next = text_.find_first_not_of(" \t", at_);
        return next == std::string::npos || text_[next] == '\r' || text_[next] == '\n' || text_[next] == ',';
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
            auto file = read_(name);
            if (!file && !std::filesystem::path(name).has_extension()) file = read_(name + ".lnk");
            if (!file) throw Fault(fault::kNotFound, "the file of directives " + name + " is not there");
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
            {{"debug", 1}, &Directives::debug},        {{"runtime", 2}, &Directives::runtime},    {{"commit", 3}, &Directives::commit},       {{"system", 2}, &Directives::system},
            {{"alias", 2}, &Directives::alias}, {{"libfile", 4}, &Directives::first_file}, {{"optlib", 3}, &Directives::optional_library}, {{"sort", 3}, &Directives::sort},
            {{"reference", 3}, &Directives::reference}, {{"path", 1}, &Directives::one_word}, {{"language", 4}, &Directives::one_word}, {{"modtrace", 4}, &Directives::names_only},
            {{"symtrace", 4}, &Directives::names_only}, {{"modfile", 4}, &Directives::names_only},
            {{"begin", 2}, &Directives::overlays}, {{"autosection", 5}, &Directives::overlays}, {{"vector", 1}, &Directives::overlays},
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
            if (takes({"nt", 2})) return format_nt();
            if (takes({"vxd", 3})) {
                plan_.format = Format::WindowsDriver;
                if (takes({"dynamic", 3}) || takes({"virtdevice", 4})) plan_.is_dynamic_driver = true;
                else if (takes({"static", 4}) || takes({"physdevice", 4})) plan_.is_dynamic_driver = false;
                return;
            }
            plan_.format = takes({"dll", 3}) ? Format::WindowsLibrary : Format::Windows;
            if (plan_.format == Format::WindowsLibrary && takes({"initinstance", 5})) plan_.starts_each_instance = true;
            else if (plan_.format == Format::WindowsLibrary) takes({"initglobal", 5});
            if (plan_.format == Format::Windows && takes({"memory", 3})) plan_.runs_in_protected_mode = true;
            if (plan_.format == Format::Windows && takes({"font", 1})) plan_.is_font = true;
        } else {
            not_made(said);
        }
    }
    void format_nt() {
        plan_.format = takes({"dll", 3}) ? Format::NtLibrary : Format::Nt;
        if (plan_.format != Format::NtLibrary) return;
        for (;;) {
            if (takes({"initinstance", 5})) plan_.starts_each_instance = true;
            else if (takes({"terminstance", 5})) plan_.ends_each_instance = true;
            else if (takes({"initthread", 5})) plan_.starts_each_thread = true;
            else if (takes({"termthread", 5})) plan_.ends_each_thread = true;
            else if (!takes({"initglobal", 5}) && !takes({"termglobal", 5})) break;
        }
    }
    // Formats and systems that Open Watcom's linker knows and this one does not make.
    [[noreturn]] static void not_made(const std::string& said) {
        static constexpr std::pair<std::string_view, std::string_view> kOthers[] = {
            {"os2", "make OS/2 programs"}, {"nov", "make NetWare modules"}, {"netware", "make NetWare modules"}, {"elf", "make ELF programs"}, {"linux", "make ELF programs"},
            {"phar", "make programs for Phar Lap's extender"}, {"qnx", "make QNX programs"}, {"dos16m", "make DOS/16M programs"}, {"rdos", "make RDOS programs"}, {"raw", "make Intel HEX files"},
        };
        std::string word = said;
        std::ranges::transform(word, word.begin(), lower);
        const auto other = std::ranges::find_if(kOthers, [&](const auto& o) { return word.starts_with(o.first); });
        const std::string what = other != std::end(kOthers) ? std::string(other->second) : "know " + said;
        throw Fault(fault::kNotSupported, "CodeBreaker's linker does not " + what + ". It makes programs for DOS, 16-bit Windows, Windows NT and 95, and VxD drivers");
    }
    void overlays() { throw Fault(fault::kNotSupported, "CodeBreaker's linker does not make overlays"); }
    // The short names of what is linked most.
    void system() {
        struct System {
            std::string_view name, directives;
            std::vector<std::string> libraries = {};
        };
        const std::vector<std::string> nt{"kernel32", "user32", "gdi32", "advapi32", "comdlg32", "ole32", "oleaut32", "winspool", "shell32", "uuid", "comctl32"};
        const System all[] = {
            {"nt", "runtime console=4.0 format windows nt", nt},
            {"nt_win", "runtime windows=4.0 format windows nt", nt},
            {"win95", "runtime windows=4.0 format windows nt", nt},
            {"nt_dll", "runtime windows=4.0 format windows nt dll", nt},
            {"win_vxd", "format windows vxd"},
            {"windows", "option nocaseexact, stack=8k, heapsize=1k, osname='Windows 16-bit' format windows", {"windows"}},
            {"dos", "format dos"},
            {"com", "format dos com"},
            {"win32", "runtime windows=4.0 format windows nt", nt},
            {"rawbin", "format raw bin"},
        };
        const std::string said = word();
        const auto found = std::ranges::find_if(all, [&](const System& s) { return is(said, {s.name, s.name.size()}); });
        if (found == std::end(all)) not_made(said);
        plan_.system_libraries = found->libraries;
        text_.insert(at_, std::string(" ") += found->directives);       // (what follows may say more of the format)
    }
    void name() { plan_.output = word(); }
    void file() {
        each([&] { plan_.objects.push_back(word()); });
    }
    void first_file() {
        std::size_t at = 0;
        each([&] { plan_.objects.insert(plan_.objects.begin() + static_cast<std::ptrdiff_t>(at++), word()); });
    }
    void library() {
        each([&] { plan_.libraries.push_back(word()); });
    }
    void optional_library() {
        each([&] { plan_.libraries.push_back(plan_.optional_libraries.emplace_back(word())); });
    }
    void libpath() {
        std::string all = word(";");
        do {
            plan_.library_folders.push_back(all);
        } while (takes(';') && (all = word(";"), true));
    }
    void reference() {
        each([&] { plan_.wanted.push_back(word()); });
    }
    // What says something about the linker's own work or messages, not about the program.
    void one_word() { word(); }
    void names_only() {
        each([&] { word(); });
    }
    void alias() {
        each([&] {
            Alias a;
            a.name = word("=");
            a.target = text_value();
            plan_.aliases.push_back(std::move(a));
        });
    }
    // (the order of the names in the map: ours is always that of the modules)
    void sort() {
        takes({"global", 2});
        takes({"alphabetical", 2});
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
                else if (takes({"private", 3})) e.is_private = true;
                else if (takes({"noname", 6})) e.has_no_name = true;
                else if (takes({"data", 4})) e.is_data = true;
                else if (takes({"constant", 8})) e.is_constant = true;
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
                {{"use32", 5}, {&SegmentTraits::is_32, true}},               {{"resident", 3}, {&SegmentTraits::is_resident, true}},
                {{"conforming", 3}, {&SegmentTraits::is_conforming, true}},  {{"nonconforming", 4}, {&SegmentTraits::is_conforming, false}},
                {{"pageable", 4}, {&SegmentTraits::is_pageable, true}},        {{"nonpageable", 6}, {&SegmentTraits::is_pageable, false}},
            };
            for (bool found = true; found;) {
                found = false;
                for (const auto& [w, trait] : kTraits)
                    if (takes(w)) t.*trait.first = trait.second, found = true;
            }
            plan_.segment_rules.push_back(std::move(r));
        });
    }
    // The part of Windows NT that a program is for: windows=4.0
    void runtime() {
        constexpr std::pair<Word, std::uint16_t> kAll[] = {{{"native", 3}, 1}, {{"windows", 3}, 2}, {{"console", 3}, 3}, {{"posix", 3}, 7}, {{"os2", 3}, 5}, {{"dosstyle", 3}, 0}};
        const std::string said = word("=");
        const auto found = std::ranges::find_if(kAll, [&](const auto& k) { return is(said, k.first); });
        if (found == std::end(kAll)) throw Fault(fault::kUnknownDirective, "the runtime " + said + " is not known");
        plan_.subsystem = found->second;
        if (takes('=')) plan_.subsystem_version = version_number();
    }
    void debug() {
        if (!takes({"codeview", 2})) throw Fault(fault::kNotSupported, "CodeBreaker's linker writes information for debuggers in CodeView's form only: debug codeview all");
        takes({"all", 3});
        plan_.has_code_view = true;
    }
    void commit() {
        each([&] {
            if (takes({"stack", 2})) plan_.stack_commit = value();
            else if (takes({"heap", 1})) plan_.heap_commit = value();
            else throw Fault(fault::kUnknownDirective, "commit is for the stack or the heap");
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
    template <auto Member>
    void add_text() {
        (plan_.*Member).push_back(text_value());
    }
    // NAME:REST
    std::pair<std::string, std::string> pair_value() {
        const std::string both = text_value();
        const std::size_t colon = both.find(':');
        if (colon == std::string::npos) throw Fault(fault::kUnknownDirective, both + " is not a pair");
        return {both.substr(0, colon), both.substr(colon + 1)};
    }
    void merge() { plan_.merged_sections.push_back(pair_value()); }
    void flags_of_section() {
        const auto [name, flags] = pair_value();
        plan_.section_flags.emplace_back(name, number("0x" + flags));
    }
    void leave_out_library() { plan_.libraries_left_out.push_back(plain_library_name(text_value())); }
    void map() {
        plan_.map = takes('=') && !ends_line() ? word() : std::string();
    }
    void nothing() {
        if (takes('=')) word();
    }
    // The start may be said twice, but not two of them.
    void start() {
        std::string name = text_value();
        if (!plan_.start.empty() && plan_.start != name) throw Fault(fault::kTwoStarts, "both " + plan_.start + " and " + name + " are to be the start");
        plan_.start = std::move(name);
    }
    void description() { plan_.description = word(); }
    Version version_number() {
        Version v;
        v.major = static_cast<std::uint16_t>(number(word(".")));
        if (takes('.')) v.minor = static_cast<std::uint16_t>(number(word(".")));
        return v;
    }
    template <std::optional<Version> Plan::* Member>
    void version() {
        if (!takes('=')) throw Fault(fault::kUnknownDirective, "a value is missing after an option");
        plan_.*Member = version_number();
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
            {{"version", 4}, &D::version<&Plan::version>},
            {{"osversion", 9}, &D::version<&Plan::system_version>},
            {{"linkversion", 11}, &D::version<&Plan::linker_version>},
            {{"offset", 3}, &D::set_number<&Plan::base>},
            {{"objalign", 4}, &D::set_number<&Plan::section_alignment>},
            {{"heapsize", 1}, &D::set_number<&Plan::heap_size>},
            {{"stack", 2}, &D::set_number<&Plan::stack_size>},
            {{"start", 3}, &D::start},
            {{"alignment", 1}, &D::set_number<&Plan::alignment>},
            {{"resalignment", 8}, &D::set_number<&Plan::resource_alignment>},
            {{"packcode", 5}, &D::set_number<&Plan::packed_code>},
            {{"packdata", 5}, &D::set_number<&Plan::packed_data>},
            {{"resource", 3}, &D::set_text<&Plan::resources>},
            {{"dosseg", 4}, &D::set<&Plan::has_dos_order, true>},
            {{"maxalloc", 8}, &D::set_number<&Plan::most_memory>},
            {{"fullheader", 5}, &D::set<&Plan::has_full_header, true>},
            {{"nostub", 6}, &D::set<&Plan::has_stub, false>},
            {{"osname", 3}, &D::set_text<&Plan::system_name>},
            {{"noextension", 5}, &D::set<&Plan::keeps_names, true>},
            {{"nofarcalls", 5}, &D::set<&Plan::keeps_far_calls, true>},
            {{"farcalls", 3}, &D::set<&Plan::keeps_far_calls, false>},
            {{"noundefsok", 7}, &D::set<&Plan::allows_undefined, false>},
            {{"redefsok", 5}, &D::set<&Plan::allows_two_definitions, true>},
            {{"noredefsok", 7}, &D::set<&Plan::allows_two_definitions, false>},
            {{"upperexports", 12}, &D::set<&Plan::has_upper_case_exports, true>},
            {{"noextdictionary", 6}, &D::set<&Plan::uses_extended_dictionaries, false>},
            {{"likelink", 8}, &D::set<&Plan::is_like_link, true>},
            {{"unusedcomdats", 13}, &D::set<&Plan::leaves_out_functions, true>},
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
            // Of the linker's own work and messages, or of what this linker never does.
            {{"verbose", 1}, &D::nothing},
            {{"cache", 3}, &D::nothing},
            {{"nocache", 5}, &D::nothing},
            {{"statics", 4}, &D::nothing},
            {{"artificial", 3}, &D::nothing},
            {{"mangled", 3}, &D::nothing},
            {{"maxerrors", 4}, &D::nothing},
            {{"namelen", 4}, &D::nothing},
            {{"symfile", 4}, &D::nothing},
            {{"vfremoval", 3}, &D::nothing},
            {{"hllpack", 3}, &D::nothing},
            {{"rwreloccheck", 2}, &D::nothing},
            {{"implib", 4}, &D::nothing},
            {{"oldlibrary", 4}, &D::nothing},
            {{"nostdcall", 5}, &D::nothing},
            // As the command `link` for 32 bits wants it.
            {{"likelink32", 10}, &D::set<&Plan::is_like_link_32, true>},
            {{"rdata", 5}, &D::nothing},
            {{"onedefinition", 13}, &D::set<&Plan::names_first_definition, true>},
            {{"noobjectexports", 15}, &D::set<&Plan::takes_object_exports, false>},
            {{"norelocs", 5}, &D::set<&Plan::has_relocations, false>},
            {{"checksum", 5}, &D::set<&Plan::has_check_sum, true>},
            {{"impfile", 4}, &D::set_text<&Plan::export_list>},
            {{"mergesection", 12}, &D::merge},
            {{"sectionflags", 12}, &D::flags_of_section},
            {{"firstcomdat", 11}, &D::add_text<&Plan::first_functions>},
            {{"headercomment", 13}, &D::add_text<&Plan::comments>},
            {{"leaveoutlib", 11}, &D::leave_out_library},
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
