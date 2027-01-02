// source/x86_dialect.cpp -- the one MASM printer of the whole-file x86 writers; see x86_dialect.hpp.

#include "source/x86_dialect.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "toolchain/x86asm/x86asm.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "core/ascii.hpp"
#include "source/flat_rounds.hpp"
#include "source/vxd/masm.hpp"
#include "source/x86_flat.hpp"

namespace cb::source::x86_dialect {
namespace {

namespace xf = x86_flat;

constexpr std::size_t kNone = static_cast<std::size_t>(-1);

bool ident_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '?' || c == '@' || c == '$' || c == '~' || c == '#'; }
bool ident_char(char c) { return ident_start(c) || std::isdigit(static_cast<unsigned char>(c)); }
using cb::text::is_digit;
using cb::text::is_hex_digit;

// ---- words ------------------------------------------------------------------------------------------------------------------

// A name MASM takes as one: letters, digits and `_ @ $ ?`, not starting with a digit, not one of its own words.
std::string masm_name(std::string_view name) {
    static const std::unordered_set<std::string> reserved = {
        "end", "ends", "proc", "endp", "segment", "name", "type", "size", "length", "lengthof", "sizeof", "mask", "width", "offset", "ptr", "addr",
        "flat", "short", "near", "far", "dup", "mod", "shl", "shr", "and", "or", "xor", "not", "eq", "ne", "lt", "le", "gt", "ge", "if", "else",
        "endif", "macro", "endm", "struct", "union", "record", "label", "byte", "word", "dword", "qword", "tbyte", "fword", "include", "option",
        "public", "extern", "comm", "org", "even", "align", "equ", "text", "page", "title", "high", "low", "this", "seg", "at", "use16", "use32",
        "common", "stack", "memory", "assume", "group", "rept", "irp", "irpc", "local", "exitm", "purge", "repeat", "while", "for", "forc",
        "ifdef", "ifndef", "ife", "ifb", "ifnb", "ifidn", "ifdif", "elseif", "db", "dw", "dd", "dq", "dt", "df", "real4", "real8", "sbyte",
        "sword", "sdword", "oword", "mmword", "xmmword", "ymmword", "proto", "invoke", "uses", "frame", "c", "pascal", "stdcall", "syscall"};
    std::string out;
    for (const char c : name) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '@' || c == '$' || c == '?') ? c : '_';
    if (out.empty() || is_digit(out.front())) out.insert(out.begin(), '_');
    if (reserved.contains(text::lower(out))) out.insert(out.begin(), '_');
    return out;
}

bool is_segment_register(std::string_view w) {
    const std::string l = text::lower(w);
    return l == "cs" || l == "ds" || l == "es" || l == "fs" || l == "gs" || l == "ss";
}

// A register's name (in the widest sense: control, debug, MMX, SSE, x87).
bool register_like(std::string_view word) {
    static const std::unordered_set<std::string> names = {
        "al", "cl", "dl", "bl", "ah", "ch", "dh", "bh", "ax", "cx", "dx", "bx", "sp", "bp", "si", "di", "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi",
        "rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "spl", "bpl", "sil", "dil", "ip", "eip", "rip", "cs", "ds", "es", "fs", "gs", "ss", "st",
        "cr0", "cr2", "cr3", "cr4", "cr8", "dr0", "dr1", "dr2", "dr3", "dr6", "dr7", "tr3", "tr4", "tr5", "tr6", "tr7", "gdtr", "idtr", "ldtr", "tr"};
    const std::string l = text::lower(word);
    if (names.contains(l)) return true;
    if (l.size() >= 2 && l.size() <= 4 && l[0] == 'r' && is_digit(l[1])) {   // r8 .. r15, with b, w, d
        std::size_t k = 1;
        while (k < l.size() && is_digit(l[k])) ++k;
        return k == l.size() || (k + 1 == l.size() && (l[k] == 'b' || l[k] == 'w' || l[k] == 'd'));
    }
    for (const std::string_view prefix : {"xmm", "ymm", "zmm", "mm", "st"}) {
        if (l.starts_with(prefix) && l.size() > prefix.size() && std::all_of(l.begin() + static_cast<std::ptrdiff_t>(prefix.size()), l.end(), [](char c) { return is_digit(c); })) return true;
    }
    return false;
}

// ---- the register-to-register macros ----------------------------------------------------------------------------------------

struct Register {
    unsigned number = 0, width = 0;   // width in bits
    bool wants_rex = false;           // spl, bpl, sil, dil
};

