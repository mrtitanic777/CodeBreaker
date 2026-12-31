#include "source/plain_names.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <set>

#include "core/regex.hpp"
#include "core/text.hpp"
#include "plain_names_internal.hpp"

namespace cb::source::plain_names {

namespace internal {

namespace {
bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }
}  // namespace

std::vector<Token> tokens(std::string_view s) {
    std::vector<Token> out;
    for (std::size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '"' || c == '\'') {
            ++i;
            while (i < s.size() && s[i] != c && s[i] != '\n') i += s[i] == '\\' ? 2 : 1;
            ++i;
        } else if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            const std::size_t end = s.find("*/", i + 2);
            i = end == std::string_view::npos ? s.size() : end + 2;
        } else if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            i = std::min(s.find('\n', i), s.size());
        } else if (word_char(c)) {
            std::size_t j = i;
            while (j < s.size() && word_char(s[j])) ++j;
            out.push_back({i, s.substr(i, j - i), std::isdigit(static_cast<unsigned char>(c)) != 0});
            i = j;
        } else {
            ++i;
        }
    }
    return out;
}

std::string edited(std::string_view text, const std::vector<Edit>& edits) {
    std::string out;
    out.reserve(text.size() + edits.size() * 16);
    std::size_t from = 0;
    for (const Edit& e : edits) {
        out.append(text.substr(from, e.at - from));
        out += e.text;
        from = e.at + e.length;
    }
    out.append(text.substr(from));
    return out;
}

void Names::use(std::string_view text) {
    for (const Token& t : tokens(text))
        if (!t.number) used_.emplace(t.text);
}

std::string Names::unused(const std::string& wanted) {
    std::string name = wanted;
    for (int n = 2; used_.contains(name); ++n) name = std::format("{}{}{}", wanted, std::isdigit(static_cast<unsigned char>(wanted.back())) != 0 ? "_" : "", n);
    used_.insert(name);
    return name;
}

std::map<std::string, PassedAs> passed_as(const readable::Sdk& sdk, std::string_view text) {
    static const Regex bare(R"(^\s*(?:\([^()]*\)\s*)?&?([A-Za-z_]\w*)\s*(?:/\*.*\*/\s*)?$)");
    std::map<std::string, PassedAs> out;
    for (const readable::Call& call : readable::calls(text)) {
        const symbols::prototypes::Prototype* p = sdk.prototype(call.function);
        if (p == nullptr) continue;
        for (std::size_t k = 0; k < call.args.size() && k < p->parameters.size(); ++k) {
            const auto m = bare.search(call.args[k]);
            if (!m) continue;
            PassedAs& as = out[std::string(m->group(1))];
            as.names.insert(p->parameters[k].name);
            as.types.insert(call.args[k].find('&') == std::string::npos ? p->parameters[k].type : "&");
        }
    }
    return out;
}

}  // namespace internal

using internal::Edit;
using internal::Names;
using internal::Token;

