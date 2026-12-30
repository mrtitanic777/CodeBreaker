// build/source_form.cpp -- a built module's source form (see source_form.hpp).

#include "build/source_form.hpp"

#include <algorithm>
#include <cctype>
#include <format>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "decompile/calls16.hpp"

namespace cb::build::source_form {

namespace stdfs = std::filesystem;

namespace {

bool sf_ident_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool sf_ident_char(char c) { return sf_ident_start(c) || (c >= '0' && c <= '9'); }

// Words a name may not be: C's keywords and Watcom's, and the assembler's instructions, registers and directives that the build's
// pieces use (a name the assembler would read as one of these).
const std::set<std::string>& sf_reserved() {
    static const std::set<std::string> words = [] {
        std::set<std::string> w;
        for (const char* k : {"auto", "break", "case", "char", "const", "continue", "default", "do", "double", "else", "enum", "extern", "float", "for",
                              "goto", "if", "inline", "int", "long", "register", "restrict", "return", "short", "signed", "sizeof", "static",
                              "struct", "switch", "typedef", "union", "unsigned", "void", "volatile", "while", "far", "near", "huge", "pascal",
                              "cdecl", "fortran", "interrupt", "export", "loadds", "saveregs", "based", "segment", "segname", "self",
                              // the assembler
                              "offset", "seg", "ptr", "byte", "word", "dword", "fword", "qword", "tbyte", "short", "near", "far", "proc", "endp",
                              "ends", "end", "assume", "extrn", "public", "group", "db", "dw", "dd", "dq", "dt", "dup", "equ", "label", "org",
                              "align", "even", "this", "type", "length", "size", "width", "mask", "high", "low", "highword", "lowword", "and", "or",
                              "xor", "not", "shl", "shr", "mod", "eq", "ne", "lt", "le", "gt", "ge", "call", "jmp", "ret", "retf", "push", "pop",
                              "mov", "lea", "les", "lds", "int", "in", "out", "loop", "nop", "lock", "rep", "ax", "bx", "cx", "dx", "si", "di", "bp",
                              "sp", "cs", "ds", "es", "ss", "fs", "gs", "al", "ah", "bl", "bh", "cl", "ch", "dl", "dh", "eax", "ebx", "ecx", "edx",
                              "esi", "edi", "ebp", "esp", "st", "include", "includelib", "comment", "name", "title", "subttl", "page", "option",
                              "struc", "record", "macro", "endm", "local", "if", "else", "endif"})
            w.insert(k);
        return w;
    }();
    return words;
}

std::string sf_backslashed(std::string_view p) { return text::replace_all(p, "/", "\\"); }

// The object a `file` line of the link names, without ".obj".
std::optional<std::string> sf_linked_object(std::string_view line) {
    const std::string_view l = text::trim(line);
    if (!l.starts_with("file ")) return std::nullopt;
    std::string_view stem = text::trim(l.substr(5));
    if (stem.ends_with(".obj")) stem.remove_suffix(4);
    return std::string(stem);
}

// The command line of a tool the build ran (without the program's folder: wmake finds it on PATH).
std::string sf_command_of(const functions::MadeObject& made, std::string_view object, std::string_view source) {
    if (made.tool == "x86asm") return std::format("codebreaker assemble -f obj -o {} {}", object, source);   // (CodeBreaker's own assembler)
    if (made.tool == "own-asm16") return std::format("codebreaker assemble --target i86 -o {} {}", object, source);
    // (C by CodeBreaker's compiler, x86cc, the one the build compiled with: it has gone on from OpenWatcom's wcc -- a real-mode module's
    // far frames, for one -- so OpenWatcom's own wcc.exe would not make the build's objects)
    std::string out = made.tool == "wcc"      ? std::string("codebreaker compile --target i86")
                      : made.tool == "wcc386" ? std::string("codebreaker compile --target i386")
                                              : made.tool;
    if (made.by_own_front) out += " --own-front";
    for (const std::string& f : made.flags) out += " " + f;
    out += std::format(" -fo={} {}", object, source);
    return out;
}

// What the makefile says of itself.
constexpr std::string_view sf_kMakefileHead =
    "# {0} -- the module's source form, as `codebreaker build` wrote it from the module it rebuilt: every object of the image\n"
    "# from the sources beside this file, with OpenWatcom's tools, CodeBreaker's linker (the one that linked the build) and the\n"
    "# options the build used.\n"
    "#\n"
    "#     set WATCOM=<OpenWatcom>  (its binnt64 or binnt on PATH; INCLUDE as OpenWatcom's setvars sets it, for the resources)\n"
    "#                              (codebreaker.exe on PATH: `codebreaker link` is the linker)\n"
    "#     wmake                    links m.dll, the image the build made of {0}\n"
    "#\n"
    "# The C pieces are the functions written in C; the asm pieces are those written in assembly, each with its reason as its first\n"
    "# lines; data.c is the module's data. stub.exe is the original's DOS part, carried as it is.\n"
    "\n"
    ".ERASE\n"
    ".EXTENSIONS:\n"
    "\n";

// The same for a module our own compiler built.
constexpr std::string_view sf_kOwnMakefileHead =
    "# {0} -- the module's source form, as `codebreaker build` wrote it from the module it rebuilt: every object of the image\n"
    "# from the sources beside this file, with CodeBreaker's compiler, assembler, resource compiler and linker and the options the\n"
    "# build used.\n"
    "#\n"
    "#     codebreaker nmake        links m.dll, the image the build made of {0}  (codebreaker.exe on PATH)\n"
    "#\n"
    "# The C pieces are the functions written in C; the asm pieces are those written in assembly, each with its reason as its first\n"
    "# lines; data.c is the module's data. stub.exe is the original's DOS part, carried as it is.\n"
    "\n"
    ".SUFFIXES:\n"
    "\n";

}  // namespace

// ---- names ----------------------------------------------------------------------------------------------------------------------

std::string rename_identifiers(std::string_view text, const std::map<std::string, std::string>& names) {
    if (names.empty()) return std::string(text);
    std::string out;
    out.reserve(text.size() + text.size() / 8);
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (!sf_ident_start(c) || (i > 0 && sf_ident_char(text[i - 1]))) {
            out += c;
            ++i;
            continue;
        }
        std::size_t e = i + 1;
        while (e < text.size() && sf_ident_char(text[e])) ++e;
        const std::string_view word = text.substr(i, e - i);
        if (const auto it = names.find(std::string(word)); it != names.end()) {
            out += it->second;
        } else if (word.size() > 1 && word[0] == '_') {
            const auto bare = names.find(std::string(word.substr(1)));
            if (bare != names.end()) out += "_" + bare->second;
            else out += word;
        } else {
            out += word;
        }
        i = e;
    }
    return out;
}

// (the types the decompiler writes a variable of one word with, in the period's spelling and its own)
static const std::set<std::string, std::less<>> kWordTypes = {"int", "WORD", "UINT", "unsigned int", "unsigned", "short", "unsigned short",
                                                             "int2", "uint2", "xunknown2"};

std::size_t retype_prototype(std::string& header, std::string_view function, const std::map<std::string, std::string>& types) {
    if (types.empty() || function.empty()) return 0;
    std::size_t made = 0;
    std::size_t at = 0;
    while ((at = header.find(function, at)) != std::string::npos) {
        const std::size_t open = at + function.size();
        const bool starts = at == 0 || !sf_ident_char(header[at - 1]);
        at = open;
        if (!starts || open >= header.size() || header[open] != '(') continue;
        const std::size_t close = header.find(')', open);
        const std::size_t line_end = header.find('\n', open);
        if (close == std::string::npos || (line_end != std::string::npos && close > line_end)) continue;
        if (header.find('(', open + 1) < close) continue;   // (a function pointer among them: not one word each)
        // a prototype ends with `);` on its line
        std::size_t after = close + 1;
        while (after < header.size() && (header[after] == ' ' || header[after] == '\t')) ++after;
        if (after >= header.size() || header[after] != ';') continue;
        std::string args;
        std::size_t from = open + 1;
        bool first = true;
        while (from <= close) {
            std::size_t comma = header.find(',', from);
            if (comma == std::string::npos || comma > close) comma = close;
            const std::string_view arg(header.data() + from, comma - from);
            std::string written(arg);
            const std::string_view t = text::trim(arg);
            if (const std::size_t space = t.rfind(' '); space != std::string_view::npos) {
                const std::string_view type = text::trim(t.substr(0, space)), name = t.substr(space + 1);
                if (kWordTypes.contains(type))
                    if (const auto to = types.find(std::string(name)); to != types.end()) {
                        written = std::string(first ? "" : " ") + to->second + " " + std::string(name);
                        ++made;
                    }
            }
            if (!first) args.push_back(',');
            args += written;
            first = false;
            from = comma + 1;
        }
        header.replace(open + 1, close - open - 1, args);
        at = open + 1 + args.size();
    }
    return made;
}