std::optional<Register> register_of(std::string_view word) {
    static const std::array<std::string_view, 8> r64 = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi"};
    static const std::array<std::string_view, 8> r32 = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
    static const std::array<std::string_view, 8> r16 = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
    static const std::array<std::string_view, 8> r8 = {"al", "cl", "dl", "bl", "ah", "ch", "dh", "bh"};
    static const std::array<std::string_view, 4> r8rex = {"spl", "bpl", "sil", "dil"};
    const std::string l = text::lower(word);
    const auto find = [&](const auto& names, unsigned width) -> std::optional<Register> {
        for (unsigned k = 0; k < names.size(); ++k) {
            if (names[k] == l) return Register{k, width, false};
        }
        return std::nullopt;
    };
    if (auto r = find(r64, 64)) return r;
    if (auto r = find(r32, 32)) return r;
    if (auto r = find(r16, 16)) return r;
    if (auto r = find(r8, 8)) return r;
    for (unsigned k = 0; k < r8rex.size(); ++k) {
        if (r8rex[k] == l) return Register{4 + k, 8, true};
    }
    if (l.size() >= 2 && l[0] == 'r' && is_digit(l[1])) {
        std::size_t k = 1;
        while (k < l.size() && is_digit(l[k])) ++k;
        const auto n = text::parse_int<unsigned>(std::string_view(l).substr(1, k - 1));
        if (!n || *n < 8 || *n > 15) return std::nullopt;
        if (k == l.size()) return Register{*n, 64, false};
        if (k + 1 != l.size()) return std::nullopt;
        if (l[k] == 'd') return Register{*n, 32, false};
        if (l[k] == 'w') return Register{*n, 16, false};
        if (l[k] == 'b') return Register{*n, 8, false};
    }
    return std::nullopt;
}

// The bytes of `op_ a, b`: the form with the direction bit set. nullopt when the line is not one.
std::optional<Bytes> register_pair_bytes(std::string_view mnemonic, std::string_view operands, unsigned bits) {
    if (mnemonic.size() < 2 || mnemonic.back() != '_') return std::nullopt;
    const std::string_view base = mnemonic.substr(0, mnemonic.size() - 1);
    std::optional<std::uint8_t> opcode;
    for (const xf::RegisterPairOp& op : xf::register_pair_ops()) {
        if (op.mnemonic == base) opcode = op.opcode;
    }
    const std::size_t comma = operands.find(',');
    if (!opcode || comma == std::string_view::npos) return std::nullopt;
    const auto a = register_of(text::trim(operands.substr(0, comma))), b = register_of(text::trim(operands.substr(comma + 1)));
    if (!a || !b) return std::nullopt;
    Bytes out;
    if ((a->width == 16 && bits != 16) || (a->width == 32 && bits == 16)) out.push_back(0x66);
    unsigned rex = 0;
    if (a->width == 64) rex |= 8;
    if (a->number & 8) rex |= 4;
    if (b->number & 8) rex |= 1;
    if (bits == 64 && (rex != 0 || a->wants_rex || b->wants_rex)) out.push_back(static_cast<std::uint8_t>(0x40 | rex));
    out.push_back(static_cast<std::uint8_t>(*opcode | 2 | (a->width != 8 ? 1 : 0)));
    out.push_back(static_cast<std::uint8_t>(0xC0 | ((a->number & 7) << 3) | (b->number & 7)));
    return out;
}

// ---- tokens -----------------------------------------------------------------------------------------------------------------

enum class Kind { Space, Number, Ident, String, Punct };
struct Token {
    Kind kind = Kind::Punct;
    std::string text;
};

std::vector<Token> tokenize(std::string_view s) {
    std::vector<Token> out;
    for (std::size_t i = 0; i < s.size();) {
        const char c = s[i];
        std::size_t j = i + 1;
        Kind kind = Kind::Punct;
        if (c == ' ' || c == '\t') {
            while (j < s.size() && (s[j] == ' ' || s[j] == '\t')) ++j;
            kind = Kind::Space;
        } else if (c == '\'' || c == '"' || c == '`') {
            while (j < s.size() && s[j] != c) ++j;
            j = std::min(j + 1, s.size());
            kind = Kind::String;
        } else if (is_digit(c)) {
            while (j < s.size() && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '_')) ++j;
            kind = Kind::Number;
        } else if (c == '$' && (j >= s.size() || !ident_char(s[j]) || s[j] == '$')) {
            if (j < s.size() && s[j] == '$') ++j;
            kind = Kind::Ident;
        } else if (ident_start(c)) {
            while (j < s.size() && ident_char(s[j])) ++j;
            kind = Kind::Ident;
        } else if ((c == '>' || c == '<') && j < s.size() && s[j] == c) {
            ++j;
        } else if (c == '/' && j < s.size() && s[j] == '/') {
            ++j;
        }
        out.push_back({kind, std::string(s.substr(i, j - i))});
        i = j;
    }
    return out;
}