namespace {

// ---- names of functions ----------------------------------------------------------------------------------------------------------

constexpr std::string_view kPlaceholder = "sub_";

// What tells little about the function that calls it: every kind of function does.
bool says_little(const std::string& api) {
    static const std::set<std::string, std::less<>> common = {
        "GetLastError", "SetLastError", "CloseHandle", "LocalFree", "LocalAlloc", "GlobalFree", "GlobalAlloc", "GlobalLock", "GlobalUnlock", "HeapAlloc", "HeapFree",
        "GetProcessHeap", "RtlAllocateHeap", "RtlFreeHeap", "EnterCriticalSection", "LeaveCriticalSection", "RtlEnterCriticalSection", "RtlLeaveCriticalSection",
        "lstrlen", "lstrcpy", "lstrcat", "lstrcpyn", "strlen", "strcpy", "strcat", "wcslen", "wcscpy", "wcscat", "memcpy", "memset", "memmove", "malloc", "free",
        "RtlUnwind", "DbgPrint", "RegCloseKey", "SetEvent", "wsprintf", "sprintf", "ExAllocatePoolWithTag", "ExFreePool", "KfAcquireSpinLock", "KfReleaseSpinLock",
        "KeAcquireSpinLock", "KeReleaseSpinLock", "RtlNtStatusToDosError", "NtClose", "ZwClose", "Sleep", "OutputDebugString", "InterlockedExchange"};
    return common.contains(api);
}

// What tells nothing at all: the glue of the thunk compiler (`SMapLS_IP_EBP_8`).
bool says_nothing(std::string_view api) {
    return api.starts_with("SMapLS") || api.starts_with("SUnMapLS") || api.starts_with("MapSL") || api.starts_with("MapLS");
}

// `CreateFileA` -> `CreateFile`
std::string without_character_set(std::string_view api) {
    std::string base(api);
    if (base.size() > 2 && (base.back() == 'A' || base.back() == 'W') && std::islower(static_cast<unsigned char>(base[base.size() - 2])) != 0) base.pop_back();
    while (base.starts_with('_')) base.erase(0, 1);
    return base;
}

std::string shown(std::string_view message) {
    std::string out;
    for (const char c : message.substr(0, 60)) out += text::is_printable(static_cast<unsigned char>(c)) ? c : ' ';
    if (message.size() > 60) out += "...";
    return text::replace_all(text::replace_all(std::string(text::trim(out)), "*/", "* /"), "/*", "/ *");
}

// How many arguments the conversions of a printf-style format take; 0 for a text with none.
std::size_t conversions(std::string_view format) {
    std::size_t n = 0;
    for (std::size_t i = 0; i + 1 < format.size(); ++i) {
        if (format[i] != '%') continue;
        if (format[++i] == '%') continue;
        while (i < format.size() && (std::isdigit(static_cast<unsigned char>(format[i])) != 0 || std::string_view("-+ #.*hlwLI").find(format[i]) != std::string_view::npos)) {
            if (format[i] == '*') ++n;
            ++i;
        }
        if (i >= format.size() || std::string_view("diouxXeEfgGcCsSpn").find(format[i]) == std::string_view::npos) return 0;
        ++n;
    }
    return n;
}

std::optional<std::uint32_t> address_literal(std::string_view word) {
    if (word.size() < 6 || !word.starts_with("0x")) return std::nullopt;
    return text::parse_int<std::uint32_t>(word.substr(2), 16);
}

struct Function {
    std::string name;                    // as the texts call it
    std::string named;                   // the name worked out ("" for one that has a name, or none yet)
    std::string why;
    std::uint64_t address = 0;
    std::vector<std::string> imports;    // what it calls outside the program, each once, first met first, without A or W
    std::vector<std::string> strings;    // the texts it refers to, each once
    std::vector<std::size_t> callers, callees;
    bool address_taken = false;
    bool placeholder = false;
};

class FunctionNamer {
public:
    FunctionNamer(const Program& program, const Evidence& evidence, Names& names) : program_(program), evidence_(evidence), names_(names) { read(); }

    // {the decompiler's name: ours}, and why each.
    std::vector<Function> run() {
        suggested();
        from_the_file();
        printf_like();
        by_evidence();
        by_relations();
        return std::move(functions_);
    }

private:
    void read() {
        for (const std::string& name : program_.order) {
            if (program_.texts.find(name) == nullptr || index_.contains(name)) continue;
            index_[name] = functions_.size();
            Function f;
            f.name = name;
            f.placeholder = is_placeholder(name);
            functions_.push_back(std::move(f));
        }
        for (const auto& [address, name] : program_.places)
            if (const auto at = index_.find(name); at != index_.end() && functions_[at->second].address == 0) {
                functions_[at->second].address = address;
                by_address_.emplace(static_cast<std::uint32_t>(address), at->second);
            }
        // (what the header declares and no text defines is another program's)
        static const Regex declared(R"(^\w[\w \*]*?\b(\w+)\(\);)", RegexFlags::Multiline);
        std::set<std::string> outside;
        declared.for_each_match(program_.header, [&](const RegexMatch& m) {
            if (!index_.contains(std::string(m.group(1)))) outside.emplace(m.group(1));
            return true;
        });
        for (std::size_t i = 0; i < functions_.size(); ++i) {
            const std::string& text = *program_.texts.find(functions_[i].name);
            std::set<std::string> seen;
            std::set<std::size_t> called;
            for (const readable::Call& call : readable::calls(text)) {
                if (const auto at = index_.find(call.function); at != index_.end()) {
                    if (at->second != i && called.insert(at->second).second) {
                        functions_[i].callees.push_back(at->second);
                        functions_[at->second].callers.push_back(i);
                    }
                    if (functions_[at->second].placeholder && at->second != i) note_format(at->second, call);
                } else if (outside.contains(call.function) || evidence_.sdk->prototype(call.function) != nullptr) {
                    const std::string api = without_character_set(call.function);
                    if (seen.insert(api).second) functions_[i].imports.push_back(api);
                }
            }
            std::set<std::uint32_t> looked;
            for (const Token& t : internal::tokens(text)) {
                const auto address = t.number ? address_literal(t.text) : std::nullopt;
                if (!address || !looked.insert(*address).second) continue;
                if (const auto at = by_address_.find(*address); at != by_address_.end()) functions_[at->second].address_taken = true;
                else if (auto found = evidence_.string_at(*address)) functions_[i].strings.push_back(std::move(found->text));
            }
            for (const std::string& api : functions_[i].imports) ++uses_of_import_[api];
            for (const std::string& s : functions_[i].strings) ++uses_of_string_[s];
        }
    }