std::size_t retype_declarations(std::string& text, const std::map<std::string, std::string>& types, std::set<std::string>* used,
                                std::map<std::string, std::string>* retyped) {
    const auto& kWord = kWordTypes;
    if (types.empty()) return 0;
    std::size_t made = 0;
    std::string out;
    out.reserve(text.size() + 64);
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        std::string_view line(text.data() + at, end - at);
        const bool cr = !line.empty() && line.back() == '\r';
        if (cr) line.remove_suffix(1);
        std::size_t lead = 0;
        while (lead < line.size() && (line[lead] == ' ' || line[lead] == '\t')) ++lead;
        std::string_view decl = line.substr(lead);
        bool done = false;
        // `<type> <name>;` -- a local's declaration, or a parameter's before the function's brace
        if (decl.size() > 2 && decl.back() == ';') {
            const std::string_view words = decl.substr(0, decl.size() - 1);
            const std::size_t space = words.rfind(' ');
            if (space != std::string_view::npos) {
                const std::string_view type = text::trim(words.substr(0, space)), name = words.substr(space + 1);
                if (kWord.contains(type))
                    if (const auto t = types.find(std::string(name)); t != types.end()) {
                        out.append(line.substr(0, lead));
                        out.append(t->second + " " + std::string(name) + ";");
                        if (used != nullptr) used->insert(t->second);
                        if (retyped != nullptr) (*retyped)[std::string(name)] = t->second;
                        ++made;
                        done = true;
                    }
            }
        }
        if (!done) out.append(line);
        if (cr) out.push_back('\r');
        if (end < text.size()) out.push_back('\n');
        at = end + 1;
    }
    text = std::move(out);
    return made;
}

namespace {

// What a type of the SDK's is, as the words a Pascal call passes: 0 void, 1 a word, 2 two words, 3 a far pointer; -1 not one name known.
int sf_sdk_kind(std::string_view t) {
    if (t == "void" || t == "VOID") return 0;
    if (t == "int" || t == "unsigned" || t == "short" || t == "WORD" || t == "UINT" || t == "BOOL" || t == "HFILE" || t == "ATOM" ||
        t == "WPARAM" || t == "GLOBALHANDLE" || t == "LOCALHANDLE")
        return 1;
    if (t == "DWORD" || t == "LONG" || t == "LPARAM" || t == "COLORREF") return 2;
    if (t == "FARPROC") return 3;
    const bool upper = std::ranges::all_of(t, [](char c) { return (c >= 'A' && c <= 'Z'); });
    if (upper && t.size() >= 3 && t[0] == 'H') return 1;                        // HWND, HDC, HANDLE ...
    if (upper && t.size() >= 3 && t.starts_with("LP")) return 3;                // LPSTR, LPRECT ...
    return -1;
}

// The same of a type the build's declaration has.
int sf_build_kind(std::string_view t) {
    if (t == "void") return 0;
    if (t == "void __far *") return 3;
    if (t == "WORD" || t == "int" || t == "uint2" || t == "int2" || t == "unsigned" || t == "short") return 1;
    if (t == "DWORD" || t == "LONG" || t == "uint4" || t == "int4") return 2;
    return -1;
}

// An SDK type as one name: FAR, NEAR and const are no part of it ("" for a type of more than one word).
std::string sf_sdk_name(std::string_view t) {
    std::string name;
    for (std::string_view w : text::split(t, ' ')) {
        w = text::trim(w);
        if (w.empty() || w == "FAR" || w == "far" || w == "NEAR" || w == "near" || w == "const" || w == "CONST") continue;
        if (!name.empty()) return {};
        name = std::string(w);
    }
    return text::is_identifier(name) ? name : std::string();
}

// The SDK's spelling of `build_type` where the two are the same words (else the build's own).
// `result`: the build declares every import's result as two words (DX:AX, whatever the import returns): the SDK's void is the same code
// where nothing reads it; one of one word is not (the compiler then keeps a value in DX across the call), so the build's stays.
std::string sf_declared_as(std::string_view build_type, std::string_view sdk_type, std::set<std::string>* used, bool result = false) {
    std::string name = sf_sdk_name(sdk_type);
    if (name == "VOID") name = "void";
    const int kind = name.empty() ? -1 : sf_sdk_kind(name);
    const int build_kind = sf_build_kind(build_type);
    if (kind < 0 || (kind != build_kind && !(result && build_kind == 2 && kind == 0))) return std::string(build_type);
    if (used != nullptr && name != "void" && name != "int" && name != "unsigned" && name != "short" && name != "WORD" && name != "DWORD" &&
        name != "LONG")
        used->insert(name);
    return name;
}

}  // namespace

void valued_calls(std::string_view text, const std::set<std::string>& symbols, std::set<std::string>& read) {
    std::size_t i = 0;
    while (i < text.size()) {
        if (!sf_ident_start(text[i]) || (i > 0 && sf_ident_char(text[i - 1]))) {
            ++i;
            continue;
        }
        std::size_t e = i + 1;
        while (e < text.size() && sf_ident_char(text[e])) ++e;
        const std::string word(text.substr(i, e - i));
        if (symbols.contains(word) && e < text.size() && text[e] == '(') {
            std::size_t s = i;   // (what is before it on its line)
            while (s > 0 && (text[s - 1] == ' ' || text[s - 1] == '\t')) --s;
            if (s > 0 && text[s - 1] != '\n') read.insert(word);   // (not a statement of its own)
        }
        i = e;
    }
}

std::size_t sdk_import_declarations(std::string& header, const std::map<std::string, std::pair<std::string, std::vector<std::string>>>& sdk,
                                    std::set<std::string>* used, const std::set<std::string>* read) {
    if (sdk.empty()) return 0;
    static constexpr std::string_view kPascal = " __far __pascal ";
    std::size_t made = 0;
    std::string out;
    out.reserve(header.size() + 256);
    std::size_t at = 0;
    while (at < header.size()) {
        const std::size_t end = std::min(header.find('\n', at), header.size());
        std::string_view line(header.data() + at, end - at);
        const bool cr = !line.empty() && line.back() == '\r';
        if (cr) line.remove_suffix(1);
        std::string written(line);
        const std::size_t pascal = line.find(kPascal), open = line.find('(');
        if (line.starts_with("extern ") && pascal != std::string_view::npos && open != std::string_view::npos && open > pascal &&
            line.ends_with(");")) {
            const std::string symbol(text::trim(line.substr(pascal + kPascal.size(), open - pascal - kPascal.size())));
            const std::string_view result = text::trim(line.substr(7, pascal - 7));
            const std::string_view list = line.substr(open + 1, line.size() - 2 - open - 1);
            const auto known = sdk.find(symbol);
            std::vector<std::string> params;
            if (list != "void")
                for (std::string_view p : text::split(list, ',')) params.emplace_back(text::trim(p));
            if (known != sdk.end() && params.size() == known->second.second.size() && list.find('(') == std::string_view::npos) {
                std::vector<std::string> types;
                for (std::size_t k = 0; k < params.size(); ++k) types.push_back(sf_declared_as(params[k], known->second.second[k], used));
                // (the result: void where nothing reads it)
                const bool keep = read != nullptr && read->contains(symbol);
                const std::string returns = keep ? std::string(result) : sf_declared_as(result, known->second.first, used, true);
                written = "extern " + returns + std::string(kPascal) + symbol + "(" + (types.empty() ? std::string("void") : text::join(types, ", ")) + ");";
                if (written != line) ++made;
            }
        }
        out += written;
        if (cr) out.push_back('\r');
        if (end < header.size()) out.push_back('\n');
        at = end + 1;
    }
    header = std::move(out);
    return made;
}