// `0x1f` as MASM writes it (vxd/masm's rule: a number that starts with a letter takes a leading zero); decimal and `0FFh` stay.
std::string masm_number(const std::string& number) {
    if (number.size() > 2 && number[0] == '0' && (number[1] == 'x' || number[1] == 'X')) return vxd::masm::masm_operands(number);
    if (number.size() > 2 && number[0] == '0' && (number[1] == 'b' || number[1] == 'B') && number.find_first_not_of("01", 2) == std::string::npos) return number.substr(2) + "b";
    return number;
}

// ---- one source line --------------------------------------------------------------------------------------------------------

struct Line {
    std::string text;            // as MASM
    std::size_t source = 0;      // the 1-based line of the NASM source it came from (0: none)
    bool instruction = false;
    bool raw = false;            // written as bytes
    bool fallback = false;       // ... because MASM would not give the original's bytes back (not because the line is a macro)
    std::string nasm;            // the instruction as NASM wrote it
};

struct Context {
    std::set<std::string> constants;   // names `equ` gave a number
    unsigned bits = 16;
    bool ml64 = false;
    bool flat_model = false;
    bool model_written = false;
    bool processor_written = false;
    std::string open_segment;
    std::map<std::string, std::string> segments;   // NASM name -> MASM name
    std::set<std::string> segment_names;
    std::uint64_t largest_org = 0;
    std::function<std::optional<Bytes>(const std::string&)> read;
};

// Split `line` at its `;` comment (outside quotes).
std::pair<std::string, std::string> split_comment(const std::string& line) {
    char quote = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quote) {
            if (c == quote) quote = 0;
        } else if (c == '\'' || c == '"' || c == '`') {
            quote = c;
        } else if (c == ';') {
            return {line.substr(0, i), line.substr(i)};
        }
    }
    return {line, ""};
}

bool is_branch_word(std::string_view m) {
    return vxd::masm::is_branch(m) || (m.size() > 1 && m[0] == 'j') || m.starts_with("loop") || m == "call";
}


std::string size_word(const std::string& l) {
    if (l == "tword") return "tbyte";
    if (l == "oword") return "xmmword";
    if (l == "yword") return "ymmword";
    if (l == "zword") return "zmmword";
    return l;
}

bool is_size_word(const std::string& l) {
    return l == "byte" || l == "word" || l == "dword" || l == "qword" || l == "tword" || l == "oword" || l == "yword" || l == "zword" || l == "fword";
}

// Operands (or a data directive's list, or an `equ`'s expression) in MASM's spelling.
//   instruction: the first word of an operand that is a bare name is an address (`offset`), except for a branch.
std::string translate(std::string_view operands, const Context& context, bool instruction, bool branch, bool* strict) {
    static const Regex segment_bracket(R"(\[([cdefgs]s):)");
    const std::string pre = segment_bracket.replace_all(operands, "$1:[");
    const std::vector<Token> tokens = tokenize(pre);
    std::string out;
    int depth = 0;
    bool operand_start = true;
    bool keep_start = false;   // the token left `operand_start` as it was (a size word that is dropped)
    const auto next_visible = [&](std::size_t from) {
        while (from < tokens.size() && tokens[from].kind == Kind::Space) ++from;
        return from;
    };
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const Token& t = tokens[i];
        keep_start = false;
        switch (t.kind) {
            case Kind::Space: out += t.text; break;
            case Kind::String: out += t.text; operand_start = false; break;
            case Kind::Number: out += masm_number(t.text); operand_start = false; break;
            case Kind::Punct:
                if (t.text == "[") ++depth;
                if (t.text == "]") --depth;
                operand_start = t.text == "," && depth == 0;
                {
                    const char* word = t.text == ">>" ? "SHR" : t.text == "<<" ? "SHL" : t.text == "&" ? "AND" : t.text == "|" ? "OR" : t.text == "^" ? "XOR" : t.text == "%" ? "MOD" : nullptr;
                    if (word) {
                        while (!out.empty() && out.back() == ' ') out.pop_back();
                        out += std::string(" ") + word + " ";
                        if (i + 1 < tokens.size() && tokens[i + 1].kind == Kind::Space) ++i;
                    } else {
                        out += t.text == "~" ? std::string("NOT ") : t.text;
                    }
                }
                break;
            case Kind::Ident: {
                const std::string l = text::lower(t.text);
                const auto skip_space = [&] {
                    if (i + 1 < tokens.size() && tokens[i + 1].kind == Kind::Space) ++i;
                };
                if (l == "strict") {
                    if (strict) *strict = true;
                    skip_space();
                } else if (l == "nosplit" || l == "rel" || l == "abs") {
                    skip_space();
                } else if (is_size_word(l)) {
                    const std::size_t n = next_visible(i + 1);
                    const bool memory = n < tokens.size() && (tokens[n].text == "[" || (tokens[n].kind == Kind::Ident && is_segment_register(tokens[n].text) && n + 1 < tokens.size() && tokens[n + 1].text == ":"));
                    if (memory) {
                        out += size_word(l) + " ptr";
                    } else {
                        skip_space();   // `push dword Lx`: the size is the operand's own
                        keep_start = true;
                        break;
                    }
                } else if (l == "short" || l == "near" || l == "far") {
                    out += t.text;
                } else if (l.size() == 3 && l.starts_with("st") && is_digit(l[2])) {
                    out += std::format("st({})", l[2]);
                    operand_start = false;
                } else if (register_like(l) || l == "$" || l == "$$") {
                    out += t.text;
                    operand_start = false;
                } else {
                    const bool constant = context.constants.contains(t.text);
                    if (instruction && !branch && depth == 0 && operand_start && !constant) out += "offset ";
                    out += masm_name(t.text);
                    operand_start = false;
                }
                break;
            }
        }
        if (!keep_start && t.kind != Kind::Space && t.kind != Kind::Punct) operand_start = false;
    }
    return out;
}

