#include "build/front/librarian.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <string_view>
#include <utility>

#include "build/front/archive.hpp"
#include "build/front/dll_exports.hpp"
#include "build/front/dll_library.hpp"
#include "build/front/link_line.hpp"
#include "build/front/link_words.hpp"
#include "build/switch_word.hpp"

namespace cb::build::front {
namespace {

using Bytes = std::vector<std::uint8_t>;

struct Symbol {
    enum class Kind : std::uint8_t {
        Defined,
        OneOfMany,      // in a section that may be there more than once
        Common,         // a variable without a first value
    };
    std::string name;
    Kind kind = Kind::Defined;
};

// The names an object file gives to others. Nothing: it is no object file for these processors.
std::optional<std::vector<Symbol>> symbols_of(const Bytes& object) {
    constexpr std::size_t kHeader = 20, kSection = 40, kSymbol = 18;
    constexpr std::uint32_t kProcessor = 0x14C, kMayRepeat = 0x1000, kExternal = 2, kWeak = 105;
    const auto number = [&](std::size_t at, int size) {
        std::uint32_t v = 0;
        for (int i = 0; i < size; ++i) v |= static_cast<std::uint32_t>(object[at + static_cast<std::size_t>(i)]) << (8 * i);
        return v;
    };
    if (object.size() < kHeader || number(0, 2) != kProcessor) return std::nullopt;
    const std::size_t sections = number(2, 2), table = number(8, 4), count = number(12, 4), first_section = kHeader + number(16, 2);
    if (first_section + sections * kSection > object.size() || table > object.size() || count > (object.size() - table) / kSymbol) return std::nullopt;
    const std::size_t names = table + count * kSymbol;
    std::vector<Symbol> out;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t at = table + i * kSymbol;
        i += object[at + 17];       // (what follows it is more about the same symbol)
        const std::uint32_t section = number(at + 12, 2);
        // (a weak one gives its name, too: it has another to take. So are the older names in OLDNAMES.LIB.)
        const bool is_weak = object[at + 16] == kWeak && section == 0;
        if (!is_weak && (object[at + 16] != kExternal || (section == 0 && number(at + 8, 4) == 0))) continue;
        std::size_t from = at, end = at + 8;
        if (number(at, 4) == 0) {
            from = names + number(at + 4, 4);
            end = object.size();
        }
        if (from > end) return std::nullopt;
        const auto start = object.begin() + static_cast<std::ptrdiff_t>(from);
        Symbol s{std::string(start, std::find(start, object.begin() + static_cast<std::ptrdiff_t>(end), 0))};
        if (is_weak) s.kind = Symbol::Kind::Defined;
        else if (section == 0) s.kind = Symbol::Kind::Common;
        else if (section <= sections && (number(first_section + (section - 1) * kSection + 36, 4) & kMayRepeat) != 0) s.kind = Symbol::Kind::OneOfMany;
        out.push_back(std::move(s));
    }
    return out;
}

// What it has for the linker: options. (symbols_of has looked at it.)
std::string options_in(const Bytes& object) {
    constexpr std::size_t kHeader = 20, kSection = 40;
    const std::string all(object.begin(), object.end());
    const auto number = [&](std::size_t at, int size) {
        std::size_t v = 0;
        for (int i = 0; i < size; ++i) v |= static_cast<std::size_t>(object[at + static_cast<std::size_t>(i)]) << (8 * i);
        return v;
    };
    std::string out;
    for (std::size_t i = 0, at = kHeader + number(16, 2); i < number(2, 2); ++i, at += kSection)
        if (all.compare(at, 8, ".drectve") == 0) out += all.substr(std::min(number(at + 20, 4), all.size()), number(at + 16, 4)) + " ";
    return out;
}

struct Member {
    ArchiveMember file;
    std::string library;        // it was in; empty: an object file of the command line
    std::string said() const { return library.empty() ? file.name : library + "(" + file.name + ")"; }
};

class Librarian {
public:
    explicit Librarian(const Host& host) : host_(host) {}