namespace {

// The bytes of a type the SDK's header declares a structure's field with, or 0 for one this does not know.
int sf_sdk_type_size(std::string_view type, const std::map<std::string, SdkStructure>& known) {
    if (type.find('*') != std::string_view::npos)
        return type.find("FAR") != std::string_view::npos || type.find("far") != std::string_view::npos ? 4 : 2;
    std::string word;
    bool sign_word = false;
    for (std::string_view w : text::split(type, ' ')) {
        w = text::trim(w);
        if (w.empty() || w == "const" || w == "CONST") continue;
        if (w == "unsigned" || w == "signed") {
            sign_word = true;
            continue;
        }
        if (!word.empty()) return 0;
        word = std::string(w);
    }
    if (word.empty()) return sign_word ? 2 : 0;
    if (word == "BYTE" || word == "char") return 1;
    if (word == "int" || word == "short" || word == "UINT" || word == "WORD" || word == "BOOL" || word == "WPARAM" || word == "ATOM" ||
        word == "HFILE")
        return 2;
    if (word == "LONG" || word == "DWORD" || word == "LPARAM" || word == "COLORREF" || word == "LRESULT" || word == "long") return 4;
    if (const auto s = known.find(word); s != known.end()) return s->second.size;
    const bool upper = std::ranges::all_of(word, [](char c) { return c >= 'A' && c <= 'Z'; });
    if (upper && word.size() >= 3 && word[0] == 'H') return 2;
    if (upper && (word.starts_with("LP") || word.ends_with("PROC"))) return 4;
    return 0;
}

// A field's type as the source form's header writes it (the SDK's name; a pointer as a far pointer to nothing).
std::string sf_written_field_type(std::string_view type, const std::map<std::string, SdkStructure>& known, std::set<std::string>* used) {
    if (type.find('*') != std::string_view::npos)
        return type.find("FAR") != std::string_view::npos || type.find("far") != std::string_view::npos ? "void __far *" : "void *";
    std::string written;
    for (std::string_view w : text::split(type, ' ')) {
        w = text::trim(w);
        if (w.empty() || w == "const" || w == "CONST") continue;
        written += (written.empty() ? "" : " ") + std::string(w);
    }
    static const std::set<std::string, std::less<>> kPlain = {"BYTE", "char", "unsigned char", "int", "short", "unsigned", "unsigned int",
                                                             "WORD", "DWORD", "LONG", "long", "unsigned short", "unsigned long"};
    if (!kPlain.contains(written) && !known.contains(written) && used != nullptr) used->insert(written);
    return written;
}

// The structure a parameter's type points to (LPRECT, LPCRECT, RECT FAR *: RECT), or "".
std::string sf_pointed_structure(std::string_view type, const std::map<std::string, SdkStructure>& structures) {
    std::string word;
    bool star = false;
    for (std::string_view w : text::split(type, ' ')) {
        w = text::trim(w);
        while (!w.empty() && w.back() == '*') {
            star = true;
            w.remove_suffix(1);
        }
        if (w.empty() || w == "const" || w == "CONST" || w == "FAR" || w == "far") continue;
        if (w == "*") {
            star = true;
            continue;
        }
        if (!word.empty()) return {};
        word = std::string(w);
    }
    if (star) return structures.contains(word) ? word : std::string();
    if (!word.starts_with("LP")) return {};
    const std::string rest = word.substr(2);
    if (structures.contains(rest)) return rest;
    if (rest.starts_with("C") && structures.contains(rest.substr(1))) return rest.substr(1);
    return {};
}

// The bytes and signedness (1 signed, 0 unsigned, -1 either) of a type the decompiler reads a place as; 0 bytes for another.
std::pair<int, int> sf_access_type(std::string_view t) {
    if (t == "BYTE" || t == "uint1") return {1, 0};
    if (t == "char" || t == "int1") return {1, 1};
    if (t == "int" || t == "int2" || t == "short") return {2, 1};
    if (t == "WORD" || t == "uint2" || t == "unsigned" || t == "UINT") return {2, 0};
    if (t == "xunknown2") return {2, -1};
    if (t == "LONG" || t == "int4" || t == "long") return {4, 1};
    if (t == "DWORD" || t == "uint4") return {4, 0};
    if (t == "xunknown4") return {4, -1};
    return {0, -1};
}

// Whether a field's type is signed.
bool sf_signed_field(std::string_view t) { return t == "int" || t == "short" || t == "BOOL" || t == "char" || t == "LONG" || t == "long" || t == "HFILE"; }

// The path of the field at `offset` of `size` bytes inside `s` ("rcPaint.left"), and its type; nullopt for none (a field of an array,
// or a place that is no one field).
std::optional<std::pair<std::string, std::string>> sf_leaf(const SdkStructure& s, int offset, int size,
                                                            const std::map<std::string, SdkStructure>& structures) {
    for (const SdkField& f : s.fields) {
        if (offset < f.offset || offset >= f.offset + f.size) continue;
        if (f.count != 1) return std::nullopt;
        if (const auto inner = structures.find(f.type); inner != structures.end()) {
            const auto leaf = sf_leaf(inner->second, offset - f.offset, size, structures);
            if (!leaf) return std::nullopt;
            return std::pair{f.name + "." + leaf->first, leaf->second};
        }
        if (offset != f.offset || size != f.size) return std::nullopt;
        return std::pair{f.name, f.type};
    }
    return std::nullopt;
}

// The name a structure's member of a union is given: the SDK's Hungarian for one (RECT rc, MSG msg), else the structure's in lower case.
std::string sf_structure_member(std::string_view structure) {
    static const std::map<std::string, std::string, std::less<>> kHungarian = {
        {"RECT", "rc"},       {"POINT", "pt"},   {"PAINTSTRUCT", "ps"}, {"MSG", "msg"},     {"OFSTRUCT", "of"}, {"WNDCLASS", "wc"},
        {"TEXTMETRIC", "tm"}, {"LOGFONT", "lf"}, {"BITMAP", "bm"},      {"LOGBRUSH", "lb"}, {"LOGPEN", "lp"}};
    if (const auto h = kHungarian.find(structure); h != kHungarian.end()) return h->second;
    return text::lower(structure);
}

// Whether the text after `end` stores into what ends there (`= `, `+=`, `++`).
bool sf_stored_into(std::string_view text, std::size_t end) {
    while (end < text.size() && text[end] == ' ') ++end;
    const std::string_view rest = text.substr(end, 3);
    if (rest.starts_with("++") || rest.starts_with("--")) return true;
    if (rest.starts_with("=")) return !rest.starts_with("==");
    if (rest.size() >= 2 && rest[1] == '=' && std::string_view("+-*/%&|^").find(rest[0]) != std::string_view::npos) return true;
    return rest.starts_with("<<=") || rest.starts_with(">>=");
}

}  // namespace

std::map<std::string, SdkStructure> sdk_structures(std::string_view header) {
    std::map<std::string, SdkStructure> out;
    // (without its comments)
    std::string h;
    h.reserve(header.size());
    for (std::size_t i = 0; i < header.size(); ++i) {
        if (header.substr(i, 2) == "/*") {
            const std::size_t e = header.find("*/", i + 2);
            if (e == std::string_view::npos) break;
            i = e + 1;
            h.push_back(' ');
        } else if (header.substr(i, 2) == "//") {
            const std::size_t e = header.find('\n', i);
            if (e == std::string_view::npos) break;
            i = e - 1;
        } else {
            h.push_back(header[i]);
        }
    }
    const auto defined = [&h](std::string_view name) -> std::optional<int> {
        const std::string key = "#define " + std::string(name);
        for (std::size_t at = h.find(key); at != std::string::npos; at = h.find(key, at + 1)) {
            const std::size_t e = at + key.size();
            if (e >= h.size() || (h[e] != ' ' && h[e] != '\t')) continue;
            const std::size_t line_end = h.find('\n', e);
            return text::parse_int<int>(text::trim(std::string_view(h).substr(e, line_end - e)), 10);
        }
        return std::nullopt;
    };
    static constexpr std::string_view kStart = "typedef struct tag";
    for (std::size_t at = h.find(kStart); at != std::string::npos; at = h.find(kStart, at + 1)) {
        const std::size_t open = h.find('{', at), close = open == std::string::npos ? open : h.find('}', open);
        if (close == std::string::npos || h.find('{', open + 1) < close || h.find(';', at) < open) continue;
        std::size_t n = close + 1;
        while (n < h.size() && (h[n] == ' ' || h[n] == '\t' || h[n] == '\r' || h[n] == '\n')) ++n;
        std::size_t ne = n;
        while (ne < h.size() && sf_ident_char(h[ne])) ++ne;
        if (ne == n) continue;
        SdkStructure s;
        s.name = h.substr(n, ne - n);
        bool ok = true;
        for (std::string_view stmt : text::split(std::string_view(h).substr(open + 1, close - open - 1), ';')) {
            stmt = text::trim(stmt);
            if (stmt.empty()) continue;
            if (stmt.find('(') != std::string_view::npos || stmt.find(',') != std::string_view::npos || stmt.find('#') != std::string_view::npos ||
                stmt.find(':') != std::string_view::npos) {
                ok = false;
                break;
            }
            SdkField f;
            if (stmt.back() == ']') {
                const std::size_t lb = stmt.rfind('[');
                const std::string_view count = text::trim(stmt.substr(lb + 1, stmt.size() - lb - 2));
                std::optional<int> c = text::parse_int<int>(count, 10);
                if (!c) c = defined(count);
                if (!c || *c <= 0) {
                    ok = false;
                    break;
                }
                f.count = *c;
                stmt = text::trim(stmt.substr(0, lb));
            }
            std::size_t ns = stmt.size();
            while (ns > 0 && sf_ident_char(stmt[ns - 1])) --ns;
            f.name = std::string(stmt.substr(ns));
            f.type = std::string(text::trim(stmt.substr(0, ns)));
            const int one = f.type.empty() || f.name.empty() ? 0 : sf_sdk_type_size(f.type, out);
            if (one == 0) {
                ok = false;
                break;
            }
            f.offset = s.size;
            f.size = one * f.count;
            s.size += f.size;
            s.fields.push_back(std::move(f));
        }
        if (ok && !s.fields.empty()) out.try_emplace(s.name, std::move(s));
    }
    return out;
}