// `section NAME [progbits|nobits] start=S vstart=V align=A`
struct SectionHead {
    std::string name, start, vstart;
    bool nobits = false;
};

SectionHead section_head(const std::string& code) {
    SectionHead h;
    const std::vector<std::string_view> words = text::split_ws(code);
    if (words.size() >= 2) h.name = std::string(words[1]);
    for (std::size_t k = 2; k < words.size(); ++k) {
        if (words[k] == "nobits") h.nobits = true;
        else if (words[k].starts_with("start=")) h.start = std::string(words[k].substr(6));
        else if (words[k].starts_with("vstart=")) h.vstart = std::string(words[k].substr(7));
    }
    return h;
}

std::optional<std::uint64_t> number_value(std::string_view s) {
    if (s.starts_with("0x") || s.starts_with("0X")) return text::parse_int<std::uint64_t>(s.substr(2), 16);
    return text::parse_int<std::uint64_t>(s, 10);
}

std::string segment_name_for(Context& c, const std::string& nasm) {
    if (const auto it = c.segments.find(nasm); it != c.segments.end()) return it->second;
    std::string base = masm_name(nasm.starts_with('.') ? "_" + nasm.substr(1) : nasm);
    std::string name = base;
    for (std::size_t n = 2; !c.segment_names.insert(text::lower(name)).second; ++n) name = std::format("{}_{}", base, n);
    c.segments[nasm] = name;
    return name;
}

std::string hex_masm(std::uint64_t v) {
    std::string h = std::format("{:X}", v);
    return (std::isalpha(static_cast<unsigned char>(h.front())) ? "0" : "") + h + "h";
}

// The bytes of a file as `db` rows of 16.
void db_rows(std::vector<Line>& out, ByteView bytes, std::size_t source, const std::string& head) {
    for (std::size_t at = 0; at < bytes.size(); at += 16) {
        Line l;
        l.text = vxd::masm::db_line(bytes.subspan(at, std::min<std::size_t>(16, bytes.size() - at)));
        if (at == 0 && !head.empty()) l.text += "   ; " + head;
        l.source = source;
        out.push_back(std::move(l));
    }
}

// The listing's bytes of each source line.
// A byte in brackets is one the assembler has not settled when it lists the line (a reference to a label of another section): its value is not there.
struct Listed {
    Bytes bytes;
    Bytes pending;   // 1 where the byte is in brackets
    bool settled() const { return std::ranges::none_of(pending, [](std::uint8_t p) { return p != 0; }); }
};
using LineBytes = std::map<std::size_t, Listed>;

// Do the two listings of a line say the same instruction: as long, the same where both are settled.
bool same_listed(const Listed& a, const Listed& b) {
    if (a.bytes.size() != b.bytes.size()) return false;
    for (std::size_t k = 0; k < a.bytes.size(); ++k) {
        if (!a.pending[k] && !b.pending[k] && a.bytes[k] != b.bytes[k]) return false;
    }
    return true;
}

struct Assembled {
    int exit = 0;
    std::string messages;
    LineBytes bytes;       // by listing line
    std::string listing;
    Bytes image;           // the flat file
};

