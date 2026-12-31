// own_tools.cpp -- see own_tools.hpp.
#include "build/own_tools.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

#include "base/config.hpp"
#include "build/c_library.hpp"
#include "build/library_routines32.hpp"
#include "build/windows_import_library.hpp"
#include "build/x86link/x86link.hpp"
#include "c_library_link.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "symbols/prototypes.hpp"
#include "symbols/windows_headers.hpp"
#include "tool_calls.hpp"

namespace cb::build::own_tools {

namespace {

// How the linker says that a name is nowhere.
constexpr std::string_view kMissing = "error LNK2001";

// What a line of Open Watcom's linker begins with, whole; each may be shortened.
constexpr std::string_view kDirectives[] = {
    "alias",  "anonymousexport", "autosection", "begin",  "commit",  "debug",    "disable", "endlink",   "export",   "file",    "fixedlib", "format",   "import", "include",
    "language", "library",       "libfile",     "libpath", "modfile", "modtrace", "module",  "name",      "namespace", "newsegment", "option", "optlib",   "order",  "path",
    "print",  "reference",       "remark",      "resource", "runtime", "segment", "sort",    "startlink", "symtrace", "system",  "vector",
};

std::string_view first_word(std::string_view text) {
    const auto is_space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
    while (!text.empty()) {
        if (is_space(text.front())) {
            text.remove_prefix(1);
        } else if (text.front() == '#') {       // (a remark)
            text.remove_prefix(std::min(text.find('\n'), text.size()));
        } else {
            return text.substr(0, static_cast<std::size_t>(std::ranges::find_if(text, is_space) - text.begin()));
        }
    }
    return {};
}

bool is_directive(std::string_view word) {
    const std::string w = text::lower(word);
    return !w.empty() && std::ranges::any_of(kDirectives, [&](std::string_view d) { return d.starts_with(w); });
}

}  // namespace

std::map<std::string, std::string> variables() {
    std::map<std::string, std::string> out;
    for (const char* name : {"CL", "LINK", "ML", "INCLUDE", "LIB"})
        if (const auto value = env::get(name)) out[name] = *value;
    return out;
}

bool available() { return tool_calls::calls().available; }

namespace {

// Our own headers, those of the C library and those of Windows, as files that need not be on a disk; each kind in a folder of its own.
class OwnHeaders {
public:
    static const OwnHeaders& of(Processor target) {
        if (target == Processor::i86) {
            static const OwnHeaders made_16(Processor::i86);
            return made_16;
        }
        static const OwnHeaders made_32(Processor::i386);
        return made_32;
    }
    const std::string& folders() const { return folders_; }
    const std::vector<std::pair<std::string, std::string>>& texts() const { return texts_; }     // by whole name
    bool has(std::string_view name) const { return names_.contains(text::replace_all(text::lower(name), "\\", "/")); }

private:
    explicit OwnHeaders(Processor target) {
        const config::Config& settings = config::current();
        const std::filesystem::path lists = symbols::prototypes::HeaderFolders::shipped(settings.checkout_root());
        const std::filesystem::path c = settings.config_root() / "clib" / "include";
        for (const c_library::File& h : c_library::headers()) add(c, h.name, h.text);
        if (target == Processor::i86) {
            const std::filesystem::path windows = lists.parent_path() / "headers16";
            const auto headers = symbols::windows_headers::WindowsHeaders::read16(lists);
            for (const std::string& name : headers.names()) add(windows, name, headers.text(name).value());
            folders_ = fs::to_text(c) + ";" + fs::to_text(windows);
            return;
        }
        const std::filesystem::path windows = lists.parent_path() / "headers";
        const auto headers = symbols::windows_headers::WindowsHeaders::read(lists);
        for (const std::string& name : headers.names()) add(windows, name, headers.text(name).value());
        folders_ = fs::to_text(c) + ";" + fs::to_text(windows);
    }
    void add(const std::filesystem::path& folder, const std::string& name, std::string text) {
        names_.insert(name);
        texts_.emplace_back(fs::to_text(folder / name), std::move(text));
    }

