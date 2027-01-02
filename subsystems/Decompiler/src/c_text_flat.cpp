// decompile/c_text_flat.cpp -- a 32-bit module made compilable as a whole (x86 PE and PowerPC): the preamble every function's
// C is compiled after -- the types, the helpers, the globals as macros at their addresses, the declarations -- and each function
// written with what the module decides over all of its functions.
#include <algorithm>
#include <cctype>
#include <format>
#include <memory>
#include <nlohmann/json.hpp>

#include "analyze/conventions.hpp"
#include "core/error.hpp"
#include "core/json.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "decompile/c_text_internal.hpp"
#include "decompile/conventions.hpp"
#include "formats/deflate.hpp"
#include "l2/l2.hpp"
#include "symbols/api_arguments.hpp"

namespace cb::decompile::c_text {

namespace internal {

Json document_json(const FunctionNotes& notes) {
    if (notes.l2_exact_json) return json::parse(*notes.l2_exact_json);
    CB_ASSERT(notes.l2 != nullptr, "a function without an L2 document has none to give");
    return translate::l2::to_json(*notes.l2);
}

}  // namespace internal

namespace {

// `ask(tree)`: what the C back end says of a function, asked of its tree as it is in memory. Of its document instead when that holds a
// number the tree has no room for.
template <class Ask>
auto of_function(const FunctionNotes& notes, Ask&& ask) {
    if (notes.l2_exact_json) return ask(json::parse(*notes.l2_exact_json));
    CB_ASSERT(notes.l2 != nullptr, "a function without an L2 document has none to give");
    return ask(*notes.l2);
}

// The trees of a module whose documents may be packed (Decompiled::packed): one at a time is a tree again, in its function's notes, until the
// next is asked for.
class OneTree {
public:
    explicit OneTree(Decompiled& got) : got_(got) {}
    OneTree(const OneTree&) = delete;
    OneTree& operator=(const OneTree&) = delete;
    ~OneTree() { let_go(); }

    // The function's notes, with its tree; null: it has none.
    FunctionNotes* notes_of(const std::string& name) {
        const auto it = got_.notes.find(name);
        if (it == got_.notes.end()) return nullptr;
        if (open_ == &it->second) return open_;
        const auto packed = got_.packed.find(name);
        if (packed == got_.packed.end()) return &it->second;
        let_go();
        const Bytes document = formats::deflate::inflate_all(packed->second).data;
        arena_ = std::make_unique<Arena>();
        it->second.l2 = translate::l2::from_json(*arena_, json::parse(as_text(document)));
        open_ = &it->second;
        return open_;
    }
    FunctionNotes& at(const std::string& name) {
        FunctionNotes* notes = notes_of(name);
        CB_ASSERT(notes != nullptr, "a function without notes was asked for its tree");
        return *notes;
    }

private:
    void let_go() {
        if (open_ != nullptr) open_->l2 = nullptr;
        open_ = nullptr;
        arena_.reset();
    }
    Decompiled& got_;
    FunctionNotes* open_ = nullptr;
    std::unique_ptr<Arena> arena_;
};

using internal::by_size;
using internal::is_by_size_type;
using internal::ram_type;

// The registers a function's heading says its first parameters are in (`int4 __cdecl f(int4 in_edx,int4 a1)`), as OpenWatcom's `parm` takes them: " [edx]".
std::string flat_registers_taken(std::string_view heading) {
    static const Regex first(R"(^\s*[^,()]*\bin_(e[a-d]x|e[sd]i)\s*(?:,|$))");
    const std::size_t open = heading.find('(');
    if (open == std::string_view::npos || !heading.ends_with(")")) return "";
    std::string rest(heading.substr(open + 1, heading.size() - open - 2)), out;
    while (const auto m = first.search(rest)) {
        out += " [" + std::string(m->group(1)) + "]";
        rest = rest.substr(m->end());
    }
    return out;
}

// A name of the decompiler's for a value of a size C has no type for: `unkint5`, `uint6`, `xunknown7` ...
bool flat_is_odd_type_name(std::string_view name) {
    auto digits = [](std::string_view s) { return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }); };
    for (const std::string_view prefix : {"unkbyte", "unkint", "unkuint"})
        if (name.starts_with(prefix) && digits(name.substr(prefix.size()))) return true;
    for (const std::string_view prefix : {"int", "uint", "xunknown"}) {
        if (!name.starts_with(prefix) || name.size() != prefix.size() + 1) continue;
        const char c = name.back();
        if (c == '3' || c == '5' || c == '6' || c == '7') return true;
    }
    return false;
}

// Is `name;` (the whole word) in the text: a type the header declares already?
bool flat_declares_type(std::string_view types, std::string_view name) {
    const std::string needle = std::string(name) + ";";
    for (std::size_t at = types.find(needle); at != std::string_view::npos; at = types.find(needle, at + 1)) {
        const char before = at == 0 ? ' ' : types[at - 1];
        const bool word = (before >= '0' && before <= '9') || (before >= 'a' && before <= 'z') || (before >= 'A' && before <= 'Z') || before == '_';
        if (!word) return true;
    }
    return false;
}

// The helpers without the declarations of the library functions the module defines itself (a clash broke the whole header):
// `double <name>(...); ` for each name in `own`.
std::string flat_without_declared_libm(const std::string& helpers, const std::set<std::string>& own) {
    std::string out;
    std::size_t at = 0;
    while (at < helpers.size()) {
        const std::size_t found = helpers.find("double ", at);
        if (found == std::string::npos) break;
        out.append(helpers, at, found - at);
        std::size_t name_end = found + 7;
        while (name_end < helpers.size() && ((helpers[name_end] >= 'a' && helpers[name_end] <= 'z') || (helpers[name_end] >= '0' && helpers[name_end] <= '9')))
            ++name_end;
        const std::string name = helpers.substr(found + 7, name_end - found - 7);
        const auto libm = internal::libm_names();
        const std::size_t close = helpers.find(')', name_end);
        const bool declaration = std::find(libm.begin(), libm.end(), name) != libm.end() && name_end < helpers.size() && helpers[name_end] == '(' &&
                                 close != std::string::npos && close + 1 < helpers.size() && helpers[close + 1] == ';';
        if (declaration && own.contains(name)) {
            at = close + 2;
            if (at < helpers.size() && helpers[at] == ' ') ++at;   // (and the space after it)
        } else {
            out.append(helpers, found, 7);
            at = found + 7;
        }
    }
    out.append(helpers, std::min(at, helpers.size()), std::string::npos);
    return out;
}

std::string flat_trimmed(std::string_view s) { return std::string(text::trim(s)); }

std::string flat_name_of_alias(const std::string& name, std::int64_t width) { return name + "_" + std::to_string(width); }

// What a tree's type says a pointer points to, of the numbers: "int2", "uint1", "xunknown4", "float8"; empty for the rest.
std::string flat_pointee(const Json& type) {
    if (!type.is_object() || type.value("kind", "") != "ptr" || !type.contains("to") || !type["to"].is_object()) return "";
    const Json& to = type["to"];
    const std::string kind = to.value("kind", "");
    static const std::map<std::string, std::string, std::less<>> kNumbers{{"i8", "int1"}, {"i16", "int2"}, {"i32", "int4"}, {"i64", "int8"}, {"u8", "uint1"},
                                                                          {"u16", "uint2"}, {"u32", "uint4"}, {"u64", "uint8"}, {"f32", "float4"}, {"f64", "float8"}};
    if (const auto number = kNumbers.find(kind); number != kNumbers.end()) return number->second;
    const std::string name = kind == "class" ? to.value("name", "") : "";
    return name == "xunknown1" || name == "xunknown2" || name == "xunknown4" || name == "xunknown8" ? name : "";
}

// The globals of a tree that hold pointers (`pxRam00403000`), and what each points to there: the name says neither how wide it is nor, of an unknown, anything.
void flat_pointees(translate::ir::Node* tree, std::map<std::string, std::set<std::string>>& out) {
    for (translate::ir::Node* node : translate::ir::walk(tree)) {
        const auto* name = translate::ir::get<translate::ir::Name>(node);
        if (name == nullptr || !name->sym || !node->type) continue;
        if (const auto ram = internal::parse_ram_name(name->sym->name); ram && ram->first.size() > 1 && ram->first[0] == 'p')
            out[name->sym->name].insert(flat_pointee(translate::l2::type_to_json(node->type)));
    }
}