LineBytes read_listing(std::string_view listing) {
    LineBytes out;
    std::size_t last = 0;
    bool open = false;   // the last line's bytes go on in the next
    for (const std::string_view line : text::lines(listing)) {
        if (line.size() < 16) continue;
        const std::string_view number = text::trim(line.substr(0, 6));
        std::size_t at = 0;
        std::size_t lineno = last;
        if (!number.empty()) {
            const auto n = text::parse_int<std::size_t>(number, 10);
            if (!n) continue;
            lineno = *n;
        } else if (!open) {
            continue;
        }
        const std::string_view offset = line.substr(7, 8);
        if (!std::all_of(offset.begin(), offset.end(), [](char c) { return is_hex_digit(c); })) {
            open = false;
            last = lineno;
            continue;
        }
        at = 16;
        std::string hex;
        bool plain = true;
        while (at < line.size() && line[at] != ' ') hex += line[at++];
        if (!hex.empty() && hex.front() == '<') plain = false;   // <rep ..> <res ..>
        open = !hex.empty() && hex.back() == '-';
        std::string digits;
        Bytes pending_digits;
        bool in_brackets = false;
        for (const char ch : hex) {
            if (ch == '[') in_brackets = true;
            else if (ch == ']') in_brackets = false;
            else if (ch != '-') {
                digits += ch;
                pending_digits.push_back(in_brackets ? 1 : 0);
            }
        }
        hex = digits;
        Listed& b = out[lineno];
        if (!plain || hex.size() % 2 != 0 || !std::all_of(hex.begin(), hex.end(), [](char c) { return is_hex_digit(c); })) {
            out.erase(lineno);   // not a line of plain bytes: unknown
            last = lineno;
            open = false;
            continue;
        }
        for (std::size_t k = 0; k + 1 < hex.size(); k += 2) {
            b.bytes.push_back(static_cast<std::uint8_t>(*text::parse_int<unsigned>(std::string_view(hex).substr(k, 2), 16)));
            b.pending.push_back(pending_digits[k]);
        }
        last = lineno;
    }
    return out;
}

Assembled assemble_text(const std::string& source, bool masm, const std::function<std::optional<Bytes>(const std::string&)>& read) {
    build::x86asm::Request request;
    request.cwd = "/w";
    request.args = {"-f", "bin", "-w-all", "-l", "w.lst", "-o", "w.bin", "w.asm"};
    if (masm) request.args.insert(request.args.begin(), "--masm");
    request.files["/w/w.asm"] = Bytes(source.begin(), source.end());
    request.read = read;
    const build::x86asm::Result r = build::x86asm::assemble(request);
    Assembled out;
    out.exit = r.exit;
    out.messages = r.messages;
    if (const auto it = r.files.find("w.bin"); it != r.files.end()) out.image = it->second;
    if (const auto it = r.files.find("w.lst"); it != r.files.end()) {
        out.listing.assign(it->second.begin(), it->second.end());
        out.bytes = read_listing(out.listing);
    }
    return out;
}

// ---- the conversion ---------------------------------------------------------------------------------------------------------

void close_segment(Context& c, std::vector<Line>& out) {
    if (c.open_segment.empty()) return;
    out.push_back({c.open_segment + " ends"});
    c.open_segment.clear();
}

void note_processor(Context& c, std::vector<Line>& out) {
    if (c.processor_written || c.ml64) return;
    c.processor_written = true;
    out.push_back({".386p"});
    if (c.flat_model) out.push_back({".model flat"});
}