    // A call of one of the program's own functions with a printf-style format in it and just the arguments the format takes.
    struct Formats {
        std::map<std::size_t, std::size_t> right;   // which argument the format is -> calls that fit
        std::size_t wrong = 0;
    };
    void note_format(std::size_t target, const readable::Call& call) {
        for (std::size_t k = 0; k < call.args.size() && k < 4; ++k) {
            const std::vector<Token> words = internal::tokens(call.args[k]);
            const auto address = words.empty() ? std::nullopt : address_literal(words.back().text);
            const auto found = address ? evidence_.string_at(*address) : std::nullopt;
            const std::size_t takes = found ? conversions(found->text) : 0;
            if (takes == 0) continue;
            if (call.args.size() == k + 1 + takes) ++formats_[target].right[k];
            else ++formats_[target].wrong;
            return;
        }
    }

    void give(std::size_t i, const std::string& wanted, std::string why) {
        functions_[i].named = names_.unused(wanted);
        functions_[i].why = std::move(why);
    }
    bool open(std::size_t i) const { return functions_[i].placeholder && functions_[i].named.empty(); }

    // Where the program starts, and the functions its data holds the addresses of (a table of them).
    void from_the_file() {
        const formats::pe::Image& image = *evidence_.image;
        const auto base = static_cast<std::uint32_t>(image.header().image_base);
        if (const auto entry = image.entry_va())
            if (const auto at = by_address_.find(static_cast<std::uint32_t>(*entry)); at != by_address_.end() && open(at->second))
                give(at->second, image.header().is_dll() ? "dll_entry" : "program_entry", "Windows starts it here");
        for (const formats::pe::Section& s : image.sections()) {
            if (s.is_code() || s.name == ".rsrc" || s.name == ".reloc") continue;
            const ByteView held = image.section_data(s);
            for (std::size_t i = 0; i + 4 <= held.size(); i += 4) {
                const std::uint32_t v = std::uint32_t{held[i]} | std::uint32_t{held[i + 1]} << 8 | std::uint32_t{held[i + 2]} << 16 | std::uint32_t{held[i + 3]} << 24;
                if (v < base) continue;
                if (const auto at = by_address_.find(v); at != by_address_.end()) functions_[at->second].address_taken = true;
            }
        }
    }

    void suggested() {
        for (const auto& [address, name] : evidence_.suggested)
            if (const auto at = by_address_.find(address); at != by_address_.end() && open(at->second)) give(at->second, text::sanitize_identifier(name.name), name.why);
    }

    void printf_like() {
        for (const auto& [target, formats] : formats_) {
            if (!open(target) || formats.right.size() != 1) continue;
            const auto& [argument, calls] = *formats.right.begin();
            if (calls < 2 || formats.wrong * 10 > calls) continue;
            give(target, argument == 0 ? "print_format" : "format_to", std::format("{} calls give it a printf-style text and what the text asks for", calls));
        }
    }