// The calls through a pointer of a function's C, `(*p)(x)`, as calls of C functions: `(*(ccode *)p)(x)`. `code` is a function that removes its own
// arguments, as Windows' are; called as one, a C function left them on the stack, and what the caller saved there came back wrong.
// (`fields`: only those called from these places of a structure, `p->f_1310`, `*(code **)(p + 0x1310)`)
std::string flat_as_c_calls(std::string_view text, const std::set<std::int64_t>* fields = nullptr) {
    static const Regex field(R"((?:->|\.)f_([0-9a-f]+)$)"), place(R"(\+ (?:0x([0-9a-f]+)|([0-9]+))\)$)");
    const auto from_field = [&](std::string_view callee) {
        std::optional<std::int64_t> at;
        if (const auto m = field.search(callee)) at = text::parse_int<std::int64_t>(m->group(1), 16);
        else if (const auto p = place.search(callee)) at = p->group(1).empty() ? text::parse_int<std::int64_t>(p->group(2), 10) : text::parse_int<std::int64_t>(p->group(1), 16);
        return at && fields->contains(*at);
    };
    std::string out;
    std::size_t done = 0;
    for (std::size_t at = text.find("(*"); at != std::string_view::npos; at = text.find("(*", at + 1)) {
        std::size_t end = at;
        int depth = 0;
        for (; end < text.size(); ++end) {
            if (text[end] == '(') ++depth;
            if (text[end] == ')' && --depth == 0) break;
        }
        const std::size_t given = text.find_first_not_of(" \n", end + 1);   // (the arguments of a long call are on the next line)
        if (end >= text.size() || given == std::string_view::npos || text[given] != '(' || (given != end + 1 && text[end + 1] != '\n')) continue;
        const std::string_view cast = "(code *)";
        const std::size_t callee = at + 2;
        if (text[callee] == ')') continue;   // (a type, `(int4 (*)())`)
        if (fields != nullptr && !from_field(text.substr(callee, end - callee))) continue;
        out.append(text, done, callee - done);
        out += "(ccode *)";
        done = text.substr(callee).starts_with(cast) ? callee + cast.size() : callee;
    }
    out.append(text, done, std::string_view::npos);
    return out;
}

bool flat_is_width(std::int64_t w) { return w == 1 || w == 2 || w == 4 || w == 8; }

// The type of a global's bytes by the decompiler's own prefix: an `iRam` has a sign, and so has a `cRam` of one byte. Its C compares that one with
// `(char)x` and with '\xff': without the sign a byte of 80h or more was never equal to itself.
std::string flat_type_of_ram(std::string_view prefix, std::int64_t size) {
    if (prefix[0] == 'i') return "int" + std::to_string(size);
    if (prefix[0] == 'f') return ram_type(prefix, size, false);
    return prefix == "c" && size == 1 ? "char" : by_size(size);
}

}  // namespace

std::string without_leftover_halves(std::string text) {
    static const Regex half(R"(\((u?int2|xunknown2)\)\(\(uint4\)unaff_E(?:BX|SI|DI) >> 0x10\))");
    if (text.find("unaff_E") == std::string::npos || !half.test(text)) return text;
    text = half.replace_all(text, [](const RegexMatch& m) { return "(" + std::string(m.group(1)) + ")0"; });
    for (const std::string_view name : {"unaff_EBX", "unaff_ESI", "unaff_EDI"}) {
        const std::size_t at = text.find(name);
        if (at == std::string::npos || text.find(name, at + 1) != std::string::npos) continue;
        const std::size_t line = text.rfind('\n', at) + 1, end = text.find('\n', at);
        if (end != std::string::npos && text.compare(at + name.size(), end - at - name.size(), ";") == 0 && text.find_first_of("=(", line) > at) text.erase(line, end + 1 - line);
    }
    return text;
}

std::uint32_t frame_depth(ByteView code) {
    std::uint32_t depth = 0;
    std::size_t i = 0;
    const auto pushes = [&] {
        for (; i < code.size() && code[i] >= 0x50 && code[i] <= 0x57; ++i) depth += 4;
    };
    pushes();
    if (i + 1 < code.size() && ((code[i] == 0x8B && code[i + 1] == 0xEC) || (code[i] == 0x89 && code[i + 1] == 0xE5))) i += 2;
    pushes();
    const auto number = [&](std::size_t at) { return std::uint32_t{code[at]} | std::uint32_t{code[at + 1]} << 8 | std::uint32_t{code[at + 2]} << 16 | std::uint32_t{code[at + 3]} << 24; };
    std::uint32_t room = 0;
    if (i + 2 < code.size() && code[i] == 0x83 && code[i + 1] == 0xEC) room = code[i + 2];
    else if (i + 5 < code.size() && code[i] == 0x81 && code[i + 1] == 0xEC) room = number(i + 2);
    else if (i + 5 < code.size() && code[i] == 0xB8 && code[i + 5] == 0xE8) room = number(i + 1);   // (__chkstk, asked for more than a page)
    return room == 0 || room >= 0x100000 ? 0 : depth + room;
}

std::string with_whole_frame(std::string text, std::uint32_t depth) {
    const std::size_t end = text.find(" } _f;   /* locals at their offsets");
    if (depth == 0 || end == std::string::npos) return text;
    const std::size_t line = text.rfind('\n', end) + 1;
    const std::size_t open = text.find("struct { ", line);
    if (open == std::string::npos || open > end) return text;
    const std::size_t at = open + std::string_view("struct { ").size();
    static const Regex lowest(R"(^[\w *]*?\b\w*Stack\w*?_([0-9a-f]+)(?:\[\d+\])?;)");
    const auto m = lowest.search(std::string_view(text).substr(at, end - at));
    const auto place = m ? text::parse_int<std::uint32_t>(m->group(1), 16) : std::nullopt;
    if (!place || *place >= depth) return text;
    text.insert(at, std::format("uint1 _below[{}]; ", depth - *place));
    return text;
}

std::string with_fs_reads(std::string text) {
    static constexpr std::string_view kBase = "(unaff_FS_OFFSET + ";
    struct Width { std::string_view type, helper; };
    static constexpr Width kWidths[] = {{"int4", "fs_dword"}, {"uint4", "fs_dword"}, {"xunknown4", "fs_dword"}, {"int2", "fs_word"},  {"uint2", "fs_word"},
                                        {"xunknown2", "fs_word"}, {"int1", "fs_byte"}, {"uint1", "fs_byte"}, {"xunknown1", "fs_byte"}, {"char", "fs_byte"}, {"bool", "fs_byte"}};
    bool changed = false;
    for (std::size_t at = text.find(kBase); at != std::string::npos; at = text.find(kBase, at + 1)) {
        // the cast before it, `*(int4 *)` or `*(int4 **)`: what is read, and how much
        if (at < 4 || text[at - 1] != ')') continue;
        const std::size_t open = text.rfind('(', at - 1);
        if (open == std::string::npos || open == 0 || text[open - 1] != '*') continue;
        std::string type(text::trim(std::string_view(text).substr(open + 1, at - open - 2)));
        if (!type.ends_with('*')) continue;
        type = std::string(text::trim(std::string_view(type).substr(0, type.size() - 1)));
        std::string_view helper = type.ends_with('*') ? "fs_dword" : "";
        for (const Width& w : kWidths)
            if (type == w.type) helper = w.helper;
        if (helper.empty()) continue;
        std::size_t end = at;
        for (int depth = 0; end < text.size(); ++end) {
            if (text[end] == '(') ++depth;
            if (text[end] == ')' && --depth == 0) break;
        }
        if (end >= text.size()) continue;
        // a place written to, or whose address is taken, is not a read
        const std::size_t next = text.find_first_not_of(" \t\r\n", end + 1), before = text.find_last_not_of(" \t\r\n", open - 2);
        const std::string_view after = next == std::string::npos ? std::string_view() : std::string_view(text).substr(next, 3);
        const bool compared = after.starts_with("==") || after.starts_with("<=") || after.starts_with(">=") || after.starts_with("!=");
        const bool stored = !compared && (after.starts_with("=") || after.starts_with("++") || after.starts_with("--") || after == "<<=" || after == ">>=" ||
                                          (after.size() > 1 && after[1] == '=' && std::string_view("+-*/%&|^").find(after[0]) != std::string_view::npos));
        const char left = before == std::string::npos ? ' ' : text[before];
        const bool address = left == '&' && (before == 0 || text[before - 1] != '&') && text[before + 1] != ' ';
        const bool stepped = before != std::string::npos && before > 0 && (left == '+' || left == '-') && text[before - 1] == left;
        if (stored || address || stepped) continue;
        const std::string offset = text.substr(at + kBase.size(), end - at - kBase.size());
        const std::string made = std::format("({}){}({})", type, helper, offset);
        text.replace(open - 1, end + 1 - (open - 1), made);
        at = open - 1 + type.size();
        changed = true;
    }
    if (!changed) return text;
    // the variable goes when nothing reads it any more
    const std::size_t name = text.find("unaff_FS_OFFSET");
    if (name != std::string::npos && text.find("unaff_FS_OFFSET", name + 1) == std::string::npos) {
        const std::size_t line = text.rfind('\n', name) + 1, end = text.find('\n', name);
        if (end != std::string::npos && text[end - 1] == ';' && text.find_first_of("=(", line) > end) text.erase(line, end + 1 - line);
    }
    return text;
}