void convert_line(const std::string& raw, std::size_t number, Context& c, const LineBytes& nasm_bytes, std::vector<Line>& out, std::size_t& in_macro) {
    const auto [code_raw, comment] = split_comment(raw);
    const std::string_view code = text::trim(code_raw);
    const auto add = [&](std::string text, bool instruction = false, std::string nasm = {}) {
        Line l;
        l.text = std::move(text);
        if (!comment.empty() && !l.text.empty()) l.text += "   " + comment;
        l.source = number;
        l.instruction = instruction;
        l.nasm = std::move(nasm);
        out.push_back(std::move(l));
        return &out.back();
    };
    if (in_macro > 0) {   // the macros the writers define: not written
        if (code.starts_with("%endmacro")) in_macro = 0;
        return;
    }
    if (code.empty()) {
        if (comment.empty()) out.push_back({"", number});
        else out.push_back({comment, number});
        return;
    }
    if (code.front() == '%') {
        if (code.starts_with("%macro")) in_macro = 1;
        return;   // %assign %define %if ...: what the macros need
    }
    const std::vector<std::string_view> words = text::split_ws(code);
    const std::string first = text::lower(words[0]);

    if (first == "bits") {
        if (words.size() > 1) c.bits = text::parse_int<unsigned>(words[1]).value_or(c.bits);
        return;
    }
    if (first == "default") {
        out.push_back({"; " + std::string(code) + " (ml64: a [label] operand is RIP-relative)", number});
        return;
    }
    if (first == "section" || first == "segment") {
        close_segment(c, out);
        note_processor(c, out);
        const SectionHead h = section_head(std::string(code));
        const std::string name = segment_name_for(c, h.name);
        std::string head = name + " segment byte public";
        if (c.ml64) head = name + " segment align(1) 'CODE'";
        else head += c.bits == 16 ? " use16" : " use32";
        Line seg;
        seg.text = head;
        if (!h.start.empty()) seg.text += "   ; file offset " + h.start;
        seg.source = number;
        out.push_back(std::move(seg));
        c.open_segment = name;
        if (const auto v = number_value(h.vstart); v && *v != 0) {
            out.push_back({"        org " + hex_masm(*v), number});
            c.largest_org = std::max(c.largest_org, *v);
        }
        return;
    }
    if (first == "incbin") {
        const std::size_t q = code.find_first_of("\"'");
        const std::size_t e = q == std::string_view::npos ? q : code.find(code[q], q + 1);
        if (q == std::string_view::npos || e == std::string_view::npos) throw FormatError("x86_dialect", number, "an incbin without a file name");
        const std::string path(code.substr(q + 1, e - q - 1));
        const auto bytes = c.read ? c.read(path) : std::nullopt;
        if (!bytes) throw NotFoundError(fs::from_text(path), 0, "incbin: not found");
        db_rows(out, *bytes, number, "incbin \"" + path + "\"");
        return;
    }

    // `NAME equ expr`
    if (words.size() >= 3 && text::lower(words[1]) == "equ") {
        const std::size_t e = code.find("equ");
        const std::string_view expr = text::trim(code.substr(e + 3));
        const std::string name = masm_name(words[0]);
        const std::string value = translate(expr, c, false, false, nullptr);
        add(expr.find('$') != std::string_view::npos ? std::format("{} = {}", name, value) : std::format("{} equ {}", name, value));
        return;
    }
    if (words[0].back() == ':' && words[0].size() > 1 && words[0].find(':') == words[0].size() - 1 && ident_start(words[0][0])) {   // a label
        const std::string label = masm_name(words[0].substr(0, words[0].size() - 1));
        const std::string_view rest = text::trim(code.substr(code.find(':') + 1));
        out.push_back({label + ":", number});
        if (rest.empty()) {
            if (!comment.empty()) out.back().text += "   " + comment;
            return;
        }
        std::string again = std::string(rest) + (comment.empty() ? "" : " " + comment);
        convert_line("        " + again, number, c, nasm_bytes, out, in_macro);
        return;
    }

    // data
    if (first == "db" || first == "dw" || first == "dd" || first == "dq" || first == "dt" || first == "do") {
        const std::string_view rest = text::trim(code.substr(words[0].size()));
        add("        " + first + " " + translate(rest, c, false, false, nullptr));
        return;
    }
    if (first == "resb" || first == "resw" || first == "resd" || first == "resq" || first == "rest") {
        const std::string_view rest = text::trim(code.substr(words[0].size()));
        add(std::format("        d{} {} dup (?)", first.back(), translate(rest, c, false, false, nullptr)));
        return;
    }
    if (first == "times") {
        const std::string_view rest = text::trim(code.substr(5));
        const std::size_t sp = rest.find(" d");
        if (sp != std::string_view::npos) {
            const std::string count = translate(rest.substr(0, sp), c, false, false, nullptr);
            const std::string_view after = text::trim(rest.substr(sp));
            const std::vector<std::string_view> w = text::split_ws(after);
            if (!w.empty() && w[0].size() == 2 && w[0][0] == 'd') {
                add(std::format("        {} {} dup ({})", w[0], count, translate(text::trim(after.substr(2)), c, false, false, nullptr)));
                return;
            }
        }
        add("        ; (not written: " + std::string(code) + ")");
        return;
    }
    if (first == "align") {
        add("        align " + translate(text::trim(code.substr(5)), c, false, false, nullptr));
        return;
    }
    if (first == "org") {
        add("        org " + translate(text::trim(code.substr(3)), c, false, false, nullptr));
        return;
    }

    // an instruction
    std::size_t k = 0;
    std::string prefixes;
    while (k + 1 < words.size()) {
        const std::string w = text::lower(words[k]);
        if (w == "rep" || w == "repe" || w == "repne" || w == "repz" || w == "repnz" || w == "lock") {
            prefixes += w + " ";
            ++k;
        } else {
            break;
        }
    }
    std::string mnemonic = text::lower(words[k]);
    const std::size_t at = static_cast<std::size_t>(words[k].data() - code.data());
    const std::string_view operands = text::trim(code.substr(at + words[k].size()));
    if (const auto bytes = register_pair_bytes(mnemonic, operands, c.bits)) {
        Line l;
        l.text = vxd::masm::db_line(*bytes) + "   ; " + std::string(code);
        l.source = number;
        l.instruction = true;
        l.raw = true;
        l.nasm = std::string(code);
        out.push_back(std::move(l));
        return;
    }
    if (mnemonic == "pushal") mnemonic = "pushad";
    if (mnemonic == "popal") mnemonic = "popad";
    const bool branch = is_branch_word(mnemonic);
    bool strict = false;
    std::string ops = translate(operands, c, true, branch, &strict);
    // MASM takes a forward jump as near unless it is told: where NASM chose the two-byte form, say so
    if ((mnemonic == "jmp" || (mnemonic.size() > 1 && mnemonic[0] == 'j' && mnemonic != "jmp")) && ops.find('[') == std::string::npos && !register_like(ops) && !ops.starts_with("short") &&
        !ops.starts_with("near")) {
        if (const auto b = nasm_bytes.find(number); b != nasm_bytes.end() && b->second.bytes.size() == 2 && (b->second.bytes[0] == 0xEB || (b->second.bytes[0] >= 0x70 && b->second.bytes[0] <= 0x7F))) ops = "short " + ops;
    }
    std::string rendered = "        " + prefixes + mnemonic + (ops.empty() ? "" : " " + ops);
    if (strict) {   // `strict` asks for the long form the linker kept; MASM cannot be asked: the bytes
        if (const auto b = nasm_bytes.find(number); b != nasm_bytes.end() && !b->second.bytes.empty() && b->second.settled()) {
            Line l;
            l.text = vxd::masm::db_line(b->second.bytes) + "   ; " + std::string(code);
            l.source = number;
            l.instruction = true;
            l.raw = true;
            l.fallback = true;
            l.nasm = std::string(code);
            out.push_back(std::move(l));
            return;
        }
    }
    add(std::move(rendered), true, std::string(code));
}