std::string sdk_structure_definition(const SdkStructure& s, const std::map<std::string, SdkStructure>& structures, std::set<std::string>* used) {
    std::string body;
    for (const SdkField& f : s.fields) {
        body += sf_written_field_type(f.type, structures, used) + " " + f.name;
        if (f.count != 1) body += "[" + std::to_string(f.count) + "]";
        body += "; ";
    }
    return "typedef _Packed struct tag" + s.name + " { " + body + "} " + s.name + ";";
}

std::size_t structure_locals(std::string& text, const std::map<std::string, SdkStructure>& structures,
                             const std::map<std::string, std::vector<std::string>>& params, std::map<std::string, std::string>* typed) {
    if (structures.empty()) return 0;
    struct Use {
        std::size_t begin = 0, end = 0;   // what is replaced
        bool pass = false;
        std::string structure;            // a pass: the structure the parameter points to
        int offset = 0, size = 0, sign = -1;
        std::string access;               // a field: the type it is read as
        bool stored = false;
        bool address = false;             // its address as a number
        std::string prefix;               // `codebreaker_frame.` for a member of the frame's structure
    };
    struct Edit {
        std::size_t begin, end;
        std::string with;
    };
    std::vector<Edit> edits;
    std::size_t made = 0;
    // the declarations `<type> <name> [<n>];` of byte, word and long arrays
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t line_end = std::min(text.find('\n', at), text.size());
        std::string_view line(text.data() + at, line_end - at);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const std::size_t decl_at = at;
        at = line_end + 1;
        std::size_t lead = 0;
        while (lead < line.size() && (line[lead] == ' ' || line[lead] == '\t')) ++lead;
        const std::string_view decl = line.substr(lead);
        if (!decl.ends_with("];")) continue;
        const std::size_t lb = decl.rfind(" [");
        const std::size_t sp = lb == std::string_view::npos ? lb : decl.rfind(' ', lb - 1);
        if (sp == std::string_view::npos) continue;
        const std::string_view elem_type = decl.substr(0, sp), name = decl.substr(sp + 1, lb - sp - 1);
        const std::optional<int> count = text::parse_int<int>(decl.substr(lb + 2, decl.size() - lb - 4), 10);
        const int elem = sf_access_type(elem_type).first;
        if (!count || elem == 0 || !text::is_identifier(name)) continue;
        // every use of it
        std::vector<Use> uses;
        bool ok = true;
        const std::string_view all(text);
        for (std::size_t p = all.find(name); ok && p != std::string_view::npos; p = all.find(name, p + 1)) {
            std::size_t e = p + name.size();
            if ((p > 0 && sf_ident_char(all[p - 1])) || (e < all.size() && sf_ident_char(all[e]))) continue;
            if (p >= decl_at && p < decl_at + line.size()) continue;   // (its declaration)
            Use u;
            // (a member of the function's frame structure: `codebreaker_frame.axStack_c`)
            static constexpr std::string_view kFrame = "codebreaker_frame.";
            const bool in_frame = p >= kFrame.size() && all.substr(p - kFrame.size(), kFrame.size()) == kFrame;
            const std::size_t q = in_frame ? p - kFrame.size() : p;
            u.prefix = in_frame ? std::string(kFrame) : std::string();
            // `(*(T *)((BYTE *)name + K))` and `(*(T *)name)`
            const bool cast_bytes = q >= 9 && all.substr(q - 9, 9) == "((BYTE *)";
            const std::size_t star = cast_bytes ? q - 9 : q;
            if (star >= 3 && all.substr(star - 3, 3) == " *)") {
                const std::size_t head = all.rfind("(*(", star - 3);
                if (head != std::string_view::npos && star - 3 - head < 40) {
                    u.access = std::string(all.substr(head + 3, star - 3 - head - 3));
                    u.begin = head;
                    if (cast_bytes && all.substr(e, 3) == " + ") {
                        std::size_t k = e + 3;
                        std::size_t ke = k;
                        while (ke < all.size() && (std::isxdigit(static_cast<unsigned char>(all[ke])) || all[ke] == 'x')) ++ke;
                        const std::string_view number = all.substr(k, ke - k);
                        const std::optional<int> off = number.starts_with("0x") ? text::parse_int<int>(number.substr(2), 16)
                                                                                 : text::parse_int<int>(number, 10);
                        if (off && all.substr(ke, 2) == "))") {
                            u.offset = *off;
                            u.end = ke + 2;
                        }
                    } else if (!cast_bytes && all.substr(e, 1) == ")") {
                        u.offset = 0;
                        u.end = e + 1;
                    }
                }
            }
            const bool address_of = q > 0 && all[q - 1] == '&';
            if (u.end == 0 && !address_of && e < all.size() && all[e] == '[') {   // name[K]
                const std::size_t rb = all.find(']', e);
                const std::optional<int> index = rb == std::string_view::npos ? std::nullopt : text::parse_int<int>(all.substr(e + 1, rb - e - 1), 10);
                if (index) {
                    u.begin = q;
                    u.end = rb + 1;
                    u.offset = *index * elem;
                    u.access = std::string(elem_type);
                }
            }
            if (u.end != 0) {
                const auto [size, sign] = sf_access_type(u.access);
                if (size == 0) {
                    ok = false;
                    break;
                }
                u.size = size;
                u.sign = sign;
                u.stored = sf_stored_into(all, u.end);
                uses.push_back(std::move(u));
                continue;
            }
            // its address as a number (`(int)axStack_e`, passed in two words to a function the SDK's prototype does not call): the same
            // number as the structure's
            if (!address_of && q >= 5 && all.substr(q - 5, 5) == "(int)" && (e >= all.size() || all[e] != '[')) {
                u.address = true;
                u.begin = q;
                u.end = e;
                uses.push_back(std::move(u));
                continue;
            }
            // a pass: an argument of its own (the array, `&array`, `&array[0]`), of a call whose prototype's parameter there points to a
            // structure
            std::size_t from = q;
            if (address_of) {
                from = q - 1;
                if (all.substr(e, 3) == "[0]") e += 3;
            }
            std::size_t b = from;
            while (b > 0 && all[b - 1] == ' ') --b;
            std::size_t a = e;
            while (a < all.size() && all[a] == ' ') ++a;
            if (b == 0 || (all[b - 1] != '(' && all[b - 1] != ',') || a >= all.size() || (all[a] != ',' && all[a] != ')')) {
                ok = false;
                break;
            }
            int depth = 0, index = 0;
            std::size_t k = from;
            for (; k > 0; --k) {
                const char c = all[k - 1];
                if (c == ')') ++depth;
                else if (c == '(') {
                    if (depth == 0) break;
                    --depth;
                } else if (c == ',' && depth == 0) {
                    ++index;
                }
            }
            std::size_t ce = k == 0 ? 0 : k - 1;
            while (ce > 0 && all[ce - 1] == ' ') --ce;
            std::size_t cs = ce;
            while (cs > 0 && sf_ident_char(all[cs - 1])) --cs;
            const auto sig = params.find(std::string(all.substr(cs, ce - cs)));
            if (k == 0 || sig == params.end() || index >= static_cast<int>(sig->second.size())) {
                ok = false;
                break;
            }
            u.pass = true;
            u.structure = sf_pointed_structure(sig->second[static_cast<std::size_t>(index)], structures);
            u.begin = from;
            u.end = e;
            if (u.structure.empty()) {
                ok = false;
                break;
            }
            uses.push_back(std::move(u));
        }
        if (!ok || uses.empty()) continue;
        std::string chosen;
        for (const Use& u : uses)
            if (u.pass) {
                if (!chosen.empty() && chosen != u.structure) ok = false;
                chosen = u.structure;
            }
        const auto s = chosen.empty() ? structures.end() : structures.find(chosen);
        // (the decompiler's array reaches to the next local: bytes past the structure that nothing reads are the frame's still -- the
        // structure is then one member of a union as long as the array, `axStack_16.msg`; a local of its own would be dropped unused)
        const int spare = s == structures.end() ? -1 : *count * elem - s->second.size;
        if (!ok || spare < 0 || spare > 8) continue;
        const std::string member = std::string(name) + (spare > 0 ? "." + sf_structure_member(chosen) : std::string());
        std::vector<Edit> mine;
        for (const Use& u : uses) {
            if (u.pass || u.address) {
                mine.push_back({u.begin, u.end, "&" + u.prefix + member});
                continue;
            }
            const auto leaf = sf_leaf(s->second, u.offset, u.size, structures);
            if (!leaf) {
                ok = false;
                break;
            }
            const std::string field = u.prefix + member + "." + leaf->first;
            const bool other_sign = u.sign >= 0 && (u.sign == 1) != sf_signed_field(leaf->second);
            if (other_sign && u.stored) {
                ok = false;   // (a store through the other signedness: the cast cannot be stored into)
                break;
            }
            mine.push_back({u.begin, u.end, other_sign ? "(" + u.access + ")" + field : field});
        }
        if (!ok) continue;
        mine.push_back({decl_at + lead, decl_at + line.size(),
                        spare > 0 ? std::format("union {{ {} {}; BYTE frame[{}]; }} {};", chosen, sf_structure_member(chosen), *count * elem, name)
                                  : chosen + " " + std::string(name) + ";"});
        edits.insert(edits.end(), mine.begin(), mine.end());
        if (typed != nullptr) (*typed)[std::string(name)] = chosen;
        ++made;
    }
    std::ranges::sort(edits, [](const Edit& x, const Edit& y) { return x.begin > y.begin; });
    for (const Edit& e : edits) text.replace(e.begin, e.end - e.begin, e.with);
    return made;
}