    std::string folders_;
    std::vector<std::pair<std::string, std::string>> texts_;
    std::set<std::string, std::less<>> names_;
};

// Whether the compiler ended at a header that is in none of the program's folders, and that we have.
bool lacks_our_header(const std::string& said, Processor target) {
    static const Regex missing(R"(error C1083: [^']*'([^']+)')");
    const auto m = missing.search(said);
    return m && OwnHeaders::of(target).has(m->group(1));
}

ToolOutcome run_once(Tool tool, Processor target, const std::vector<std::string>& arguments, const std::filesystem::path& folder,
                     const std::map<std::string, std::string>& environment, MemoryFiles* files = nullptr) {
    const bool is_16 = target == Processor::i86;
    const char* const name = tool == Tool::Compiler ? "the compiler" : tool == Tool::Linker ? "the linker" : tool == Tool::Librarian || tool == Tool::ImportLibrarian ? "the librarian" : tool == Tool::Assembler ? "the assembler" : "the resource compiler";
    return tool_calls::run(name, arguments, folder, environment, [&](CbToolRun& given) {
        const tool_calls::Calls& calls = tool_calls::calls();
        switch (tool) {
        case Tool::Linker: return calls.run_own_tool(is_16 ? CB_LINKER_OWN_16 : CB_LINKER_OWN_32, &given);
        case Tool::Librarian: return calls.run_own_tool(is_16 ? CB_LIBRARIAN_OWN_16 : CB_LIBRARIAN_OWN_32, &given);
        case Tool::ImportLibrarian: return calls.run_own_tool(CB_IMPORT_LIBRARIAN_OWN_16, &given);
        case Tool::Assembler: return calls.run_own_tool(CB_ASSEMBLER_X86, &given);
        case Tool::ResourceCompiler: return calls.run_own_tool(is_16 ? CB_RESOURCE_COMPILER_OWN_16 : CB_RESOURCE_COMPILER_OWN_32, &given);
        case Tool::Compiler: break;
        }
        return calls.compile(is_16 ? CB_COMPILER_OWN_16 : CB_COMPILER_OWN_32, &given, nullptr);
    }, files);
}

}  // namespace

namespace {

// Makes the library in the folder.
void make_import_library(const std::string& name, const ImportLibrarySource& source, Processor target, const std::filesystem::path& folder) {
    const std::string stem = name.substr(0, name.size() - 4);
    std::vector<std::string> definitions;
    for (const std::string& text : source.definitions) {
        definitions.push_back(std::format("{}.d{}", stem, definitions.size()));
        fs::write_text(folder / definitions.back(), text);
    }
    const auto done = [&](Tool tool, const std::vector<std::string>& words) {
        const ToolOutcome made = run_once(tool, target, words, folder, {});
        if (made.exit_code != 0) throw Error("the import library " + name + " could not be made: " + made.out + made.err);
    };
    if (target == Processor::i86) {
        std::vector<std::string> words = {"/nologo", name};
        words.insert(words.end(), definitions.begin(), definitions.end());
        done(Tool::ImportLibrarian, words);
        return;
    }
    fs::write_text(folder / (stem + ".c"), source.c);
    done(Tool::Compiler, {"/nologo", "/c", "/w", "/Zl", stem + ".c"});
    std::vector<std::string> words = {"/nologo", "/machine:ix86", "/out:" + name, stem + ".obj"};
    if (!definitions.empty()) words.push_back("/def:" + definitions.front());
    done(Tool::Librarian, words);
}

// What a run lacked and we have, for the next one: always behind the program's own, which are the ones that count.
class Ours {
public:
    Ours(Tool tool, Processor target, std::vector<std::string> arguments, const std::filesystem::path& folder, std::map<std::string, std::string> variables)
        : tool_(tool), target_(target), arguments_(std::move(arguments)), folder_(folder), variables_(std::move(variables)) {}

    ToolOutcome run() { return run_once(tool_, target_, arguments_, folder_, variables_, &headers_); }