std::string render(const std::vector<Line>& lines) {
    std::string out;
    for (const Line& l : lines) {
        out += l.text;
        out += '\n';
    }
    return out;
}

// The source as x86asm's MASM mode reads it, for the check and for assemble_masm. Its MASM front takes neither the processor mode from a segment's
// `use16` / `use32` nor an `org` as an address (it pads), and numbers its segments' labels along the file: a segment is said as NASM's own `section` with its
// `vstart` (the `org`, or 0) and `bits`, which is what the writers' NASM source said, so a label has the value it has in MASM and no zeros are padded.
// `index`: for each line of the result, the line of `lines` it is (kNone for an added one).
std::string as_flat(const std::vector<std::string_view>& lines, std::vector<std::size_t>* index) {
    std::string out;
    const auto add = [&](std::string_view line, std::size_t from) {
        out += line;
        out += '\n';
        if (index) index->push_back(from);
    };
    if (index) index->clear();
    bool after_head = false;
    for (std::size_t k = 0; k < lines.size(); ++k) {
        const std::string_view line = lines[k];
        const std::size_t seg = line.find(" segment ");
        if (seg != std::string_view::npos && line.find(' ') == seg) {
            unsigned bits = line.find(" use16") != std::string_view::npos ? 16 : line.find(" use32") != std::string_view::npos ? 32 : 64;
            std::uint64_t vstart = 0;
            if (k + 1 < lines.size() && lines[k + 1].starts_with("        org ")) {
                std::string_view value = text::trim(lines[k + 1].substr(12));
                if (value.ends_with('h')) value.remove_suffix(1);
                vstart = text::parse_int<std::uint64_t>(value, 16).value_or(0);
            }
            add(std::format("section {} progbits align=1 vstart=0x{:x}", line.substr(0, seg), vstart), k);
            add(std::format("bits {}", bits), kNone);
            after_head = true;
            continue;
        }
        if (after_head && line.starts_with("        org ")) {
            add("", k);
        } else if (line.size() > 5 && line.ends_with(" ends") && line.find(' ') == line.size() - 5) {
            add("", k);
        } else {
            add(line, k);
        }
        after_head = false;
    }
    return out;
}

}  // namespace

std::optional<Dialect> parse(std::string_view word) {
    const std::string l = text::lower(word);
    if (l == "nasm") return Dialect::Nasm;
    if (l == "masm") return Dialect::Masm;
    return std::nullopt;
}

std::string_view name(Dialect dialect) { return dialect == Dialect::Masm ? "masm" : "nasm"; }

std::string_view choices() { return "nasm|masm"; }

std::optional<Bytes> assemble_masm(std::string_view masm_source, const PrintOptions& options) {
    const std::vector<std::string_view> lines = text::split(masm_source, '\n');
    const std::string check = as_flat(lines, nullptr);
    const auto read = options.read ? options.read : [](const std::string&) -> std::optional<Bytes> { return std::nullopt; };
    const Assembled made = assemble_text(check, true, read);
    if (made.exit != 0) return std::nullopt;
    return made.image;
}