std::string sdk_type_definitions(const std::set<std::string>& types, const std::vector<std::string>& structures) {
    if (types.empty() && structures.empty()) return {};
    std::string s = "#ifndef _INC_WINDOWS\n/* the SDK's types the functions and the imports are declared with (windows.h's own, where it is included; a\n"
                    "   pointer to a structure the SDK declares is a far pointer to nothing here) */\n";
    for (const std::string& t : types) {
        std::string def;
        if (t == "BOOL" || t == "HFILE") def = "int";
        else if (t == "LPARAM") def = "LONG";
        else if (t == "COLORREF") def = "DWORD";
        else if (t == "LPSTR") def = "char __far *";
        else if (t == "FARPROC" || t.starts_with("LP") || t.ends_with("PROC")) def = "void __far *";
        else def = "WORD";
        s += "typedef " + def + " " + t + ";\n";
    }
    for (const std::string& d : structures) s += d + "\n";
    return s + "#endif\n";
}

// The identifiers a text uses, but a structure's members (after `.` or `->`, or between a struct's braces): those are a name space of
// their own, and a local may have a member's name (lpMem->hf beside a local hf).
void identifiers_of(std::string_view text, std::set<std::string>& out) {
    std::size_t i = 0;
    while (i < text.size()) {
        if (!sf_ident_start(text[i]) || (i > 0 && sf_ident_char(text[i - 1]))) {
            ++i;
            continue;
        }
        std::size_t e = i + 1;
        while (e < text.size() && sf_ident_char(text[e])) ++e;
        const std::string_view word = text.substr(i, e - i);
        std::size_t b = i;
        while (b > 0 && (text[b - 1] == ' ' || text[b - 1] == '	')) --b;
        const bool member = (b > 0 && text[b - 1] == '.') || (b > 1 && text[b - 1] == '>' && text[b - 2] == '-');
        if (!member) out.emplace(word);
        if (word == "struct") {   // struct [name] { members }: the name, not its members
            std::size_t k = e;
            while (k < text.size() && std::isspace(static_cast<unsigned char>(text[k]))) ++k;
            if (k < text.size() && sf_ident_start(text[k])) {
                std::size_t ke = k + 1;
                while (ke < text.size() && sf_ident_char(text[ke])) ++ke;
                out.emplace(text.substr(k, ke - k));
                k = ke;
                while (k < text.size() && std::isspace(static_cast<unsigned char>(text[k]))) ++k;
            }
            if (k < text.size() && text[k] == '{') {
                int depth = 0;
                for (; k < text.size(); ++k) {
                    if (text[k] == '{') ++depth;
                    else if (text[k] == '}' && --depth == 0) break;
                }
                e = k < text.size() ? k + 1 : k;
            }
        }
        i = e;
    }
}

std::map<std::string, std::string> free_renames(const std::map<std::string, std::string>& wanted, const std::set<std::string>& taken) {
    std::set<std::string> used;   // lower case: every identifier there is, and every name given
    for (const std::string& t : taken) used.insert(text::lower(t));
    std::map<std::string, std::string> out;
    for (const auto& [from, to] : wanted) {
        if (from == to || !text::is_identifier(to) || !text::is_identifier(from) || to.starts_with("sub_")) continue;
        const std::string low = text::lower(to);
        // (the decorated form too: a name `_x` would be read as the symbol of `x`)
        if (used.contains(low) || used.contains("_" + low) || sf_reserved().contains(low) || to.starts_with("codebreaker_")) continue;
        out[from] = to;
        used.insert(low);
    }
    return out;
}

// ---- parameters ------------------------------------------------------------------------------------------------------------------

std::optional<int> sdk_words(std::string_view type) { return decompile::calls16::sdk_words(type); }

std::map<std::string, std::string> sdk_parameter_names(std::string_view c_text, std::string_view function,
                                                       const std::vector<std::pair<std::string, std::string>>& declared) {
    std::map<std::string, std::string> out;
    // the heading: `<...> __stdcall16far <...> NAME(a1,a3,...)` and its old-style declarations, one a line, before the body
    const std::size_t brace = c_text.find('{');
    if (brace == std::string_view::npos) return out;
    const std::string_view head = c_text.substr(0, brace);
    const std::string call = std::string(function) + "(";
    const std::size_t at = head.find(call);
    if (at == std::string_view::npos || head.substr(0, at).find("__stdcall16far") == std::string_view::npos) return out;
    const std::size_t close = head.find(')', at);
    if (close == std::string_view::npos) return out;
    struct Slot {
        std::string name;
        int word = 0, words = 0;
    };
    std::vector<Slot> slots;
    for (std::string_view p : text::split(head.substr(at + call.size(), close - at - call.size()), ',')) {
        p = text::trim(p);
        if (p.size() < 2 || p[0] != 'a') return {};
        const auto n = text::parse_int<int>(p.substr(1), 10);
        if (!n || *n < 1) return {};
        slots.push_back({std::string(p), *n, 0});
    }
    if (slots.empty()) return out;
    // each one's size, from its declaration line
    for (std::string_view line : text::lines(head.substr(close + 1))) {
        line = text::trim(line);
        if (!line.ends_with(';')) continue;
        line.remove_suffix(1);
        const std::size_t sp = line.find_last_of(" *");
        if (sp == std::string_view::npos) continue;
        const std::string_view name = line.substr(sp + 1), type = line.substr(0, sp + 1);
        for (Slot& sl : slots) {
            if (sl.name != name) continue;
            // (its size: a pointer far or near; else the type's own, in the period's spelling the build writes -- DWORD, LONG are two
            // words; WORD, int, BYTE, char one -- or the decompiler's, int4 two, int2 / uint1 one)
            const std::string_view t = text::trim(type);
            if (t.find('*') != std::string_view::npos) sl.words = t.find("__far") != std::string_view::npos ? 2 : 1;
            else if (t == "DWORD" || t == "LONG" || t == "long" || t == "unsigned long" || t.find('4') != std::string_view::npos) sl.words = 2;
            else if (t == "WORD" || t == "int" || t == "BYTE" || t == "char" || t == "unsigned" || t == "short" ||
                     t.find('2') != std::string_view::npos || t.find('1') != std::string_view::npos)
                sl.words = 1;
        }
    }
    int next = 1;
    for (const Slot& sl : slots) {
        if (sl.words == 0 || sl.word != next) return {};   // (a gap, or a size not read: the words cannot be told)
        next += sl.words;
    }
    // the header's parameters, last first, word by word
    std::vector<std::pair<int, int>> places;   // (first word, words) of each declared parameter, in the header's order
    int words = 0;
    for (auto it = declared.rbegin(); it != declared.rend(); ++it) {
        const std::optional<int> w = sdk_words(it->first);
        if (!w || it->second.empty() || !text::is_identifier(it->second)) return {};
        places.emplace_back(words + 1, *w);
        words += *w;
    }
    if (words != next - 1) return {};
    for (std::size_t k = 0; k < places.size(); ++k) {
        const auto& [first, size] = places[k];
        const auto& [type, name] = declared[declared.size() - 1 - k];
        std::vector<const Slot*> inside;
        for (const Slot& sl : slots)
            if (sl.word >= first && sl.word < first + size) inside.push_back(&sl);
        if (inside.size() == 1 && inside[0]->words == size) {
            out[inside[0]->name] = name;
        } else if (inside.size() == 2 && size == 2) {
            const bool pointer = type.find('*') != std::string::npos || (type.starts_with("LP") || type.starts_with("HP"));
            out[inside[0]->name] = name + (pointer ? "_off" : "_lo");
            out[inside[1]->name] = name + (pointer ? "_seg" : "_hi");
        }
    }
    return out;
}