namespace {
bool called_with_nothing(std::string_view name, std::span<const std::string* const> texts) {
    for (const std::string* text : texts)
        for (std::size_t at = text->find(name); at != std::string::npos; at = text->find(name, at + 1)) {
            const auto part_of_a_name = [&](std::size_t i) { return i < text->size() && (std::isalnum(static_cast<unsigned char>((*text)[i])) != 0 || (*text)[i] == '_'); };
            if ((at > 0 && part_of_a_name(at - 1)) || part_of_a_name(at + name.size())) continue;
            const std::size_t open = text->find_first_not_of(" \r\n", at + name.size());
            if (open == std::string::npos || (*text)[open] != '(') continue;
            const std::size_t first = text->find_first_not_of(" \r\n", open + 1);
            if (first != std::string::npos && (*text)[first] != ')' && text->compare(first, 5, "void)") != 0) return false;
        }
    return true;
}
}  // namespace

bool takes_no_arguments(std::string_view dll, std::string_view name, std::span<const std::string* const> texts) {
    const std::string module = text::upper(dll);
    if (name.empty() || name[0] < 'A' || name[0] > 'Z' || module.starts_with("MSVC") || module.starts_with("CRTDLL") || module.starts_with("MFC")) return false;
    return called_with_nothing(name, texts);
}

std::string without_impossible_locals(std::string text) {
    static constexpr std::string_view kName = "StackY_";
    static constexpr std::size_t kDigits = 9;   // of its length: 100,000,000 and more
    for (std::size_t at = text.find(kName); at != std::string::npos; at = text.find(kName, at + 1)) {
        const std::size_t line = text.rfind('\n', at) + 1, end = text.find('\n', at), first = text.find_last_of(" *", at) + 1;
        const std::size_t last = text.find_first_not_of("0123456789abcdef", at + kName.size());
        if (end == std::string::npos || last == std::string::npos || text.compare(line, 2, "  ") != 0 || text.compare(last, 2, " [") != 0) continue;
        const std::size_t close = text.find_first_not_of("0123456789", last + 2);
        if (close == std::string::npos || close + 2 != end || text.compare(close, 2, "];") != 0 || close - (last + 2) < kDigits) continue;
        const std::string name = text.substr(first, last - first);
        if (text.find(name) != first || text.find(name, last) != std::string::npos) continue;
        text.erase(line, end + 1 - line);
        at = line == 0 ? 0 : line - 1;
    }
    return text;
}

std::string with_declared_locals(std::string text) {
    // (a table with code right behind it: its first byte was declared a function)
    static const Regex function(R"(\n  code (\w+);)");
    text = function.replace_all(text, "\n  xunknown1 $1;");
    // (`CONCAT31(ram0x01d37c01,x)`: three bytes with no name of their own, as no type has three. The helper keeps three of the four from there. OS2's dllioctl)
    static const Regex bare(R"(\bCONCAT31\(ram0x([0-9a-f]{8}),)");
    text = bare.replace_all(text, "CONCAT31(uRam$1,");
    // (`_iStackY_24 = CONCAT44(a4,a3)`: eight bytes from iStackY_24 on, and nothing is said of the two halves)
    static const Regex whole(R"(\n  _(\w*StackY_[0-9a-f]+) = CONCAT44\()");
    std::set<std::string> names;
    whole.for_each_match(text, [&](const RegexMatch& m) {
        names.emplace(m.group(1));
        return true;
    });
    for (const std::string& name : names) {
        const std::string declared = " " + name + ";\n";
        const std::size_t at = text.find(declared);
        if (at == std::string::npos || text.find("  _" + name + ";\n") != std::string::npos) continue;
        std::size_t alone = 0;
        for (std::size_t i = text.find(name); i != std::string::npos; i = text.find(name, i + 1)) alone += i == 0 || text[i - 1] != '_';
        if (alone != 1) continue;
        const std::size_t line = text.rfind('\n', at) + 1;
        text.replace(line, at - line, "  int8");
        text.insert(line + std::string_view("  int8 ").size(), "_");
    }
    return text;
}

// The helpers with_fs_reads names. (`__asm` is every Microsoft compiler's for the x86, and OpenWatcom's.)
static std::string fs_helpers() {
    std::string out;
    struct Helper { std::string_view name, type, reg, suffix; };
    for (const Helper& h : {Helper{"fs_dword", "uint4", "eax", "l"}, Helper{"fs_word", "uint2", "ax", "w"}, Helper{"fs_byte", "uint1", "al", "b"}})
        out += std::format("static {1} {0}(uint4 at)\n{{\n  {1} value;\n#if defined(__GNUC__) && !defined(_MSC_VER)\n  __asm__(\"mov{3} %%fs:(%1), %0\" : \"=q\"(value) : \"r\"(at));\n#else\n"
                           "  __asm {{\n    mov eax, at\n    mov {2}, fs:[eax]\n    mov value, {2}\n  }}\n#endif\n  return value;\n}}\n", h.name, h.type, h.reg, h.suffix);
    return out;
}

// ---- 32-bit ---------------------------------------------------------------------------------------------------

Compilable32 compilable32(Services& services, const std::filesystem::path& module, std::span<const Va> functions,
                          const std::filesystem::path& outdir) {
    return compilable32(services, module, services.raw_with_tries(module, functions, outdir, false));
}