    // Adds what these messages miss. Whether there was anything.
    bool add(const std::string& said) {
        if (tool_ != Tool::Compiler && tool_ != Tool::Linker) return false;
        if (target_ == Processor::i86) return add_headers(said) || add_import_libraries(said) || add_c_library(said);
        return add_headers(said) || add_import_libraries(said) || add_c_library(said) || add_routines(said);
    }
    // What to say of it, a line; empty if there is nothing to say.
    std::string remark() const { return c_library_.is_used() && !is_quiet() ? "CodeBreaker's C library is used\n" : ""; }

private:
    bool add_headers(const std::string& said) {
        if (tool_ != Tool::Compiler || !headers_.given.empty() || !lacks_our_header(said, target_)) return false;
        const OwnHeaders& ours = OwnHeaders::of(target_);
        add_folder("INCLUDE", ours.folders());
        for (const auto& [name, text] : ours.texts()) headers_.given.emplace_back(name, ByteView(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
        return true;
    }

    bool add_import_libraries(const std::string& said) {
        static const Regex missing16(R"re(L4051: (.+) : cannot find library)re"), missing32(R"re(LNK1104: cannot open file "([^"]+)")re");
        const Regex& missing = target_ == Processor::i86 ? missing16 : missing32;
        bool any = false;
        for (const std::string_view line : text::lines(said)) {
            const auto m = missing.search(line);
            if (!m) continue;
            const std::string name = text::lower(fs::to_text(std::filesystem::path(std::string(m->group(1))).filename()));
            if (!name.ends_with(".lib") || !asked_.insert(name).second) continue;
            const auto source = windows_import_library(name, target_);
            if (!source) continue;
            if (!place_) {
                place_.emplace("cb-libraries");
                add_folder("LIB", fs::to_text(place_->path()));
            }
            make_import_library(name, *source, target_, place_->path());
            any = true;
        }
        return any;
    }

    bool add_c_library(const std::string& said) {
        const bool was_used = c_library_.is_used();
        if (!c_library_.add(said)) return false;
        if (!was_used) add_folder("LIB", fs::to_text(c_library_.folder()));
        return true;
    }

    // /nologo, on the line, in a file that it names, or in a variable.
    bool is_quiet() const {
        const auto has = [](std::string_view text) { return text::lower(text).find("nologo") != std::string::npos; };
        for (const char* name : {"CL", "LINK"})
            if (const auto v = variables_.find(name); v != variables_.end() && has(v->second)) return true;
        return std::ranges::any_of(arguments_, [&](const std::string& word) {
            if (!word.starts_with('@')) return has(word);
            std::error_code error;
            const std::filesystem::path file = folder_ / fs::from_text(word.substr(1));
            return std::filesystem::is_regular_file(file, error) && has(fs::read_text(file));
        });
    }

    // The program calls what none of its libraries has. (Not in the first run: a library on the line is searched before those the objects ask for, and
    // the program's own go first.)
    bool add_routines(const std::string& said) {
        if (said.find(kMissing) == std::string::npos) return false;
        const std::set<std::string> ours = library_routines32_named(said);
        const std::size_t before = routines_.size();
        routines_.insert(ours.begin(), ours.end());
        if (routines_.size() == before) return false;
        if (before == 0) {
            routines_place_.emplace("cb-routines");
            // (by the way from the folder, where there is one: a path that begins with / would be a switch)
            const std::filesystem::path library = routines_place_->path() / "codebreaker.lib";
            std::error_code error;
            const std::filesystem::path way = std::filesystem::proximate(library, folder_.empty() ? std::filesystem::current_path(error) : folder_, error);
            arguments_.push_back(fs::to_text(error ? library : way));
        }
        fs::write_file(routines_place_->path() / "codebreaker.lib", library_routines32_archive(routines_));
        return true;
    }

    void add_folder(const char* variable, const std::string& folder) {
        std::string& all = variables_[variable];
        all += (all.empty() ? "" : ";") + folder;
    }

    Tool tool_;
    Processor target_;
    std::vector<std::string> arguments_;
    std::filesystem::path folder_;
    std::map<std::string, std::string> variables_;
    MemoryFiles headers_;
    std::set<std::string> asked_, routines_;
    std::optional<fs::ScopedTempDir> place_, routines_place_;
    c_library::LibraryForLink c_library_{target_};
};

}  // namespace

ToolOutcome run(Tool tool, Processor target, const std::vector<std::string>& arguments, const std::filesystem::path& folder,
               const std::map<std::string, std::string>& environment) {
    Ours ours(tool, target, arguments, folder, environment);
    ToolOutcome done = ours.run();
    while (done.exit_code != 0 && ours.add(done.out)) done = ours.run();
    done.out += ours.remark();
    return done;
}

Call call_of(std::span<const std::string> arguments) {
    Call out;
    if (!arguments.empty() && arguments[0] == "--target") {
        const std::string name = arguments.size() < 2 ? "" : text::lower(arguments[1]);
        if (name != "i86" && name != "i386") throw UsageError(std::format("--target is i86 (16-bit) or i386 (32-bit), not '{}'", name));
        if (name == "i86") out.target = Processor::i86;
        out.has_target = true;
        arguments = arguments.subspan(2);
    }
    out.arguments.assign(arguments.begin(), arguments.end());
    return out;
}

bool are_directives(std::span<const std::string> arguments, const std::filesystem::path& folder) {
    if (arguments.empty()) return false;
    const std::string_view first = first_word(arguments[0]);
    if (!first.starts_with('@')) return is_directive(first);
    std::error_code error;
    std::filesystem::path file = folder / fs::from_text(first.substr(1));
    if (!std::filesystem::is_regular_file(file, error)) file.replace_extension(".lnk");
    return std::filesystem::is_regular_file(file, error) && is_directive(first_word(fs::read_text(file)));
}

namespace {

// The words of a link, those of the files that are named with @ among them, and of those that these name. (`depth`: a file may name itself.)
std::vector<std::string> all_words(std::span<const std::string> arguments, const std::filesystem::path& folder, int depth = 8) {
    std::vector<std::string> out;
    for (const std::string& argument : arguments) {
        for (std::string_view rest = argument; !(rest = text::trim(rest)).empty();) {
            if (const char quote = rest.front(); quote == '\'' || quote == '"') {
                const std::size_t end = std::min(rest.find(quote, 1), rest.size());
                out.emplace_back(rest.substr(1, end - 1));
                rest.remove_prefix(std::min(end + 1, rest.size()));
                continue;
            }
            const std::string_view word = rest.substr(0, std::min(rest.find_first_of(" \t\r\n,"), rest.size()));
            rest.remove_prefix(std::max<std::size_t>(word.size(), 1));
            std::error_code error;
            std::filesystem::path file = folder / fs::from_text(word.starts_with('@') ? word.substr(1) : std::string_view());
            if (word.starts_with('@') && !std::filesystem::is_regular_file(file, error)) file.replace_extension(".lnk");
            if (!word.starts_with('@') || depth == 0 || !std::filesystem::is_regular_file(file, error)) {
                if (!word.empty()) out.emplace_back(word);
                continue;
            }
            const std::string said = fs::read_text(file);
            for (const std::string_view line : text::lines(said))
                for (std::string& more : all_words(std::vector<std::string>{std::string(line.substr(0, line.find('#')))}, folder, depth - 1)) out.push_back(std::move(more));
        }
    }
    return out;
}

// The directives name no start for a C program of Windows NT; LINK takes it by itself.
std::string start_of(const std::vector<std::string>& words, const std::filesystem::path& folder) {
    constexpr std::string_view kNt[] = {"nt", "nt_win", "nt_dll", "win95", "win32"};
    const auto is_nt = [&](const std::string& w) { return std::ranges::find(kNt, text::lower(w)) != std::end(kNt); };
    const auto is_start = [](const std::string& w) { return text::lower(w).starts_with("sta") && (w.find('=') != std::string::npos || text::lower(w) == "start"); };
    if (std::ranges::none_of(words, is_nt) || std::ranges::any_of(words, is_start)) return {};
    std::vector<Bytes> objects;
    for (const std::string& word : words) {
        std::filesystem::path file = folder / fs::from_text(word);
        if (!file.has_extension()) file += ".obj";
        std::error_code error;
        if (text::lower(fs::to_text(file.extension())) == ".obj" && std::filesystem::is_regular_file(file, error)) objects.push_back(fs::read_file(file));
    }
    const std::set<std::string> given = c_library::given(objects);
    for (const auto& [mine, start] : {std::pair{"_main", "_mainCRTStartup"}, {"_WinMain@16", "_WinMainCRTStartup"}, {"_DllMain@12", "__DllMainCRTStartup@12"}})
        if (given.contains(mine)) return start;
    return {};
}

// What our linker says of directives that something is missing for.
struct Lacking {
    std::set<std::string> libraries, symbols;
    explicit Lacking(const std::string& said) {
        static const Regex library(R"re(^Warning! W1008: cannot open (.+?) : No such file)re"), symbol(R"re(^Error! E2028: (.+) is an undefined reference)re");
        for (const std::string_view line : text::lines(said)) {
            if (const auto m = library.search(line)) libraries.emplace(m->group(1));
            else if (const auto s = symbol.search(line)) symbols.emplace(s->group(1));
        }
    }
};

}  // namespace

ToolOutcome link_directives(const std::vector<std::string>& arguments, const std::filesystem::path& folder, const std::map<std::string, std::string>& environment) {
    std::vector<std::string> given = arguments;
    std::map<std::string, std::string> variables = environment;
    const std::vector<std::string> words = all_words(arguments, folder);
    if (const std::string start = start_of(words, folder); !start.empty()) given.push_back("option start=" + start);
    ToolOutcome done = x86link::link(given, folder, variables);
    if (done.exit_code == 0) return done;

    // (the names of the libraries say how wide the program is)
    const std::set<std::string> first = Lacking(done.err).libraries;
    const auto is_for = [&](Processor p) {
        return std::ranges::any_of(first, [&](const std::string& name) { return text::lower(name) != "oldnames.lib" && c_library::stands_in_for(name, p); });
    };
    const bool is_nt = std::ranges::any_of(words, [](const std::string& w) { return text::lower(w).starts_with("nt") || text::lower(w).starts_with("win95") || text::lower(w) == "win32"; });
    const Processor target = is_for(Processor::i386) || (is_nt && !is_for(Processor::i86)) ? Processor::i386 : Processor::i86;
    // (an object for 16-bit Windows asks for the same library as one for DOS)
    const auto says = [&](std::string_view word) { return std::ranges::any_of(words, [&](const std::string& w) { return text::lower(w) == word; }); };
    const c_library::System system16 = !says("windows") ? c_library::System::Dos : says("dll") ? c_library::System::Windows16Library : c_library::System::Windows16;
    c_library::LibraryForLink c_library(target, target == Processor::i86 ? std::optional(system16) : std::nullopt);
    const fs::ScopedTempDir place("cb-libraries");
    const auto add_folder = [&](const std::filesystem::path& more) {
        std::string& all = variables["LIB"];
        all += (all.empty() ? "" : ";") + fs::to_text(more);
    };
    add_folder(place.path());
    std::set<std::string> made;
    const auto make = [&](const std::string& name, const std::optional<ImportLibrarySource>& source) {
        if (!source || !made.insert(name).second) return false;
        make_import_library(name, *source, target, place.path());
        return true;
    };
    // The libraries that `system` stands for are not said to be missing: only the functions are. In 32 bits each function is named by a directive.
    std::set<std::string> asked;
    const auto windows16 = [&](const std::set<std::string>& symbols) {
        const auto source = windows_import_library("libw.lib", target);
        const auto has = [&](const std::string& symbol) {
            return std::ranges::any_of(source->definitions, [&](const std::string& d) { return d.find("    " + text::upper(symbol) + " ") != std::string::npos; });
        };
        return source && std::ranges::any_of(symbols, has) && make("windows.lib", source);
    };
    const auto windows32 = [&](const Lacking& lacking) {
        constexpr std::string_view kSystems[] = {"kernel32", "user32", "gdi32", "advapi32", "comdlg32", "ole32", "oleaut32", "winspool", "shell32", "comctl32"};
        constexpr std::string_view kAddress = "__imp_";
        std::set<std::string> symbols, all;
        for (const std::string& s : lacking.symbols) symbols.insert(s.starts_with(kAddress) ? s.substr(kAddress.size()) : s);
        for (const std::string_view name : kSystems) all.insert(std::string(name) + ".lib");
        for (const std::string& name : lacking.libraries) all.insert(text::lower(name));
        bool any = false;
        for (const std::string& library : all)
            for (const WindowsImport& i : windows_imports32(library)) {
                if (!symbols.contains(i.symbol) || !asked.insert(i.symbol).second) continue;
                given.push_back(std::format("import '{}' '{}'.'{}'", i.symbol, i.dll, i.name));
                any = true;
            }
        return any;
    };
    while (done.exit_code != 0) {
        const Lacking lacking(done.err);
        const bool was_used = c_library.is_used();
        bool any = c_library.add(lacking.libraries, lacking.symbols);
        if (!was_used && c_library.is_used()) add_folder(c_library.folder());
        for (const std::string& library : lacking.libraries) {
            const std::string name = text::lower(fs::to_text(fs::from_text(library).filename()));
            // (one whose functions are named by directives has to be there, with nothing in it)
            const bool has_directives = target == Processor::i386 && !windows_imports32(name).empty();
            any |= make(name, has_directives ? ImportLibrarySource{} : windows_import_library(name, target));
        }
        any |= target == Processor::i86 ? windows16(lacking.symbols) : windows32(lacking);
        if (!any) break;
        done = x86link::link(given, folder, variables);
    }
    if (c_library.is_used() && std::ranges::none_of(words, [](const std::string& w) { return !w.empty() && std::string_view("quiet").starts_with(text::lower(w)); })) done.out += "CodeBreaker's C library is used\n";
    return done;
}

}  // namespace cb::build::own_tools