// ---- the recipe ------------------------------------------------------------------------------------------------------------------

std::string makefile(std::string_view module, const std::vector<Rule>& rules, std::string_view libpath, bool own_front) {
    std::string out = std::vformat(own_front ? sf_kOwnMakefileHead : sf_kMakefileHead, std::make_format_args(module));
    out += "objects =";
    for (const Rule& r : rules) out += (own_front ? " \\\n    " : " &\n    ") + r.object;
    out += "\n\nm.dll: $(objects) m.lnk\n";
    // (CodeBreaker's linker, x86link: wlink's directives and those it added for the modules it rebuilds -- a Windows 1 module's
    // `option realmode`, `export ... internal`, `option entryoffsets`, `option resalignment` -- that OpenWatcom's own wlink does not know)
    out += own_front ? std::string("    codebreaker link @m.lnk\n") : std::format("    codebreaker link libpath $(%WATCOM)\\{} @m.lnk\n", libpath);
    for (const Rule& r : rules) {
        out += "\n" + r.object + ":";
        for (const std::string& n : r.needs) out += " " + n;
        out += "\n    " + r.command + "\n";
    }
    return out;
}

// ---- writing --------------------------------------------------------------------------------------------------------------------

SourceForm write(const Input& in) {
    SourceForm form;
    form.folder = in.build_folder / "source";
    form.own_front = in.own_front;
    fs::remove_tree(form.folder);
    fs::make_dirs(form.folder);

    // every object the link uses, and how it was made
    struct Piece {
        std::string stem;                     // as the build has it: s03/f0000, asm/frame03_01, data
        std::optional<functions::MadeObject> made;
    };
    std::vector<Piece> pieces;
    for (const std::string& line : in.link_lines) {
        if (const std::optional<std::string> stem = sf_linked_object(line)) {
            Piece p{*stem, in.made(in.build_folder / (*stem + ".obj"))};
            if (!p.made) form.missing.push_back(*stem);
            pieces.push_back(std::move(p));
        }
    }

    // the names: free ones only, decided over every text the form holds
    std::set<std::string> taken;
    for (const Piece& p : pieces)
        if (p.made) identifiers_of(p.made->text, taken);
    for (const std::string& line : in.link_lines) identifiers_of(line, taken);
    const stdfs::path header = in.build_folder / "m.h";
    const std::string header_text = stdfs::is_regular_file(header) ? fs::read_text(header) : std::string();
    identifiers_of(header_text, taken);
    form.renamed = free_renames(in.names, taken);

    // a piece holding one function is named after it (s03/f0000 -> s03/GetFileResourceSize); no two in one folder alike, without case
    std::map<std::string, std::string> stems;   // build stem -> written stem
    {
        std::set<std::string> in_use;
        for (const Piece& p : pieces) in_use.insert(text::lower(p.stem));
        for (const Piece& p : pieces) {
            std::string written = p.stem;
            const auto fn = in.stem_function.find(p.stem);
            const std::size_t slash = p.stem.rfind('/');
            if (fn != in.stem_function.end() && slash != std::string::npos && p.made && p.made->source.ends_with(".c")) {
                const auto renamed = form.renamed.find(fn->second);
                const std::string name = renamed != form.renamed.end() ? renamed->second : fn->second;
                const std::string candidate = p.stem.substr(0, slash + 1) + name;
                if (text::is_identifier(name) && !in_use.contains(text::lower(candidate))) {
                    in_use.insert(text::lower(candidate));
                    written = candidate;
                }
            }
            stems[p.stem] = written;
        }
    }

    std::vector<Rule> rules;
    std::map<std::string, std::map<std::string, std::string>> prototype_types;   // {function as written: {parameter: SDK type}}
    std::map<std::string, std::vector<std::string>> import_params;                // {import as written: its prototype's parameter types}
    for (const auto& [symbol, sdk] : in.import_sdk) {
        const auto renamed = form.renamed.find(symbol);
        import_params[renamed != form.renamed.end() ? renamed->second : symbol] = sdk.second;
    }
    std::set<std::string> structures_used;                                         // the SDK's structures locals are declared as
    for (const Piece& p : pieces) {
        if (!p.made) continue;
        const std::string& written = stems.at(p.stem);
        const bool c = p.made->source.ends_with(".c");
        const std::string source = written + (c ? ".c" : ".asm");
        std::string body = rename_identifiers(p.made->text, form.renamed);
        // its variables declared with the SDK's types (decompile/locals16::types: first, while they have the decompiler's names)
        if (const auto fn = in.stem_function.find(p.stem); c && fn != in.stem_function.end())
            if (const auto planned = in.local_types.find(fn->second); planned != in.local_types.end()) {
                std::map<std::string, std::string> retyped;
                form.typed_variables += retype_declarations(body, planned->second, &form.sdk_types, &retyped);
                if (!retyped.empty()) {
                    const auto renamed = form.renamed.find(fn->second);
                    prototype_types[renamed != form.renamed.end() ? renamed->second : fn->second] = std::move(retyped);
                }
            }
        // its byte arrays declared as the SDK's structures they are (by the calls they are passed to, as written)
        if (c && !in.sdk_structures.empty()) {
            std::map<std::string, std::string> structured;
            form.structured_locals += structure_locals(body, in.sdk_structures, import_params, &structured);
            for (const auto& [variable, structure] : structured) structures_used.insert(structure);
            // ... named as the SDK names one (RECT rc, POINT pt; rc2 for a second), where free; a union's member has the name already
            std::map<std::string, std::string> wanted;
            std::map<std::string, int> seen;
            for (const auto& [variable, structure] : structured) {
                if (body.find("]; } " + variable + ";") != std::string::npos) continue;
                const std::string h = sf_structure_member(structure);
                const int n = ++seen[h];
                wanted[variable] = n == 1 ? h : h + std::to_string(n);
            }
            std::set<std::string> here = taken;
            identifiers_of(body, here);
            body = rename_identifiers(body, free_renames(wanted, here));
        }
        // an export's parameters by the SDK's names (in its text alone: they are its own; first, as they are read as the decompiler's a<N>)
        if (const auto fn = in.stem_function.find(p.stem); c && fn != in.stem_function.end()) {
            if (const auto declared = in.parameters.find(fn->second); declared != in.parameters.end()) {
                const auto renamed = form.renamed.find(fn->second);
                const std::string name = renamed != form.renamed.end() ? renamed->second : fn->second;
                std::set<std::string> here = taken;
                identifiers_of(body, here);
                const std::map<std::string, std::string> params = free_renames(sdk_parameter_names(body, name, declared->second), here);
                body = rename_identifiers(body, params);
                form.named_parameters += params.size();
                if (!params.empty()) form.parameters_named[fn->second] = params;
            }
        }
        // its locals and the parameters the SDK's header does not name, by what they hold or are passed as (in its text alone)
        if (const auto fn = in.stem_function.find(p.stem); c && fn != in.stem_function.end()) {
            if (const auto planned = in.locals.find(fn->second); planned != in.locals.end()) {
                std::set<std::string> here = taken;
                identifiers_of(body, here);
                const std::map<std::string, std::string> locals = free_renames(planned->second, here);
                body = rename_identifiers(body, locals);
                form.named_locals += locals.size();
            }
        }
        fs::write_text(form.folder / source, body);
        (c ? form.c_files : form.asm_files) += 1;
        Rule r;
        r.object = sf_backslashed(written + ".obj");
        r.needs.push_back(sf_backslashed(source));
        if (c) r.needs.push_back("m.h");
        // (a C piece was compiled in its own folder, beside a copy of m.h; here there is one m.h, found through -i)
        functions::MadeObject how = *p.made;
        if (c && written.find('/') != std::string::npos) how.flags.push_back("-i=.");
        // (the frame helper a function's C is framed by is a symbol the sources rename: -zfh=_sub_1_885C is -zfh=_TEXT_NEARFRAME)
        for (std::string& f : how.flags)
            if (f.starts_with("-zfh=")) f = rename_identifiers(f, form.renamed);
        r.command = sf_command_of(how, r.object, sf_backslashed(source));
        rules.push_back(std::move(r));
    }
    {   // (the SDK's types the variables are declared with: after the header's own WORD, which they are)
        std::string declared = header_text;
        std::set<std::string> symbols, read;
        for (const auto& [symbol, how] : in.import_sdk) symbols.insert(symbol);
        for (const Piece& p : pieces)
            if (p.made && p.made->source.ends_with(".c")) valued_calls(p.made->text, symbols, read);
        form.sdk_imports = sdk_import_declarations(declared, in.import_sdk, &form.sdk_types, &read);
        std::string h = rename_identifiers(declared, form.renamed);
        for (const auto& [function, types] : prototype_types) retype_prototype(h, function, types);
        // (the structures, each after those it holds)
        std::vector<std::string> definitions;
        std::set<std::string> defined;
        const std::function<void(const std::string&)> define = [&](const std::string& name) {
            const auto s = in.sdk_structures.find(name);
            if (s == in.sdk_structures.end() || !defined.insert(name).second) return;
            for (const SdkField& f : s->second.fields) define(f.type);
            definitions.push_back(sdk_structure_definition(s->second, in.sdk_structures, &form.sdk_types));
        };
        for (const std::string& name : structures_used) define(name);
        if (const std::string defs = sdk_type_definitions(form.sdk_types, definitions); !defs.empty()) {
            const std::size_t first_endif = h.find("#endif");
            const std::size_t line_end = first_endif == std::string::npos ? std::string::npos : h.find('\n', first_endif);
            if (line_end != std::string::npos) h.insert(line_end + 1, defs);
            else h = "typedef unsigned short WORD;\n" + defs + h;
        }
        fs::write_text(form.folder / "m.h", h);
    }

    // the resources: the script and the files it reads, compiled as the build compiled them
    if (in.rc && in.res) {
        const std::string rc = fs::to_text(in.rc->filename()), res = fs::to_text(in.res->filename());
        stdfs::copy_file(*in.rc, form.folder / rc, stdfs::copy_options::overwrite_existing);
        Rule r{res, {rc}, in.own_front ? std::format("codebreaker resources --compile {} --out {}", rc, res) : std::format("wrc -q -r -bt=windows -fo={} {}", res, rc)};
        for (const stdfs::path& f : in.resource_files) {
            fs::make_dirs((form.folder / f).parent_path());
            stdfs::copy_file(in.build_folder / f, form.folder / f, stdfs::copy_options::overwrite_existing);
            r.needs.push_back(sf_backslashed(fs::to_text(f)));
        }
        rules.push_back(std::move(r));
    }
    for (const stdfs::path& f : in.carried) stdfs::copy_file(in.build_folder / f, form.folder / f, stdfs::copy_options::overwrite_existing);
    for (const stdfs::path& f : in.documents)
        if (stdfs::is_regular_file(in.build_folder / f)) fs::write_text(form.folder / f, rename_identifiers(fs::read_text(in.build_folder / f), form.renamed));

    // the link: as the build's, its objects by their written names, the library folder given by the makefile; an import declared __pascal
    // (decompile/calls16) by the symbol Watcom gives its written name (GLOBALALLOC), the assembly's `_name` by its own
    std::map<std::string, std::string> link_names = form.renamed;
    for (const std::string& symbol : in.pascal_imports) {
        const auto renamed = form.renamed.find(symbol);
        const std::string written = renamed != form.renamed.end() ? renamed->second : symbol;
        link_names[symbol] = decompile::calls16::pascal_symbol(written);
        link_names["_" + symbol] = "_" + written;
    }
    std::vector<std::string> lnk;
    for (const std::string& line : in.link_lines) {
        if (text::trim(line).starts_with("libpath ")) continue;
        if (const std::optional<std::string> stem = sf_linked_object(line)) {
            const auto it = stems.find(*stem);
            lnk.push_back("file " + (it != stems.end() ? it->second : *stem) + ".obj");
            continue;
        }
        lnk.push_back(rename_identifiers(line, link_names));
    }
    fs::write_text(form.folder / "m.lnk", text::join(lnk, "\n") + "\n");
    fs::write_text(form.folder / "makefile", makefile(in.module, rules, in.libpath, in.own_front));
    return form;
}