    Compiled run(const std::vector<std::string>& arguments) {
        for (const std::string& a : arguments) {
            if (!a.starts_with('@')) {
                argument(a);
            } else if (const auto text = host_.read(a.substr(1))) {
                for (const std::string& w : words_of(*text)) argument(w);
            } else {
                cannot_open(a.substr(1));
            }
        }
        if (!has_failed_) work();
        if (has_failed_) out_.exit_code = exit_code_of_link(out_.out);
        return std::move(out_);
    }

private:
    void say(const std::string& line) { out_.out += line + "\n"; }
    void fail(const std::string& line) {
        say(line);
        has_failed_ = true;
    }
    void cannot_open(const std::string& file) { fail("LIB : error LNK1104: cannot open file \"" + file + "\""); }

    void argument(const std::string& a) {
        if (!is_switch_word(a)) {
            files_.push_back(a);
            return;
        }
        const std::size_t colon = std::min(a.find(':'), a.size());
        const std::string name = lower_case(std::string_view(a).substr(1, colon - 1)), value = colon == a.size() ? "" : a.substr(colon + 1);
        const bool needs_value = name == "out" || name == "remove" || name == "extract";
        const bool is_of_dll = colon < a.size() && (name == "def" || name == "export" || name == "include" || name == "name");
        if ((needs_value && value.empty()) || (name == "list" && !value.empty())) {
            fail("LIB : error LNK1117: syntax error in option \"" + a.substr(1) + "\"");
        } else if (name == "out") {
            made_ = value;
        } else if (name == "remove") {
            removed_.push_back(value);
        } else if (name == "extract") {
            extracted_.push_back(value);
        } else if (name == "list") {
            is_listed_ = true;
        } else if (is_of_dll) {
            if (name == "def") {
                is_of_dll_ = true;
                dll_.definitions = value;
            } else if (name == "name") {
                dll_.name = value;
            } else {
                (name == "export" ? dll_.exports : dll_.wanted).push_back(value);
            }
        } else if (name == "machine" && !value.empty()) {
            if (lower_case(value) == "ix86" || lower_case(value) == "i386") has_machine_ = true;
            else say("LIB : warning LNK4012: invalid value \"" + value + "\", must be IX86, MIPS, or M68K; option ignored");
        } else if (name == "debugtype") {
            has_debug_information_ = lower_case(value) != "coff";
        } else if (name != "nologo" && name != "name" && name != "verbose" && name != "machine" && name != "subsystem") {
            say("LIB : warning LNK4044: unrecognized option \"" + a.substr(1) + "\"; ignored");
        }
    }

    void work() {
        if (files_.empty() && !is_of_dll_) return;
        read_files();
        if (has_failed_) return;
        if (is_of_dll_) {
            library_of_dll();
            return;
        }
        if (!extracted_.empty()) {
            extract();
            return;
        }
        for (const std::string& name : removed_)
            if (std::erase_if(members_, [&](const Member& m) { return is_same(m, name); }) == 0) say("LIB : warning LNK4014: cannot find member object " + name);
        if (is_listed_) {
            for (const Member& m : members_) say(m.file.name);
            if (made_.empty() && removed_.empty() && files_.size() == 1) return;
        }
        index();
        // (the member that was named first stands last, as LIB puts them)
        std::vector<ArchiveMember> all;
        for (Member& m : members_) all.push_back(std::move(m.file));
        std::ranges::reverse(all);
        std::string made = made_;
        if (made.empty()) made = files_[0].substr(0, files_[0].size() - extension(files_[0]).size()) + ".lib";
        if (!host_.write(made, make_archive(all))) cannot_open(made);
    }

    void library_of_dll() {
        for (const Member& m : members_) {
            ObjectNames names{m.said(), {}, {}};
            const std::vector<Symbol> symbols = *symbols_of(m.file.bytes);
            for (const Symbol& s : symbols) names.defined.push_back(s.name);
            if (m.library.empty()) names.for_linker = options_in(m.file.bytes);
            (m.library.empty() ? dll_.objects : dll_.libraries).push_back(std::move(names));
        }
        if (dll_.objects.empty() && !has_machine_) say("LIB : warning LNK4068: /MACHINE not specified; defaulting to IX86");
        if (dll_.objects.empty() && !dll_.libraries.empty()) say("LIB : warning LNK4001: no object files specified; libraries used");
        if (!extracted_.empty()) return fail("LIB : error LNK1131: no library file specified");
        const auto without_ending = [](const std::string& file) { return file.substr(0, file.size() - extension(file).size()); };
        const std::string from = !dll_.definitions.empty() ? dll_.definitions : dll_.objects.empty() ? "" : dll_.objects[0].file;
        dll_.library = !made_.empty() || from.empty() ? made_ : without_ending(from) + ".lib";
        DllDefinitions definitions;
        if (!dll_.definitions.empty()) {
            const auto text = host_.read(dll_.definitions);
            if (!text) return cannot_open(dll_.definitions);
            definitions = read_dll_definitions(*text, dll_.definitions);
        }
        if (!definitions.is_wrong) {
            if (dll_.library.empty()) return fail("LIB : error LNK1159: no output file specified");
            complete(definitions, dll_);
        }
        for (const std::string& line : definitions.said) say(line);
        has_failed_ |= definitions.is_wrong;
        if (has_failed_) return;
        const std::string for_dll = without_ending(dll_.library) + ".exp";
        say("   Creating library " + dll_.library + " and object " + for_dll + " ...");
        if (!host_.write(dll_.library, import_library_of(definitions.dll, has_debug_information_))) cannot_open(dll_.library);
        else if (!host_.write(for_dll, exports_object_of(definitions.dll))) cannot_open(for_dll);
    }