Compilable32 compilable32(Services& services, const std::filesystem::path& module, Decompiled got) {
    const translate::native_l2::Library& library = services.library();
    OrderedMap<std::string, std::string> out = std::move(got.texts);
    const std::vector<std::string>& order = got.order;
    std::map<std::string, std::string> imports = services.import_dlls(module);
    // imports by number, under the names the description gave them: declared and linked too
    for (const auto& [name, numbered] : got.numbered) imports.try_emplace(name, numbered.module);
    std::map<Va, std::set<std::int64_t>> sizes;
    std::set<std::string> in_ecx, in_edx;
    std::map<std::string, std::map<Va, std::set<std::int64_t>>> own;   // function -> address of a global -> bytes of its uses there
    std::vector<StructNote> struct_notes;                              // the structures the decompiler recovered (its facts)
    // What the module decides over all of its functions, from their trees before any is written: a global the code calls
    // through holds a function pointer, whatever else it is compared with.
    std::set<std::string> called_through, names, called;
    std::map<std::string, std::string> heading_of_doc;                 // function -> its signature, from the tree before it is written
    OneTree trees(got);
    auto notes_of = [&](const std::string& n) -> FunctionNotes* {   // (without its tree, where that is packed)
        const auto it = got.notes.find(n);
        return it == got.notes.end() ? nullptr : &it->second;
    };
    std::map<std::string, std::optional<std::int64_t>> takes_of;
    std::map<std::string, std::map<std::string, std::string>> points_to;   // a global that holds a pointer -> function -> what it points to there
    for (const std::string& n : order) {
        FunctionNotes* facts = trees.notes_of(n);
        if (facts != nullptr) struct_notes.insert(struct_notes.end(), facts->structs.begin(), facts->structs.end());
        if (facts == nullptr) continue;
        for (const core16::GlobalNote& g : facts->globals) {
            sizes[g.address].insert(g.bytes);
            own[n][g.address].insert(g.bytes);
        }
        if (facts->l2 != nullptr) {
            translate::native_l2::ModuleNames x = of_function(*facts, [&](auto&& tree) { return library.module_names32(tree); });
            called_through.merge(x.called_through);
            names.merge(x.names);
            called.merge(x.calls);
            std::map<std::string, std::set<std::string>> pointees;
            if (facts->l2_exact_json) {   // (the document says it exactly)
                Arena arena;
                flat_pointees(translate::l2::from_json(arena, json::parse(*facts->l2_exact_json)), pointees);
            } else {
                flat_pointees(facts->l2, pointees);
            }
            for (const auto& [global, types] : pointees)
                if (types.size() == 1 && !types.begin()->empty()) points_to[global][n] = *types.begin();
            // (how many arguments each function's definition takes, of those not __cdecl: a call that passes another number is
            // made through a pointer)
            takes_of[n] = library.takes32(of_function(*facts, [&](auto&& tree) { return library.signature(tree); }));
        }
    }
    std::set<std::string> underscored;
    for (const std::string& n : names)
        if (internal::is_underscored_ram_name(n)) underscored.insert(n);
    std::vector<std::string> macros;
    std::set<std::string> pointers;   // (a pointer-typed global compared with a number the decompiler cast to an integer is compared as the same integer)
    std::map<std::string, std::map<std::string, std::string>> aliases;
    std::set<std::pair<std::string, std::string>> ramnames;   // (sorted)
    for (const std::string& n : names)
        if (const auto ram = internal::parse_ram_name(n)) ramnames.insert(*ram);
    for (const auto& [pre, addr] : ramnames) {
        const Va a = *text::parse_int<Va>(addr, 16);
        std::set<std::int64_t> szs;
        if (const auto it = sizes.find(a); it != sizes.end()) szs = it->second;
        if (szs.empty()) szs.insert(4);
        const std::int64_t smallest = *szs.begin();
        std::int64_t widest = 0;
        bool any_le8 = false;
        for (const std::int64_t s : szs) {
            if (s <= 8) {
                widest = any_le8 ? std::max(widest, s) : s;
                any_le8 = true;
            }
        }
        const std::int64_t size = (szs.size() > 1 && (pre[0] == 'c' || pre[0] == 'b')) ? smallest : (any_le8 ? widest : 4);
        // `pc` is the decompiler's prefix for a pointer to char; a global is a code pointer when something calls through it
        const std::string key = pre + "Ram" + addr;
        std::string ty = called_through.contains(key) ? "code *" : pre == "pc" ? "char *" : flat_type_of_ram(pre, size);
        if (pre[0] == 'p' && pre.size() > 1 && ty != "code *") ty = ram_type(pre, size, false);   // a pointer, by the decompiler's own naming (piRam: int *)
        const bool is_pointer = ty.ends_with("*");
        // ... to what most functions have it point to: a byte stored through `pxRam00403000` was four, declared by its name alone. One that has it point to
        // something else uses a name of its own.
        if (const auto to = points_to.find(key); to != points_to.end() && is_pointer && ty != "code *" && ty != "char *") {
            std::map<std::string, std::size_t> count;
            for (const auto& [function, type] : to->second) ++count[type];
            const std::string most = std::ranges::max_element(count, {}, [](const auto& c) { return c.second; })->first;
            ty = most + " *";
            for (const auto& [function, type] : to->second) {
                if (type == most) continue;
                const std::string alias = key + "_" + type;
                aliases[function].try_emplace(key, alias);
                pointers.insert(alias);
                const std::string macro = "#define " + alias + " (*(" + type + " * *)0x" + addr + ")";
                if (std::ranges::find(macros, macro) == macros.end()) macros.push_back(macro);
            }
        }
        macros.push_back("#define " + key + " (*(" + ty + " *)0x" + addr + ")");
        if (is_pointer) pointers.insert(key);
        if (underscored.contains("_" + key)) {
            // (the core's name for the same place read at another width: `_uRam0040c000`)
            macros.push_back("#define _" + key + " (*(" + ty + " *)0x" + addr + ")");
            if (is_pointer) pointers.insert("_" + key);
        }
        // A function that uses the place at one width other than the declared one (a byte stored where other functions read a word)
        // uses it at its own width: the declared width would store, or read, the bytes beside it too.
        if (is_by_size_type(ty) || ty == "char" || ty == "float4" || ty == "float8" || (ty.size() == 4 && ty.starts_with("int") && ty[3] >= '0' && ty[3] <= '9')) {
            for (const std::string& n : order) {
                const auto mine_of = own.find(n);
                if (mine_of == own.end() || !mine_of->second.contains(a)) continue;
                const std::set<std::int64_t>& mine = mine_of->second.at(a);
                if (mine.size() != 1) continue;
                const std::int64_t w = *mine.begin();
                if (w == size || !flat_is_width(w)) continue;
                const std::string alias = flat_name_of_alias(key, w);
                aliases[n].try_emplace(key, alias);
                const std::string macro = "#define " + alias + " (*(" + flat_type_of_ram(pre, w) + " *)0x" + addr + ")";
                if (std::find(macros.begin(), macros.end(), macro) == macros.end()) macros.push_back(macro);
            }
        }
    }
    std::map<std::string, std::int64_t> takes;
    for (const std::string& n : order)
        if (const auto it = takes_of.find(n); it != takes_of.end() && it->second) takes[n] = *it->second;
    for (const Va va : services.hand_on(module))   // (each call with its own count: no one number is right)
        if (const auto it = got.by_va.find(va); it != got.by_va.end()) takes[it->second] = -1;

    std::map<std::string, std::string> declared;
    std::map<std::string, ModuleFacts> written_of;
    // (the facts every function is given alike: held once, not copied into each one's)
    auto shared = std::make_shared<FlatShared>();
    shared->functions = std::set<std::string>(order.begin(), order.end());
    for (const auto& [n, module_of] : imports) shared->imports.insert(n);
    shared->called_through = called_through;
    shared->pointer_globals = pointers;
    shared->takes = takes;
    const std::shared_ptr<const FlatShared> shared_facts = shared;
    std::map<std::string, std::int64_t> sizes_so_far;   // {structure: bytes} of those recovered up to the function being written: lent to its facts, not copied
    const auto recovered_in = [&](const std::string& n) {
        if (const FunctionNotes* f = notes_of(n); f != nullptr)
            for (const StructNote& s : f->structs) sizes_so_far.try_emplace(s.name, s.bytes);
    };
    for (const std::string& n : order) {
        recovered_in(n);
        FunctionNotes none;
        FunctionNotes* const noted = trees.notes_of(n);
        FunctionNotes& facts = noted != nullptr ? *noted : none;
        // (each function's C written from its L2 document here, with the module's facts: the back end's passes of the 32-bit path
        // and its part of the module's decisions)
        ModuleFacts written;
        written.path = ModuleFacts::Path::Flat32;
        written.shared = shared_facts;
        written.without_notes = true;
        if (const auto it = aliases.find(n); it != aliases.end()) written.aliases = it->second;
        written.struct_sizes.swap(sizes_so_far);
        if (facts.l2 != nullptr) out.insert_or_assign(n, services.c_from_l2(out.at(n), facts, std::nullopt, &written).value_or(out.at(n)));
        written.struct_sizes.swap(sizes_so_far);
        if (facts.l2 != nullptr && !facts.from_l2) {
            // (a function the back end declines -- a node it does not write -- is one the decompiler could not make, as one whose
            // decompile failed: no C, so no declaration, and the build stands something in for it)
            out.insert_or_assign(n, "/* " + n + ": its C could not be written from L2 */");
        }
        if (facts.from_l2 && written.declared) declared[n] = *written.declared;
        // (a comment the core put before the function -- "WARNING: Removing unreachable block" -- is not part of it: left in, it
        // became the function's declaration and broke the header. The back end leaves them out; one with no C has no text.)
        out.insert_or_assign(n, facts.from_l2 ? flat_trimmed(out.at(n)) : std::string());
        // every function returns a value in EAX whether or not the core saw it used; the compiler used here has no word for "first
        // argument in ECX": the function is declared plainly, and a #pragma in the header says where its first argument is
        if (written.registers && *written.registers == "ecx") in_ecx.insert(n);
        else if (written.registers && *written.registers == "edx") in_edx.insert(n);
        written_of[n] = std::move(written);
    }
    std::map<std::string, std::vector<bool>, std::less<>> fractions;
    for (const auto& [n, heading] : declared)
        if (std::vector<bool> taken = internal::fractions_taken(heading); !taken.empty()) fractions.emplace(n, std::move(taken));
    if (!fractions.empty())
        for (const std::string& n : order)
            if (const std::string* text = out.find(n); text != nullptr && !text->empty())
                if (std::string now = internal::with_fractions_kept_in_pointers(*text, fractions); now != *text) out.insert_or_assign(n, std::move(now));
    std::vector<std::string> used;
    {
        std::vector<std::string> wanted(called.begin(), called.end());   // (sorted)
        for (const std::string& n : wanted)
            if (imports.contains(n) && !out.contains(n)) used.push_back(n);
    }
    std::vector<std::string> decls;
    std::vector<const std::string*> texts;
    for (const std::string& n : order)
        if (const std::string* text = out.find(n); text != nullptr) texts.push_back(text);
    std::set<std::string> no_variables = called;
    for (const std::string& n : order) no_variables.insert(n);
    const internal::ImportedVariables variables = internal::imported_variables(got.placed, names, no_variables, sizes, texts);
    for (std::string& line : variables.declarations()) decls.push_back(std::move(line));
    // (one that is only handed on, `wc.lpfnWndProc = DefWindowProcA`: a function of another module where its address is taken)
    std::set<std::string> handed;
    for (const auto& [n, library_of] : imports)
        if (!called.contains(n) && !out.contains(n) && !variables.names.contains(n) && internal::handed_on(n, texts)) handed.insert(n);
    used.insert(used.end(), handed.begin(), handed.end());
    std::ranges::sort(used);
    for (std::string& macro : macros) macro = variables.placed(macro, got.placed);
    // (the C library's mathematics the compiler calls by other names, _CIacos: the header has pow's and fmod's for its own words)
    static const Regex kMathematics(R"(\b(acos|asin|atan|cosh|exp|log10|sinh|tanh)\()");
    std::set<std::string> mathematics;
    for (const std::string* text : texts)
        kMathematics.for_each_match(*text, [&](const RegexMatch& m) {
            const std::string n(m.group(1));
            if (!imports.contains(n) && !out.contains(n)) mathematics.insert(n);
            return true;
        });
    for (const std::string& n : mathematics) decls.push_back("double " + n + "(double);");
    for (const std::string& n : used) {
        if (const auto registers = symbols::api_arguments::register_bytes(imports.at(n), n)) {   // (of the NT kernel: ECX, EDX, then the stack)
            std::string parameters = "int4 self";
            for (std::uint32_t at = 4; at < *registers; at += 4) parameters += at == 4 ? ",int4 second" : std::format(",int4 a{}", at / 4 - 1);
            const bool eight = analyze::conventions::gives_eight_bytes(n);
            decls.push_back((eight ? "int8 " : "int4 ") + n + "(" + parameters + ");");
            decls.push_back("#pragma aux " + n + " \"_*\" parm routine [ecx]" + (*registers > 4 ? " [edx]" : "") + (eight ? " value [edx eax]" : " value [eax]") + " modify [eax ecx edx];");
            continue;
        }
        std::optional<std::int64_t> pop;
        if (const auto it = got.numbered.find(n); it != got.numbered.end()) pop = it->second.pop;
        else if (const auto by_c_name = got.renamed.find(n); by_c_name != got.renamed.end()) pop = by_c_name->second;   // (no library knows it by the C name)
        else if (const auto bytes = services.argument_bytes(imports.at(n), n)) pop = *bytes;
        if (const auto numbers = analyze::conventions::float_library(n); numbers && pop && *pop == 0) {
            const std::string taken(numbers->substr(numbers->find('\t') + 1));
            decls.push_back("double __cdecl " + n + "(" + text::replace_all(text::replace_all(taken, "4", "int4"), "8f", "double") + ");");
            continue;
        }
        // (its stub, `jmp [import]`, is called by the import's name further on. Not Windows 95's SMapLS_IP_EBP_12 and its like: they take their place from
        // EBP and a value in EAX, and nothing is pushed for them)
        const bool nothing = pop && *pop == 0 && takes_no_arguments(imports.at(n), n, texts) &&
                             std::ranges::all_of(got.stubs, [&](const auto& s) { return s.second != n || n.find("MapLS_IP_EBP_") != std::string::npos || called_with_nothing(s.first, texts); });
        // (handed on as well as called, `p = HeapFree;`: the linker knows a function that removes its arguments by how many bytes they are, which an open list
        // does not say. OLE32, COMCTL32 and MSACM32 of Windows NT 4 did not link.)
        const bool listed = pop && (handed.contains(n) || (*pop > 0 && internal::handed_on(n, texts) && internal::called_with(n, static_cast<std::size_t>(*pop / 4), texts)));
        decls.push_back(std::string(analyze::conventions::gives_eight_bytes(n) ? "int8 " : "int ") + conventions::name_of(pop && *pop == 0 && !nothing ? conventions::Convention::Cdecl : conventions::Convention::Stdcall) + " " + n + "(" +
                        (listed ? text::join(std::vector<std::string>(static_cast<std::size_t>(*pop / 4), "int4"), ",") : std::string()) + ");");
    }
    for (const std::string& n : order) {   // each function, declared before any use
        const auto it = declared.find(n);
        std::string head = it == declared.end() ? std::string() : it->second;
        if (!head.ends_with(")")) continue;
        if (internal::has(head, "__cdecl") && !internal::has(head.substr(std::min(head.size(), head.find('('))), "float4")) {   // (a float in an open list goes as a double)
            // The caller removes the arguments, so nothing in the binary fixes how many there are: the decompiler recovers each call
            // on its own evidence and callers need not agree with the definition. Declared with the list left open, each call
            // compiles as it was recovered. (A function that removes its own arguments -- the default here -- states their size in
            // its return, and keeps its full declaration.)
            head = head.substr(0, head.find('(')) + "()";
        }
        decls.push_back(head + ";");
        // (a floating-point result is in ST0 and one of 8 bytes in EDX:EAX, the compiler's own places for them: `value [eax]` said of such a function is
        // an error, and one in every function that calls it)
        static constexpr std::string_view kNotInEax[] = {"float", "double", "int8", "uint8", "xunknown8", "undefined8"};
        const std::string& heading = it->second;
        const bool in_eax = std::ranges::none_of(kNotInEax, [&](std::string_view t) { return heading.starts_with(t); });
        const std::string value = in_eax ? " value [eax]" : "";
        if (in_ecx.contains(n)) decls.push_back("#pragma aux " + n + " \"_*\" parm routine [ecx]" + value + " modify [eax ecx edx];");
        else if (in_edx.contains(n)) decls.push_back("#pragma aux " + n + " \"_*\" parm routine [ecx] [edx]" + value + " modify [eax ecx edx];");
        else if (const std::string taken = flat_registers_taken(it->second); !taken.empty()) {
            // (registers no convention names, the function's first parameters: said, or its callers in C put them on the stack, where the function --
            // assembly, most of the time -- has its first stack argument)
            decls.push_back("#pragma aux " + n + " \"_*\" parm " + (internal::has(heading, "__cdecl") ? "caller" : "routine") + taken + value + " modify exact [eax ecx edx];");
        }
    }
    // (one that has no C -- an assembly routine C cannot say -- and whose address is used, or that is called: declared, as what the program is built
    // with beside its C. NTOSKRNL's V86TrapDRecovery.)
    for (const std::string& n : order)
        if (const std::string* text = out.find(n); !declared.contains(n) && (text == nullptr || text->empty()) && (names.contains(n) || called.contains(n)))
            decls.push_back("int4 __cdecl " + n + "();");
    // (calls of methods through a table, their object in ECX: the type they are called through)
    if (std::ranges::any_of(out, [](const auto& f) { return internal::has(f.second, "(code_thiscall *"); })) {
        decls.push_back("typedef int4 code_thiscall();");
        decls.push_back("#pragma aux code_thiscall \"_*\" parm routine [ecx] value [eax] modify [eax ecx edx];");
    }
    // (and of functions with two arguments in registers)
    if (std::ranges::any_of(out, [](const auto& f) { return internal::has(f.second, "(code_fastcall *"); })) {
        decls.push_back("typedef int4 code_fastcall();");
        decls.push_back("#pragma aux code_fastcall \"_*\" parm routine [ecx] [edx] value [eax] modify [eax ecx edx];");
    }
    // the core's names for values of sizes C has no type for (5 bytes of a 64-bit product, 10 of a floating-point register): each is
    // given the next type that holds it. One left undeclared in a function's heading broke the header, and with it every function of
    // the module.
    std::vector<std::string> odd;
    std::set<std::string> types;
    for (const auto& [n, text] : declared) types.merge(of_function(trees.at(n), [&](auto&& tree) { return library.type_names(tree); }));
    for (const std::string& name : types) {
        if (!flat_is_odd_type_name(name) || flat_declares_type(internal::types_text(), name)) continue;
        const std::size_t digits_at = name.find_first_of("0123456789");
        const std::int64_t size = *text::parse_int<std::int64_t>(std::string_view(name).substr(digits_at), 10);
        const bool is_signed = name.starts_with("unkint") || name.starts_with("int");
        odd.push_back(std::string("typedef ") + (size > 8 ? "long double" : is_signed ? (size > 4 ? "long long" : "int") : (size > 4 ? "unsigned long long" : "unsigned int")) +
                      " " + name + ";");
    }
    // A module that is itself a C runtime (crtdll, msvcrt, mfc40, opengl32 ...) has functions of its own called sqrt, ldexp, floor: its
    // declarations are the ones that hold, and the helpers' library prototypes of the same names step aside.
    std::set<std::string> own_names;
    for (const std::string& d : decls) {
        const std::size_t paren = d.find('(');
        if (paren == std::string::npos) continue;
        const std::vector<std::string_view> words = text::split_ws(std::string_view(d).substr(0, paren));
        if (words.empty()) continue;
        std::string_view last = words.back();
        while (last.starts_with('*')) last.remove_prefix(1);
        own_names.emplace(last);
    }
    const auto libm = internal::libm_names();
    const bool clash = std::any_of(libm.begin(), libm.end(), [&](std::string_view l) { return own_names.contains(std::string(l)); });
    const std::string helpers = clash ? flat_without_declared_libm(internal::x86_helpers(), own_names) : internal::x86_helpers();
    const std::string odd_text = text::join(odd, "\n");
    const std::vector<std::string> structs = internal::struct_decls(struct_notes, std::string(internal::types_text()) + odd_text);
    std::string preamble = std::string(internal::types_text()) + odd_text + "\n" + internal::lines_of(structs) + std::string(internal::helpers_text()) + helpers + std::string(internal::float_bits_text()) +
                           text::join(decls, "\n") + "\n" + text::join(macros, "\n") + "\n";

    // `p->field` for `*(T *)(p + N)`: which accesses through a parameter are a structure's fields is the module's decision
    // (struct_text.plan, from the trees and the headings as written), and the functions it names are written again with theirs.
    std::set<std::string> declared_names;
    for (const auto& [n, text] : declared) declared_names.insert(n);
    std::map<std::uint64_t, std::string> by_address;
    for (const auto& [va, n] : got.by_va) by_address.emplace(static_cast<std::uint64_t>(va), n);
    struct_text::Analysis analysis;
    analysis.recover = [&](std::string_view) { return services.recover_structures(module); };
    analysis.parameter_names = [&](const std::string& fn) { return of_function(trees.at(fn), [&](auto&& tree) { return library.parameter_names(tree); }); };
    analysis.struct_accesses = [&](const std::string& fn, const std::string& param) {
        std::vector<struct_text::Access> accesses;
        for (const translate::native_l2::StructAccess& a : of_function(trees.at(fn), [&](auto&& tree) { return library.struct_accesses(tree, param); }))
            accesses.push_back({a.base, a.stars.size(), a.offset});
        return accesses;
    };
    const struct_text::Plan planned = struct_text::plan(module.generic_string(), declared_names, by_address, declared, analysis);
    std::set<std::string> used_structs;
    std::map<std::string, std::string> final_declared = declared;   // (each heading as last written: with its fields)
    sizes_so_far.clear();
    for (const std::string& n : order) {
        recovered_in(n);
        const auto it = planned.find(n);
        if (it == planned.end()) continue;
        ModuleFacts written = written_of.at(n);
        written.struct_fields = it->second;
        written.struct_sizes.swap(sizes_so_far);
        FunctionNotes& facts = trees.at(n);
        out.insert_or_assign(n, flat_trimmed(services.c_from_l2(out.at(n), facts, std::nullopt, &written).value_or(out.at(n))));
        written.struct_sizes.swap(sizes_so_far);
        used_structs.insert(written.structs_used.begin(), written.structs_used.end());
        if (written.declared && !written.declared->empty()) final_declared[n] = *written.declared;
    }
    if (!planned.empty()) preamble += struct_text::declarations(planned, used_structs);

    bool c_calls = false;
    const auto as_c_calls = [&](Va va, const std::set<std::int64_t>* fields) {
        const auto name = got.by_va.find(va);
        if (name == got.by_va.end() || !out.contains(name->second)) return;
        std::string as_c = flat_as_c_calls(out.at(name->second), fields);
        if (as_c == out.at(name->second)) return;
        out.insert_or_assign(name->second, std::move(as_c));
        c_calls = true;
    };
    for (const Va va : services.callers_of_c_pointers(module)) as_c_calls(va, nullptr);
    for (const auto& [va, fields] : services.fields_of_c_pointers(module)) as_c_calls(va, &fields);
    if (c_calls) preamble += "typedef int __cdecl ccode();\n";

    for (const std::string& name : order)
        if (const std::string* text = out.find(name); text != nullptr && text->find("unaff_E") != std::string::npos)
            if (std::string without = without_leftover_halves(*text); without != *text) out.insert_or_assign(name, std::move(without));

    for (const std::string& name : order)
        if (const std::string* text = out.find(name); text != nullptr && text->find("StackY_") != std::string::npos)
            if (std::string without = without_impossible_locals(*text); without != *text) out.insert_or_assign(name, std::move(without));
    for (const std::string& name : order)
        if (const std::string* text = out.find(name); text != nullptr && (text->find("StackY_") != std::string::npos || text->find("\n  code ") != std::string::npos || text->find("(ram0x") != std::string::npos))
            if (std::string with = with_declared_locals(*text); with != *text) {
                static const Regex three(R"(\bCONCAT31\(uRam([0-9a-f]{8}),)");
                three.for_each_match(with, [&](const RegexMatch& m) {
                    const std::string macro = std::format("#define uRam{0} (*(uint4 *)0x{0})\n", m.group(1));
                    if (!internal::has(preamble, "#define uRam" + std::string(m.group(1)) + " ")) preamble += macro;
                    return true;
                });
                out.insert_or_assign(name, std::move(with));
            }

    bool reads_fs = false;
    for (const std::string& name : order)
        if (const std::string* text = out.find(name); text != nullptr && text->find("unaff_FS_OFFSET + ") != std::string::npos)
            if (std::string with = with_fs_reads(*text); with != *text) {
                out.insert_or_assign(name, std::move(with));
                reads_fs = true;
            }
    if (reads_fs) preamble += fs_helpers();

    std::map<std::string, std::string> stubs;
    for (const auto& [name, import] : got.stubs)
        if (name != import && std::ranges::binary_search(used, import)) stubs.emplace(name, import);
    if (!variables.names.empty() || !stubs.empty())
        for (const std::string& name : order)
            if (const std::string* text = out.find(name); text != nullptr && !text->empty() && !stubs.contains(name)) out.insert_or_assign(name, internal::without_stubs(variables.named(*text), stubs));

    {
        std::vector<const std::string*> now;
        for (const std::string& name : order)
            if (const std::string* text = out.find(name); text != nullptr) now.push_back(text);
        std::map<std::string, std::string> opened;
        for (const std::string& name : order) {
            const auto head = final_declared.find(name);
            if (head == final_declared.end() || !internal::has(head->second, "__cdecl") || !out.contains(name)) continue;
            std::string text = out.at(name);
            const std::vector<const std::string*>& all = now;
            std::vector<const std::string*> others;
            for (const std::string* t : all)
                if (t != out.find(name)) others.push_back(t);
            others.push_back(&text);
            const std::optional<std::string> with = internal::open_list(name, head->second, text, others);
            if (!with) continue;
            const std::string line = head->second.substr(0, head->second.find('(')) + "();\n";
            if (const std::size_t at = preamble.find(line); at != std::string::npos) preamble.replace(at, line.size(), *with + ";\n");
            head->second = *with;
            opened.emplace(name, std::move(text));
        }
        for (auto& [name, text] : opened) out.insert_or_assign(name, std::move(text));
        std::map<std::string, std::size_t, std::less<>> parameters;
        for (const auto& [name, heading] : final_declared) {
            const std::size_t open = heading.find('(');
            if (open == std::string::npos || !heading.ends_with(")") || !internal::has(heading, "__cdecl") || !out.contains(name)) continue;
            const std::string_view inside = std::string_view(heading).substr(open + 1, heading.size() - open - 2);
            if (inside.empty() || inside == "void" || internal::has(inside, "(") || internal::has(inside, "...")) continue;
            parameters.emplace(name, static_cast<std::size_t>(std::ranges::count(inside, ',')) + 1);
        }
        std::set<std::string, std::less<>> wide;   // the functions that give back 64 bits
        for (const auto& [name, heading] : final_declared)
            if (heading.starts_with("int8 ") || heading.starts_with("uint8 ")) wide.insert(name);
        for (const std::string& name : order)
            if (const std::string* text = out.find(name); text != nullptr)
                if (std::string all = internal::with_numbers_as_structures(internal::with_parts_of_wide_numbers(internal::with_all_arguments(*text, parameters)), wide); all != *text)
                    out.insert_or_assign(name, std::move(all));
        now.clear();
        for (const std::string& name : order)
            if (const std::string* text = out.find(name); text != nullptr) now.push_back(text);
        preamble += internal::helpers_used(now);
    }

    // Each `__try` the decompiler was shown, in its own words.
    std::map<Va, std::size_t> uncaught;   // the cells of those that could not be written, each with its place in its function's codebreaker_not_caught
    std::vector<std::string> finals{std::string(tries::kKeeps)};   // (which a `__try` that could not be written still calls)
    for (const auto& [va, frame] : got.tries) {
        const auto name = got.by_va.find(va);
        if (name == got.by_va.end() || !out.contains(name->second) || out.at(name->second).empty()) continue;
        std::string why;
        if (std::optional<std::string> with = tries::written(out.at(name->second), frame, &why)) {
            out.insert_or_assign(name->second, std::move(*with));
            // (the code of its `__finally` is in it now, and no function of its own)
            for (const Va block : frame.finals)
                if (const auto part = got.by_va.find(block); part != got.by_va.end()) finals.push_back(part->second);
        }
        else {
            // (left as it is shown, with the cells that say where the `__try` begins and ends in a variable: it does what it does where no exception comes, which
            // is not caught. At their made-up addresses there is nothing, and every call of the function stopped the program: WINMM's ValidateReadPointer.)
            // (the variable is the function's own: in the header, each of a module's files had all of them, 21 KB of ADVAPI32)
            std::size_t count = 0, room = 0;
            for (const tries::Marker& m : frame.markers)
                for (const Va at : {m.cell, m.cell + 4, m.cell + 8, m.cell + 12}) {
                    const std::string number = std::format("*){:#x})", at), number8 = std::format("*)0x{:08x})", at);
                    for (const std::string& there : {number, number8})
                        if (internal::has(preamble, there)) {
                            const auto [cell, fresh] = uncaught.emplace(at, count);
                            count += fresh ? 1 : 0;
                            preamble = text::replace_all(preamble, there, std::format("*)&codebreaker_not_caught[{}])", cell->second));
                        }
                    if (const auto cell = uncaught.find(at); cell != uncaught.end()) room = std::max(room, cell->second + 1);
                }
            std::string as_shown = out.at(name->second);
            if (const std::size_t body = as_shown.find("\n{\n"); room != 0 && body != std::string::npos)
                as_shown.insert(body + 3, std::format("  static uint4 codebreaker_not_caught[{}];   /* stands for where the __try begins and ends */\n", room));
            out.insert_or_assign(name->second, "/* its __try could not be written (" + why + "): an exception in it is not caught */\n" + as_shown);
        }
    }

    for (const auto& [va, depth] : got.depths)
        if (const auto name = got.by_va.find(va); name != got.by_va.end())
            if (const std::string* text = out.find(name->second); text != nullptr)
                if (std::string whole = with_whole_frame(*text, depth); whole != *text) out.insert_or_assign(name->second, std::move(whole));
    for (const std::string& name : order)
        if (const std::string* text = out.find(name); text != nullptr)
            if (std::string shallow = internal::with_shallow_blocks(*text); shallow != *text) out.insert_or_assign(name, std::move(shallow));

    // (a `__finally` of such a function stays a function of its own, which asks for the same cells: it has its own variable. NTFS's NtfsAllocateBitmapRun)
    if (!uncaught.empty()) {
        static const Regex stands(R"(#define (\w+) \(\*\([\w *]+\*\)&codebreaker_not_caught\[(\d+)\]\))"), word(R"(\b\w*Ram[0-9a-f]+\b)");
        std::map<std::string, std::size_t, std::less<>> cell_of;
        stands.for_each_match(preamble, [&](const RegexMatch& m) { cell_of.emplace(std::string(m.group(1)), text::parse_int<std::size_t>(m.group(2), 10).value_or(0)); return true; });
        for (const std::string& name : order) {
            const std::string* text = out.find(name);
            if (text == nullptr || internal::has(*text, "codebreaker_not_caught[")) continue;
            std::size_t room = 0;
            word.for_each_match(*text, [&](const RegexMatch& m) {
                if (const auto cell = cell_of.find(m.group(0)); cell != cell_of.end()) room = std::max(room, cell->second + 1);
                return true;
            });
            const std::size_t body = text->find("\n{\n");
            if (room == 0 || body == std::string::npos) continue;
            std::string with = *text;
            with.insert(body + 3, std::format("  static uint4 codebreaker_not_caught[{}];   /* stands for where the __try begins and ends */\n", room));
            out.insert_or_assign(name, std::move(with));
        }
    }

    std::set<std::string> c_functions;   // whose caller takes the arguments off
    for (const std::string& line : decls)
        if (const std::size_t at = line.find("__cdecl "), open = line.find('('); at != std::string::npos && open != std::string::npos && at < open) c_functions.insert(line.substr(at + 8, open - at - 8));
    bool fs = false, task = false, table = false, entry = false;
    for (const std::string& name : order) {
        const std::string* text = out.find(name);
        if (text == nullptr || text->empty()) continue;
        std::string with = with_code_fields_counted(with_c_words(with_fs_base(*text)), structs);
        if (!c_functions.empty()) with = with_c_functions_as_code(with, c_functions);
        fs = fs || internal::has(with, "fs_base()");
        task = task || internal::has(with, "_task_register(");
        table = table || internal::has(with, "_local_table_register(");
        entry = entry || internal::has(with, "stack_on_entry()");
        if (with != *text) out.insert_or_assign(name, std::move(with));
    }
    if (fs) preamble += fs_base_helper();
    if (task) preamble += "static uint2 store_task_register(void)\n{\n  uint2 value;\n  __asm { str value }\n  return value;\n}\n"
                          "static void load_task_register(uint2 value)\n{\n  __asm { ltr value }\n}\n";
    if (entry) preamble += "/* ESP as the calling function found it: that one's frame begins one word below (the compiler keeps one in every function, /Oy-) */\n"
                           "static uint4 stack_on_entry(void)\n{\n  uint4 value;\n  __asm { mov eax, [ebp] }\n  __asm { add eax, 4 }\n  __asm { mov value, eax }\n  return value;\n}\n";
    if (table) preamble += "static uint2 store_local_table_register(void)\n{\n  uint2 value;\n  __asm { sldt value }\n  return value;\n}\n"
                           "static void load_local_table_register(uint2 value)\n{\n  __asm { lldt value }\n}\n";

    Compilable32 result;
    result.preamble = std::move(preamble);
    result.order = order;
    result.by_va = got.by_va;
    for (const std::string& name : finals) {
        const bool named = std::ranges::any_of(order, [&](const std::string& n) {
            const std::string* text = n == name ? nullptr : out.find(n);
            return text != nullptr && internal::named_in(name, std::span(&text, 1));
        });
        const auto head = final_declared.find(name);
        if (named || head == final_declared.end()) continue;
        std::erase(result.order, name);
        std::erase_if(result.by_va, [&](const auto& f) { return f.second == name; });
        out.erase(name);
        for (const std::string& line : decls)
            if (internal::has(line, " " + name + "("))
                if (const std::size_t at = result.preamble.find(line + "\n"); at != std::string::npos) result.preamble.erase(at, line.size() + 1);
        final_declared.erase(head);
    }
    result.imports = used;
    result.in_ecx = std::move(in_ecx);
    result.in_edx = std::move(in_edx);
    if (got.packed.empty())   // (packed trees are none of them kept)
        for (const std::string& n : order)
            if (const FunctionNotes* f = notes_of(n); f != nullptr && f->l2 != nullptr && out.contains(n)) result.docs[n] = f->l2;
    for (const auto& [n, head] : final_declared)
        if (head.ends_with(")")) result.declarations[n] = head + ";";
    result.texts = std::move(out);
    result.arena = got.arena;
    return result;
}