Printed to_masm(std::string_view nasm_source, const PrintOptions& options) {
    const std::string source(nasm_source);
    Context c;
    c.read = options.read ? options.read : [](const std::string& path) -> std::optional<Bytes> {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(fs::from_text(path), ec)) return std::nullopt;
        return fs::read_file(fs::from_text(path));
    };

    const std::vector<std::string_view> source_lines = text::split(source, '\n');
    // what the file is: the bits it uses, the names `equ` gave numbers
    std::set<unsigned> modes;
    bool seen_section = false, seen_bits = false;
    for (const std::string_view raw : source_lines) {
        const std::string head = split_comment(std::string(raw)).first;
        const std::string_view code = text::trim(head);
        const std::vector<std::string_view> w = text::split_ws(code);
        if (w.empty()) continue;
        if (w[0] == "bits" && w.size() > 1) {
            if (const auto b = text::parse_int<unsigned>(w[1])) modes.insert(*b);
            seen_bits = true;
        } else if (w[0] == "section" && !seen_bits && !seen_section) {
            modes.insert(16);
        }
        if (w[0] == "section") seen_section = true;
        if (w.size() >= 3 && text::lower(w[1]) == "equ" && code.find('$') == std::string_view::npos) c.constants.insert(std::string(w[0]));
    }
    c.ml64 = modes.contains(64);
    c.flat_model = modes == std::set<unsigned>{32};

    // the bytes NASM made of each line
    const Assembled nasm = assemble_text(source, false, c.read);
    if (nasm.exit != 0) throw ToolError("nasm", static_cast<std::uint32_t>(nasm.exit), nasm.messages, "rejects the source");

    std::vector<Line> lines;
    std::size_t in_macro = 0;
    c.bits = 16;
    for (std::size_t n = 0; n < source_lines.size(); ++n) {
        std::string row(source_lines[n]);
        if (!row.empty() && row.back() == '\r') row.pop_back();
        if (n == 0 && row.find("assembled with NASM") != std::string::npos) {   // the head
            const std::size_t dash = row.find(" -- ");
            lines.push_back({(dash == std::string::npos ? std::string("; ") : row.substr(0, dash)) + " -- MASM source: the same program as the NASM writing; one segment per section", 1});
            if (c.ml64) lines.push_back({"; assemble with ml64 /c", 1});
            else lines.push_back({"; assemble with ml /c (/coff for 32 bits); a section's `org` is the address the program sees", 1});
            continue;
        }
        convert_line(row, n + 1, c, nasm.bytes, lines, in_macro);
    }
    close_segment(c, lines);
    lines.push_back({"end"});

    Printed result;
    for (const Line& l : lines) result.instructions += l.instruction ? 1 : 0;

    // the check: x86asm's MASM mode, every instruction against NASM's
    if (!options.verify) {
        result.note = "not verified (asked not to)";
    } else if (c.ml64) {
        result.note = "not verified: x86asm's MASM mode has no 64-bit registers, and no ml64 is run here";
    } else {
        std::vector<std::size_t> index;
        for (std::size_t round = 0; round < options.rounds; ++round) {
            std::vector<std::string> texts;
            for (const Line& l : lines) texts.push_back(l.text);
            const std::vector<std::string_view> views(texts.begin(), texts.end());
            const std::string check = as_flat(views, &index);
            const Assembled masm = assemble_text(check, true, c.read);
            std::set<std::size_t> bad;
            // (x86asm takes an address of 16 bits in a 32-bit segment, MASM does not: `mov word ptr [bp + 6], ax`)
            static const Regex short_address(R"(\[(?:bx|bp|si|di)\b)");
            for (std::size_t k = 0; c.flat_model && k < lines.size(); ++k)
                if (lines[k].instruction && !lines[k].raw && short_address.search(lines[k].text)) bad.insert(k);
            for (const std::size_t n : flat_rounds::error_lines(masm.messages)) {
                if (n >= 1 && n <= index.size() && index[n - 1] != kNone) bad.insert(index[n - 1]);
            }
            for (std::size_t n = 1; n <= index.size(); ++n) {
                const std::size_t k = index[n - 1];
                if (k == kNone || !lines[k].instruction || lines[k].raw) continue;
                const auto want = nasm.bytes.find(lines[k].source), have = masm.bytes.find(n);
                if (want == nasm.bytes.end() || want->second.bytes.empty()) continue;
                if (have == masm.bytes.end() || !same_listed(have->second, want->second)) bad.insert(k);
            }
            if (bad.empty()) {
                result.verified = masm.exit == 0;
                if (!result.verified) result.note = "x86asm's MASM mode rejects the source: " + masm.messages.substr(0, 300);
                break;
            }
            std::size_t fixed = 0;
            for (const std::size_t k : bad) {
                Line& l = lines[k];
                if (!l.instruction || l.raw) continue;
                const auto want = nasm.bytes.find(l.source);
                if (want == nasm.bytes.end() || want->second.bytes.empty() || !want->second.settled()) continue;   // (a pending byte has no value to write)
                l.text = vxd::masm::db_line(want->second.bytes) + "   ; " + l.nasm;
                l.raw = true;
                l.fallback = true;
                ++fixed;
            }
            if (fixed == 0) {
                result.note = "x86asm's MASM mode rejects or changes what is not an instruction: " + masm.messages.substr(0, 300);
                break;
            }
        }
        if (!result.verified && result.note.empty()) result.note = "the check did not settle in the rounds given";
    }
    for (const Line& l : lines) {
        if (l.fallback) ++result.as_bytes;
    }
    result.text = render(lines);
    return result;
}

}  // namespace cb::source::x86_dialect