    void by_evidence() {
        static const Regex returns(R"(^[^{]*\{\s*return (?:\(\w+(?: \*)?\))?(-?)(0x[0-9a-f]+|\d+);\s*\}\s*$)");
        for (std::size_t i = 0; i < functions_.size(); ++i) {
            if (!open(i)) continue;
            const Function& f = functions_[i];
            // a message only this function has
            const std::string* message = nullptr;
            for (const std::string& s : f.strings)
                if (uses_of_string_.at(s) == 1 && text::trim(s).find(' ') != std::string_view::npos && words_as_name(s).size() >= 6) {
                    message = &s;
                    break;
                }
            if (message != nullptr) {
                give(i, "msg_" + words_as_name(*message), "only it uses \"" + shown(*message) + "\"");
                continue;
            }
            // the imports the fewest others call
            std::vector<std::string> apis;
            for (const bool little : {false, true}) {
                for (const std::string& api : f.imports)
                    if (says_little(api) == little && !says_nothing(api)) apis.push_back(api);
                if (!apis.empty()) break;
            }
            if (!apis.empty()) {
                std::vector<std::string> rare = apis;
                std::ranges::stable_sort(rare, {}, [&](const std::string& a) { return uses_of_import_.at(a); });
                rare.resize(std::min<std::size_t>(rare.size(), 2));
                if (rare.size() == 2 && rare[0].size() + rare[1].size() > 44) rare.pop_back();
                std::string name = "do";
                for (const std::string& api : apis)   // (in the order it calls them)
                    if (std::ranges::find(rare, api) != rare.end()) name += "_" + api;
                std::vector<std::string> few(apis.begin(), apis.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(apis.size(), 4)));
                give(i, name, "calls " + text::join(few, ", ") + (few.size() < apis.size() ? ", ..." : ""));
                continue;
            }
            for (const std::string& s : f.strings) {
                const std::string words = words_as_name(s);
                if (uses_of_string_.at(s) != 1 || words.size() < 4) continue;
                give(i, "uses_" + words, "only it uses \"" + shown(s) + "\"");
                break;
            }
            if (!open(i)) continue;
            if (const auto m = returns.search(*program_.texts.find(f.name))) {
                std::string value(m->group(2));
                if (value.starts_with("0x") && value.size() > 6) continue;   // (an address or a large number)
                give(i, "return_" + std::string(m->group(1).empty() ? "" : "minus") + value, "all it does");
            }
        }
    }

    // `WinMain_part2` -> `WinMain`
    static std::string root_of(std::string name) {
        static const Regex part(R"(_(?:part|helper)\d+(?:_\d+)?$)");
        return part.replace_all(name, "");
    }
    // A function nothing in it tells about: named for the function that calls it, else by how it is reached.
    void by_relations() {
        std::map<std::string, int> parts;
        for (bool any = true; any;) {
            any = false;
            for (std::size_t i = 0; i < functions_.size(); ++i) {
                if (!open(i) || functions_[i].callers.empty()) continue;
                const std::vector<std::size_t>& callers = functions_[i].callers;
                if (std::ranges::any_of(callers, [&](std::size_t c) { return open(c); }) && !forced_) continue;
                const auto known = std::ranges::find_if(callers, [&](std::size_t c) { return !open(c); });
                if (known == callers.end()) continue;
                const Function& caller = functions_[*known];
                const std::string root = root_of(caller.named.empty() ? caller.name : caller.named);
                const bool only = callers.size() == 1;
                give(i, std::format("{}_{}{}", root, only ? "part" : "helper", ++parts[root + (only ? "p" : "h")]),
                     only ? std::format("only {} calls it", caller.named.empty() ? caller.name : caller.named)
                          : std::format("{} functions call it, {} the first", callers.size(), caller.named.empty() ? caller.name : caller.named));
                any = true;
            }
            if (!any && !forced_) forced_ = any = true;   // (a ring of functions none of which has a name: from whichever caller has one)
        }
        int by_address = 0, unused = 0;
        for (std::size_t i = 0; i < functions_.size(); ++i) {
            if (!open(i)) continue;
            if (functions_[i].address_taken) give(i, std::format("callback{}", ++by_address), "nothing calls it by name; its address is in a table or passed on");
            else give(i, std::format("not_called{}", ++unused), "nothing found calls it");
        }
    }

    const Program& program_;
    const Evidence& evidence_;
    Names& names_;
    std::vector<Function> functions_;
    std::map<std::string, std::size_t> index_;
    std::map<std::uint32_t, std::size_t> by_address_;
    std::map<std::string, std::size_t> uses_of_import_, uses_of_string_;
    std::map<std::size_t, Formats> formats_;
    bool forced_ = false;
};