// ---- PowerPC --------------------------------------------------------------------------------------------------

ModulePPC compilable_powerpc(Services& services, const std::filesystem::path& module, const std::filesystem::path& outdir) {
    const translate::native_l2::Library& library = services.library();
    describe::PowerPcFacts image = services.powerpc_facts(module);
    // (the L2 documents kept, and each function's C written from its own here, by the C back end with the PowerPC path's passes)
    std::vector<Va> starts;
    Decompiled got = services.raw(module, starts, outdir);
    OrderedMap<std::string, std::string> out = std::move(got.texts);
    const std::vector<std::string>& order = got.order;
    std::map<Va, std::set<std::int64_t>> sizes;
    std::set<std::string> novalue;
    std::map<std::string, translate::native_l2::ModuleNames> named;
    std::map<std::string, std::string> declared;
    const std::set<std::string> order_set(order.begin(), order.end());
    for (const std::string& n : order) {
        FunctionNotes none;
        FunctionNotes& facts = got.notes.contains(n) ? got.notes.at(n) : none;
        for (const core16::GlobalNote& g : facts.globals) sizes[g.address].insert(g.bytes);
        ModuleFacts written;
        written.path = ModuleFacts::Path::PowerPc;
        written.functions = order_set;
        if (facts.l2 != nullptr) out.insert_or_assign(n, services.c_from_l2(out.at(n), facts, std::nullopt, &written).value_or(out.at(n)));
        if (!facts.from_l2) {
            // (a function the back end declines -- a node it does not write -- is one the decompiler could not make, as one whose
            // decompile failed: no C, so no declaration, and the build leaves it to the original)
            if (facts.l2 != nullptr) out.insert_or_assign(n, "/* " + n + ": its C could not be written from L2 */");
            out.insert_or_assign(n, flat_trimmed(out.at(n)));
            continue;
        }
        named[n] = of_function(facts, [&](auto&& tree) { return library.module_names32(tree); });   // (what its tree names, as its text does)
        if (written.declared) declared[n] = *written.declared;
        out.insert_or_assign(n, flat_trimmed(out.at(n)));
        if (written.novalue) novalue.insert(n);   // (every function leaves something in r3 and callers are free to use it: a `void` result is uint8)
    }
    std::set<std::string> names, called_through, called;
    for (const auto& [function, x] : named) {
        names.insert(x.names.begin(), x.names.end());
        called_through.insert(x.called_through.begin(), x.called_through.end());
        called.insert(x.calls.begin(), x.calls.end());
    }
    std::vector<std::string> macros;
    std::set<std::pair<std::string, std::string>> ramnames;
    for (const std::string& n : names)
        if (const auto ram = internal::parse_ram_name(n)) ramnames.insert(*ram);
    for (const auto& [pre, addr] : ramnames) {
        const Va a = *text::parse_int<Va>(addr, 16);
        std::int64_t size = 4;
        bool seen = false;
        if (const auto it = sizes.find(a); it != sizes.end()) {
            for (const std::int64_t x : it->second) {
                if (x <= 8 && (!seen || x > size)) {
                    size = x;
                    seen = true;
                }
            }
        }
        macros.push_back("#define " + pre + "Ram" + addr + " (*(" + ram_type(pre, size, called_through.contains(pre + "Ram" + addr)) + " *)0x" + addr + ")");
    }
    // a call to a place in the original the decompiler was not told is a function: called there, in the original, which is in memory
    // beside the rebuilt image when it is judged
    Va lo_image = INT64_MAX, hi_image = INT64_MIN;
    for (const describe::PowerPcFacts::Span& s : image.spans) {
        lo_image = std::min(lo_image, s.va);
        hi_image = std::max(hi_image, s.va + static_cast<Va>(s.length));
    }
    std::set<std::string> func_addrs;
    for (const std::string& n : names) {
        if (n.size() != 15 || !n.starts_with("func_0x")) continue;
        const std::string digits = n.substr(7);
        if (std::all_of(digits.begin(), digits.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); })) func_addrs.insert(digits);
    }
    for (const std::string& addr : func_addrs) {
        const Va v = *text::parse_int<Va>(addr, 16);
        if (lo_image <= v && v < hi_image && !out.contains("func_0x" + addr)) macros.push_back("#define func_0x" + addr + " ((code *)0x" + addr + ")");
    }
    std::vector<std::string> used, decls;
    for (const std::string& n : called) {   // (`import<library>_ord_<n>`)
        const std::size_t ord = n.find("_ord_");
        if (!n.starts_with("import") || ord == std::string::npos || ord == 6) continue;
        const std::string_view library_number = std::string_view(n).substr(6, ord - 6), ordinal = std::string_view(n).substr(ord + 5);
        auto all_digits = [](std::string_view s) { return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }); };
        if (all_digits(library_number) && all_digits(ordinal)) used.push_back(n);
    }
    for (const std::string& n : used) decls.push_back("uint8 " + n + "();");
    for (const std::string& n : order) {
        const auto it = declared.find(n);
        if (it == declared.end() || !internal::has(it->second, "(")) continue;
        decls.push_back(it->second.substr(0, it->second.find('(')) + "();");
    }
    // The structures recovered for each function (its facts), declared before the prototypes: a function returning a pointer to one
    // names it in its prototype, which every body includes.
    const std::string types = text::replace_all(internal::types_text(), "typedef int code();", "typedef uint8 code();") + std::string(internal::helpers_text()) +
                              std::string(internal::float_bits_text()) + std::string(internal::powerpc_text());
    std::vector<StructNote> all_structs;
    for (const std::string& n : order)
        if (const auto it = got.notes.find(n); it != got.notes.end()) all_structs.insert(all_structs.end(), it->second.structs.begin(), it->second.structs.end());
    const std::vector<std::string> structs = internal::struct_decls(all_structs, types);
    const std::string header = types + internal::lines_of(structs) + text::join(decls, "\n") + "\n" + text::join(macros, "\n") + "\n";
    ModulePPC m;
    OrderedMap<std::uint64_t, std::string> by_address;
    for (const auto& [va, n] : got.by_va) by_address.insert_or_assign(static_cast<std::uint64_t>(va), n);
    m.made = translate::l2::Made::of(text::lower(module.filename().string()), header, out, order, by_address);
    m.novalue = std::move(novalue);
    std::map<std::string, std::int64_t> by_name;
    for (const auto& [address, name] : image.imports) by_name[name] = address;
    for (const std::string& n : used)
        if (const auto it = by_name.find(n); it != by_name.end()) m.externs[n] = it->second;
    for (const auto& [function, x] : named)
        for (const auto& [callee, arguments] : x.arity) m.calls[callee].insert(arguments);
    std::set<std::string> extern_names;
    for (const auto& [k, v] : m.externs) extern_names.insert(k);
    m.argc = call_counts(m.calls, extern_names);
    m.image = std::move(image);
    return m;
}

}  // namespace cb::decompile::c_text