// ---- the record ------------------------------------------------------------------------------------------------------------------

std::string recovery(const RecoveryInput& in, const SourceForm& form) {
    const auto written = [&](const std::string& n) {
        const auto it = form.renamed.find(n);
        return it != form.renamed.end() ? it->second : n;
    };
    std::size_t c = 0;
    for (const RecoveryInput::Unit& u : in.units) c += u.c ? 1 : 0;
    std::string out = std::format("# {0}: recovery record\n\n"
                                  "Generated by `codebreaker build {0} --check-source`. The source in this folder was recovered from the shipped {0} "
                                  "({1} bytes, SHA-256 {2}); no Microsoft source text for it is known. What the binary itself says (its code and "
                                  "data, its exported names, its imports by number) is evidence; every other name here is CodeBreaker's, with where "
                                  "it came from below.\n\n",
                                  in.module, in.size, in.sha256);
    out += "## How it is made\n\n" +
           std::string(in.own_front ? "`codebreaker nmake` in this folder" : "`wmake` in this folder (OpenWatcom: `WATCOM` set, its `binnt64` or `binnt` on `PATH`)") +
           " compiles each C piece with " +
           std::string(in.own_front ? "`codebreaker compile --own-front` (CodeBreaker's own compiler)" : "`wcc`") +
           ", assembles each assembly piece with " + (in.own_front ? "`codebreaker assemble`" : "`wasm`") + ", compiles the resources with " +
           (in.own_front ? "`codebreaker resources --compile`" : "`wrc`") + " and links `m.dll` with `codebreaker link` (CodeBreaker's linker, the one the build used), with the "
           "options the build used (`makefile`, `m.lnk`). `--check-source` makes this folder alone that way and checks that it links "
           "the build's image byte for byte; a folder goes into the tree only when it does.\n\n";
    out += std::format("## What is C, what is assembly\n\n{} functions: {} rebuilt from C (one file each, `s<segment>/<name>.c`), {} kept "
                       "as their instructions in assembly (`asm/`, each piece's first lines say which functions it holds and why). `data.c` "
                       "is the module's data segment, `m.h` the declarations every C piece shares.\n\n",
                       in.units.size(), c, in.units.size() - c);
    out += "| function | place | form | why |\n|---|---|---|---|\n";
    for (const RecoveryInput::Unit& u : in.units) {
        std::string why = u.reason;
        why = text::replace_all(text::replace_all(why, "|", "/"), "\n", " ");
        if (why.size() > 160) why = why.substr(0, 157) + "...";
        out += std::format("| {} | {}:{:04X} | {} | {} |\n", written(u.name), u.seg, u.off, u.c ? "C" : "assembly", why);
    }
    out += "\n## Where the names come from\n\n"
           "* Exported functions: the module's own export table. A function with no name in any table is `sub_<segment>_<offset>`, "
           "a placeholder, not a name.\n";
    std::vector<std::string> imports, functions;
    for (const auto& [from, to] : form.renamed) {
        if (const auto i = in.import_of.find(from); i != in.import_of.end()) {
            const auto src = in.sources.find(i->second);
            imports.push_back(std::format("| {} | {} | {} |", i->second, to, src != in.sources.end() ? src->second : std::string()));
        } else {
            std::string where;
            for (const RecoveryInput::Unit& u : in.units)
                if (u.name == from) {
                    const auto src = in.sources.find(std::format("{}:{:04x}", u.seg, u.off));
                    if (src != in.sources.end()) where = src->second;
                }
            functions.push_back(std::format("| {} | {} | {} |", from, to, where));
        }
    }
    out += std::format("* Imports by number: {} called by the name the exporting module gives the number, spelled as the SDK headers spell it "
                       "(the link still imports the number).\n",
                       imports.size());
    out += std::format("* Internal functions: {} named from the symbol store (`codebreaker names`).\n", functions.size());
    out += std::format("* Parameters: {} of exported functions named from the 16-bit SDK header that declares the function, where the "
                       "words the function takes line up with the header's (Pascal order); a far pointer the decompiler split in two "
                       "is `<name>_off` and `<name>_seg`, a split long `<name>_lo` and `<name>_hi`. Their types are still the decompiler's.\n",
                       form.named_parameters);
    if (!imports.empty()) {
        out += "\n### Imports\n\n| import | name | from |\n|---|---|---|\n";
        for (const std::string& l : imports) out += l + "\n";
    }
    if (!functions.empty()) {
        out += "\n### Functions\n\n| placeholder | name | from |\n|---|---|---|\n";
        for (const std::string& l : functions) out += l + "\n";
    }
    if (!form.parameters_named.empty()) {
        out += "\n### Parameters\n\n| function | header | parameters |\n|---|---|---|\n";
        for (const auto& [fn, params] : form.parameters_named) {
            std::vector<std::string> parts;
            for (const auto& [from, to] : params) parts.push_back(from + " = " + to);
            const auto h = in.headers.find(fn);
            out += std::format("| {} | {} | {} |\n", written(fn), h != in.headers.end() ? h->second : std::string(), text::join(parts, ", "));
        }
    }
    return out;
}