// ---- the names written in ---------------------------------------------------------------------------------------------------------

// A word with the placeholder in it renamed: the function itself, or what the decompiler named after it (`s_sub_0030CD_a1`, a structure).
std::optional<std::string> renamed(std::string_view word, const std::map<std::string, std::string, std::less<>>& names) {
    if (const auto whole = names.find(word); whole != names.end()) return whole->second;
    for (const std::string_view start : {std::string_view("sub_"), std::string_view("class_")}) {
        const std::size_t at = word.find(start);
        if (at == std::string_view::npos || (at != 0 && word[at - 1] != '_')) continue;
        std::size_t end = at + start.size();
        while (end < word.size() && std::isxdigit(static_cast<unsigned char>(word[end])) != 0) ++end;
        if (end < word.size() && word[end] != '_') continue;
        const auto found = names.find(word.substr(at, end - at));
        if (found != names.end()) return std::string(word.substr(0, at)) + found->second + std::string(word.substr(end));
    }
    return std::nullopt;
}

std::string with_names(std::string_view text, const std::map<std::string, std::string, std::less<>>& names) {
    std::vector<Edit> edits;
    for (const Token& t : internal::tokens(text)) {
        if (t.number) continue;
        if (auto to = renamed(t.text, names)) edits.push_back({t.at, t.text.size(), std::move(*to)});
    }
    return internal::edited(text, edits);
}

// The classes the decompiler names after their tables' addresses (`class_40c088`), numbered.
void name_classes(const Program& program, Names& names, std::map<std::string, std::string, std::less<>>& to) {
    static const Regex class_name(R"((?:^|_)(class_[0-9a-f]{5,8})(?:_|$))");
    int n = 0;
    for (const std::string& f : program.order)
        if (const auto m = class_name.search(f); m && !to.contains(m->group(1))) to.emplace(std::string(m->group(1)), names.unused(std::format("Class{}", ++n)));
}

void write_function_names(Program& p, const Evidence& evidence, Names& names, Made& made) {
    std::map<std::string, std::string, std::less<>> to;
    std::map<std::string, std::string> comments;   // over the function, by the name it had
    name_classes(p, names, to);
    const std::map<std::string, std::string, std::less<>> classes = to;
    for (const Function& f : FunctionNamer(p, evidence, names).run()) {
        if (f.named.empty()) continue;
        to.emplace(f.name, with_names(f.named, classes));
        comments[f.name] = std::format("/* a name made up from the code: {}. At 0x{:x}. */\n", with_names(f.why, classes), f.address);
        ++made.functions;
    }
    if (to.empty()) return;
    const auto now = [&](const std::string& name) { return renamed(name, to).value_or(name); };
    OrderedMap<std::string, std::string> texts;
    for (const auto& [name, text] : p.texts) {
        const auto comment = comments.find(name);
        texts.insert_or_assign(now(name), (comment == comments.end() ? std::string() : comment->second) + with_names(text::trim(text), to));
    }
    p.texts = std::move(texts);
    for (std::string& name : p.order) name = now(name);
    for (auto& [address, name] : p.places) name = now(name);
    p.header = with_names(p.header, to);
}

// ---- types ----------------------------------------------------------------------------------------------------------------------------

// What a 32-bit variable the decompiler declares as a signed or unsigned number may be declared as instead: a type that is that number.
bool fits(std::string_view type, bool is_unsigned) {
    static const std::set<std::string, std::less<>> unsigned_types = {"DWORD", "UINT", "ULONG", "WPARAM", "COLORREF", "ACCESS_MASK", "REGSAM", "LCID", "LCTYPE"};
    static const std::set<std::string, std::less<>> narrow = {"BYTE", "WORD", "USHORT", "SHORT", "CHAR", "UCHAR", "WCHAR", "TCHAR", "ATOM", "LANGID", "BOOLEAN", "FLOAT", "DOUBLE",
                                                               "LONGLONG", "ULONGLONG", "LARGE_INTEGER", "ULARGE_INTEGER", "COORD", "SMALL_RECT", "POINT", "SIZE", "RECT"};
    if (!text::is_identifier(type) || narrow.contains(type)) return false;
    if (is_unsigned) return unsigned_types.contains(type);
    if (unsigned_types.contains(type)) return false;
    static const std::set<std::string, std::less<>> signed_types = {"BOOL", "LONG", "LPARAM", "LRESULT", "HRESULT", "NTSTATUS", "SC_HANDLE", "PSID"};
    // (a handle, a pointer or a callback; a structure passed by value has none of these beginnings)
    if (signed_types.contains(type)) return true;
    const bool capitals = std::ranges::all_of(type, [](char c) { return std::islower(static_cast<unsigned char>(c)) == 0; });
    return capitals && (type.starts_with("LP") || type.starts_with("H") || (type.starts_with("P") && type != "POINTS"));
}