    static bool is_same(const Member& m, const std::string& name) { return lower_case(m.file.name) == lower_case(name); }

    // Object files first, then what the libraries hold; an object file takes the place of the member of its name.
    void read_files() {
        std::vector<Member> held;
        for (const std::string& file : files_) {
            const auto text = host_.read(file);
            if (!text) {
                cannot_open(file);
                return;
            }
            if (auto archive = read_archive(*text)) {
                std::ranges::reverse(*archive);
                for (ArchiveMember& m : *archive) held.push_back({std::move(m), file});
            } else if (std::ranges::any_of(members_, [&](const Member& m) { return is_same(m, file); })) {
                say(file + " : warning LNK4042: object specified more than once; extras ignored");
            } else {
                members_.push_back({{file, {text->begin(), text->end()}, {}, "100666"}, ""});
            }
        }
        const std::size_t objects = members_.size();
        for (std::size_t i = 0; i < objects; ++i)
            if (std::erase_if(held, [&](const Member& m) { return is_same(m, members_[i].file.name); }) != 0) say("Replacing " + members_[i].file.name);
        members_.insert(members_.end(), std::move_iterator(held.begin()), std::move_iterator(held.end()));
        for (const Member& m : members_)
            if (!symbols_of(m.file.bytes)) fail(m.said() + " : error LNK1136: invalid or corrupt file");
    }

    void extract() {
        for (const std::string& name : extracted_) {
            const auto found = std::ranges::find_if(members_, [&](const Member& m) { return is_same(m, name); });
            if (found == members_.end()) {
                say("LIB : warning LNK4014: cannot find member object " + name);
                continue;
            }
            const std::string to = made_.empty() ? name : made_;
            if (!host_.write(to, found->file.bytes)) cannot_open(to);
        }
    }

    // Which member the library gives for a name: the first that defines it.
    void index() {
        struct Place {
            Member* member;
            Symbol::Kind kind;
        };
        std::map<std::string, Place> places;
        for (Member& m : members_) {
            const std::vector<Symbol> symbols = *symbols_of(m.file.bytes);
            for (const Symbol& s : symbols) {
                const auto [at, is_new] = places.try_emplace(s.name, Place{&m, s.kind});
                if (is_new) continue;
                if (at->second.kind == Symbol::Kind::Common && s.kind != Symbol::Kind::Common) at->second = {&m, s.kind};
                else if (at->second.kind == Symbol::Kind::Defined && s.kind == Symbol::Kind::Defined) say(m.said() + " : warning LNK4006: " + s.name + " already defined in " + at->second.member->said() + "; second definition ignored");
            }
        }
        for (const auto& [name, place] : places) place.member->file.symbols.push_back(name);
    }

    const Host& host_;
    Compiled out_;
    std::vector<std::string> files_, removed_, extracted_;
    std::string made_;
    DllLibraryRequest dll_;
    bool is_listed_ = false, has_failed_ = false, is_of_dll_ = false, has_machine_ = false, has_debug_information_ = false;
    std::vector<Member> members_;       // in the order LIB lists them
};

}  // namespace

Compiled run_librarian(const std::vector<std::string>& arguments, Machine machine, const Host& host) {
    return machine == Machine::Bits16 ? run_librarian16(arguments, host) : Librarian(host).run(arguments);
}

}  // namespace cb::build::front