// ---- the proof ------------------------------------------------------------------------------------------------------------------

namespace {

void sf_remove(const stdfs::path& p) {
    std::error_code ec;
    stdfs::remove(p, ec);
}

// The imports m.h declares `void` (the SDK's result, where no caller reads it): their names.
std::vector<std::string> sf_void_imports(std::string_view header) {
    std::vector<std::string> out;
    for (const std::string_view raw : text::split(header, '\n')) {
        const std::string_view line = text::trim(raw);
        static constexpr std::string_view kVoid = "extern void __far ";
        if (!line.starts_with(kVoid)) continue;
        const std::size_t open = line.find('(');
        if (open == std::string_view::npos) continue;
        const std::string_view head = text::trim(line.substr(0, open));
        const std::size_t space = head.find_last_of(' ');
        if (space != std::string_view::npos) out.emplace_back(head.substr(space + 1));
    }
    return out;
}

// The header with one import's declaration `extern void __far ...` made the build's `extern DWORD __far ...`.
std::string sf_declared_as_built(std::string header, std::string_view import) {
    const std::string from = "extern void __far ", to = "extern DWORD __far ";
    for (std::size_t at = header.find(from); at != std::string::npos; at = header.find(from, at + 1)) {
        const std::size_t end = header.find('\n', at);
        const std::string_view line = std::string_view(header).substr(at, end == std::string::npos ? std::string::npos : end - at);
        const std::size_t open = line.find('(');
        if (open == std::string_view::npos) continue;
        const std::string_view head = text::trim(line.substr(0, open));
        if (head.ends_with(" " + std::string(import))) {
            header.replace(at, from.size(), to);
            const std::size_t eol = header.find('\n', at);
            header.insert(eol == std::string::npos ? header.size() : eol,
                          "   /* (as the build declares it: declared void, the compiler makes other code of a caller) */");
            break;
        }
    }
    return header;
}

}  // namespace

std::string check(const SourceForm& form, const toolchain::watcom::OpenWatcom& ow, const stdfs::path& scratch, const stdfs::path& image) {
    fs::remove_tree(scratch);
    fs::copy_tree(form.folder, scratch);
    const std::string maker = form.own_front ? "nmake" : "wmake";
    const stdfs::path own = fs::executable_path(), wmake = form.own_front ? stdfs::path() : ow.tool("wmake");
    if (!form.own_front && wmake.empty()) return "OpenWatcom's wmake is not set up";
    std::map<std::string, std::string> env;
    if (!form.own_front) env = ow.environment(toolchain::watcom::Target::Win16);
    // (its tools by their names, as a person's PATH finds them)
    // (and this program, whose `link` is the linker: codebreaker.exe is beside the running one)
    env["PATH"] = (form.own_front ? "" : fs::to_text(wmake.parent_path()) + ";") + fs::to_text(own.parent_path()) + ";" + env::get("PATH").value_or("");
    const auto run = [&](std::vector<std::string> argv) {
        process::ProcessSpec spec;
        spec.argv = std::move(argv);
        spec.cwd = scratch;
        spec.env = env;
        spec.timeout = std::chrono::minutes(60);
        return process::run(spec);
    };
    const stdfs::path made = scratch / "m.dll";
    const Bytes wanted = fs::read_file(image);
    const auto make = [&]() -> std::string {
        sf_remove(made);
        const process::ProcessResult r = form.own_front ? run({fs::to_text(own), "nmake", "/nologo"}) : run({fs::to_text(wmake), "-h"});
        if (!r.ok() || !stdfs::is_regular_file(made)) {
            const std::string said = text::from_latin1(r.out) + text::from_latin1(r.err);
            return std::format("{} failed (exit {}): {}", maker, r.exit_code, said.size() > 600 ? said.substr(said.size() - 600) : said);
        }
        if (fs::read_file(made) != wanted)
            return std::format("the image {} links differs from the build's ({} bytes against {})", maker, fs::file_size(made), fs::file_size(image));
        return "";
    };
    std::string why = make();
    // An import the SDK declares void (no caller reads its result) can make the compiler choose other registers in a caller than the
    // build's two-word result did (CONTROL's COLORDLG with EndPaint: the result 1 kept in AX, not SI -- two bytes shorter). Each caller of
    // each is compiled both ways; one that changes any keeps the build's declaration, and the form is made again.
    if (why.starts_with("the image " + maker + " links differs") && stdfs::is_regular_file(scratch / "makefile")) {
        const std::string header = fs::read_text(scratch / "m.h");
        // (each C piece's compile command, from the makefile: `obj: source.c m.h` and the command under it)
        std::vector<std::pair<std::string, std::vector<std::string>>> compiles;   // (source, argv)
        {
            const std::string makefile = fs::read_text(scratch / "makefile");
            const std::vector<std::string_view> lines = text::split(makefile, '\n');
            for (std::size_t k = 0; k + 1 < lines.size(); ++k) {
                const std::string_view rule = text::trim(lines[k]);
                const std::size_t colon = rule.find(": ");
                if (colon == std::string_view::npos || !rule.ends_with(" m.h")) continue;
                const std::string_view source = text::trim(rule.substr(colon + 2, rule.size() - colon - 2 - 4));
                if (!source.ends_with(".c")) continue;
                std::vector<std::string> argv;
                for (const std::string_view w : text::split(text::trim(lines[k + 1]), ' '))
                    if (!w.empty()) argv.emplace_back(w);
                if (argv.size() < 2 || argv[0] != "codebreaker") continue;
                argv[0] = fs::to_text(fs::executable_path());
                compiles.emplace_back(std::string(source), std::move(argv));
            }
        }
        const auto object_with = [&](const std::string& h, const std::pair<std::string, std::vector<std::string>>& c) {
            fs::write_text(scratch / "m.h", h);
            std::vector<std::string> argv = c.second;
            for (std::string& a : argv)
                if (a.starts_with("-fo=")) a = "-fo=probe.obj";
            sf_remove(scratch / "probe.obj");
            return run(argv).ok() ? fs::read_file(scratch / "probe.obj") : Bytes{};
        };
        std::string fixed = header;
        std::size_t kept = 0;
        for (const std::string& import : sf_void_imports(header)) {
            const std::string as_built = sf_declared_as_built(header, import);
            for (const auto& c : compiles) {
                const std::string source = fs::read_text(scratch / c.first);
                if (source.find(import + "(") == std::string::npos) continue;
                if (object_with(header, c) != object_with(as_built, c)) {
                    fixed = sf_declared_as_built(fixed, import);
                    ++kept;
                    break;
                }
            }
        }
        sf_remove(scratch / "probe.obj");
        fs::write_text(scratch / "m.h", fixed);
        if (kept > 0) {
            why = make();
            if (why.empty()) fs::write_text(form.folder / "m.h", fixed);
        }
    }
    if (why.empty()) fs::remove_tree(scratch);   // (a failure's copy is kept to look at)
    return why;
}

}  // namespace cb::build::source_form