void write_types(Program& p, const Evidence& evidence, const Names& before) {
    static const Regex declaration(R"((^|[(,;{\n]\s*)(int4|uint4)( )([A-Za-z_]\w*)(?=\s*[,);]))");
    std::set<std::string> used;
    for (auto& [name, text] : p.texts) {
        const std::map<std::string, internal::PassedAs> passed = internal::passed_as(*evidence.sdk, text);
        if (passed.empty()) continue;
        text = declaration.replace_all(text, [&](const RegexMatch& m) -> std::string {
            const auto as = passed.find(std::string(m.group(4)));
            if (as == passed.end() || as->second.types.size() != 1) return std::string(m.whole());
            const std::string& type = *as->second.types.begin();
            if (!fits(type, m.group(2) == "uint4") || before.has(type)) return std::string(m.whole());
            used.insert(type);
            return std::string(m.group(1)) + type + " " + std::string(m.group(4));
        });
    }
    if (used.empty()) return;
    std::string typedefs = "\n/* Windows' types, held in the numbers the code holds them in */\n";
    for (const std::string& type : used) typedefs += std::format("typedef {} {};\n", fits(type, true) ? "uint4" : "int4", type);
    p.header += typedefs;
}

}  // namespace

bool is_placeholder(std::string_view name) {
    if (!name.starts_with(kPlaceholder)) return false;
    const std::string_view digits = name.substr(kPlaceholder.size());
    return digits.size() >= 4 && std::ranges::all_of(digits, [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

std::string words_as_name(std::string_view message) {
    std::string out;
    int words = 0;
    for (std::size_t i = 0; i < message.size() && words < 5;) {
        if (message[i] == '%') {   // (a conversion is no word)
            ++i;
            while (i < message.size() && (std::isdigit(static_cast<unsigned char>(message[i])) != 0 || std::string_view("-+#.*hlI").find(message[i]) != std::string_view::npos)) ++i;
            if (i < message.size()) ++i;
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(message[i])) == 0) {
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < message.size() && std::isalnum(static_cast<unsigned char>(message[j])) != 0) ++j;
        if (j - i >= 2 || message[i] == 'a' || message[i] == 'A') {
            if (out.size() + (j - i) > 36) break;
            out += static_cast<char>(std::toupper(static_cast<unsigned char>(message[i])));
            out.append(message.substr(i + 1, j - i - 1));
            ++words;
        }
        i = j;
    }
    return out;
}

Made write(Program& p, const Evidence& evidence) {
    Made made;
    // the SDK's names: constants, parameters, handles, fields
    {
        const translate::l2::Made stored = translate::l2::Made::of("program", p.header, p.texts, p.order, p.places);
        const std::unique_ptr<module_writer::ReadablePass> pass = readable::make_pass(*evidence.sdk, stored, [&](std::uint32_t address) -> std::optional<std::string> {
            const auto found = evidence.string_at(address);
            return found ? std::optional<std::string>(found->text) : std::nullopt;
        });
        for (auto& [name, text] : p.texts) text = pass->function(name);
        p.header = pass->rename_globals(p.header);
        if (const std::string constants = pass->definitions(); !constants.empty()) p.header += "\n/* the SDK's constants */\n" + constants;
        p.header += pass->struct_definitions();
    }
    Names names;
    names.use(p.header);
    for (const auto& [name, text] : p.texts) names.use(text);
    const Names before = names;
    write_function_names(p, evidence, names, made);
    internal::name_data(p, evidence, names, made);
    write_types(p, evidence, before);
    return made;
}

}  // namespace cb::source::plain_names
