// decompile/c_text_dos.cpp -- see c_text_dos.hpp.
#include "decompile/c_text_dos.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <vector>

#include "core/regex.hpp"
#include "core/text.hpp"
#include "decompile/conventions.hpp"

namespace cb::decompile::c_text_dos {

namespace {

bool ctd_word(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }
bool ctd_hex(char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }
// A type without the `__near` the decompiler gives a real-mode program's 2-byte pointers (`xunknown2 __near` -> `xunknown2`).
std::string_view ctd_near_off(std::string_view type) {
    constexpr std::string_view kNear = " __near";
    return type.ends_with(kNear) ? type.substr(0, type.size() - kNear.size()) : type;
}

std::string_view ctd_trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())) != 0) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())) != 0) s.remove_suffix(1);
    return s;
}

// The index just past the ')' matching the '(' at `open` (the end of `s` when there is none).
// Past a comment or a string or character literal that starts at `k` (`/* ",..." */`: its commas and parentheses are not the
// code's); `k` itself when none starts there.
std::size_t ctd_skip(std::string_view s, std::size_t k) {
    if (s.substr(k, 2) == "/*") {
        const std::size_t e = s.find("*/", k + 2);
        return e == std::string_view::npos ? s.size() : e + 2;
    }
    if (s[k] != '"' && s[k] != '\'') return k;
    for (std::size_t e = k + 1; e < s.size(); ++e) {
        if (s[e] == '\\') ++e;
        else if (s[e] == s[k]) return e + 1;
    }
    return s.size();
}

std::size_t ctd_close(std::string_view s, std::size_t open) {
    int depth = 0;
    for (std::size_t k = open; k < s.size(); ++k) {
        if (const std::size_t past = ctd_skip(s, k); past != k) {
            k = past - 1;
            continue;
        }
        if (s[k] == '(') ++depth;
        else if (s[k] == ')' && --depth == 0) return k + 1;
    }
    return s.size();
}

// The arguments of a call (or the parameters of a declaration): split at the commas outside parentheses.
std::vector<std::string> ctd_args(std::string_view s) {
    std::vector<std::string> out;
    if (ctd_trim(s).empty()) return out;
    int depth = 0;
    std::string cur;
    for (std::size_t k = 0; k < s.size(); ++k) {
        if (const std::size_t past = ctd_skip(s, k); past != k) {
            cur += s.substr(k, past - k);
            k = past - 1;
            continue;
        }
        const char c = s[k];
        if (c == ',' && depth == 0) {
            out.emplace_back(ctd_trim(cur));
            cur.clear();
            continue;
        }
        if (c == '(') ++depth;
        if (c == ')') --depth;
        cur += c;
    }
    out.emplace_back(ctd_trim(cur));
    return out;
}

// `word` at `at` in `s` stands alone (not part of a longer identifier).
bool ctd_whole(std::string_view s, std::size_t at, std::size_t length) {
    return (at == 0 || !ctd_word(s[at - 1])) && (at + length >= s.size() || !ctd_word(s[at + length]));
}

std::size_t ctd_count(std::string_view s, std::string_view word) {
    std::size_t n = 0;
    for (std::size_t at = s.find(word); at != std::string_view::npos; at = s.find(word, at + word.size()))
        if (ctd_whole(s, at, word.size())) ++n;
    return n;
}

// Every identifier of `s`, in order.
std::vector<std::string_view> ctd_identifiers(std::string_view s) {
    std::vector<std::string_view> out;
    for (std::size_t k = 0; k < s.size();) {
        if (ctd_word(s[k]) && std::isdigit(static_cast<unsigned char>(s[k])) == 0 && (k == 0 || !ctd_word(s[k - 1]))) {
            std::size_t e = k;
            while (e < s.size() && ctd_word(s[e])) ++e;
            out.push_back(s.substr(k, e - k));
            k = e;
        } else {
            ++k;
        }
    }
    return out;
}

// A line that begins a function: its return type and convention, its name, its parameters, on one line of its own.
bool ctd_signature(std::string_view line) {
    if (line.empty() || std::isspace(static_cast<unsigned char>(line.front())) != 0) return false;
    if (line.front() == '#' || line.front() == '/' || line.front() == '{' || line.front() == '}') return false;
    const std::string_view t = ctd_trim(line);
    if (t.empty() || t.back() != ')' || t.find(';') != std::string_view::npos) return false;
    return conventions::mentions_16bit(t);
}

std::string ctd_name(std::string_view signature) {
    const std::size_t open = signature.find('(');
    std::size_t e = open;
    while (e > 0 && signature[e - 1] == ' ') --e;
    std::size_t b = e;
    while (b > 0 && ctd_word(signature[b - 1])) --b;
    return std::string(signature.substr(b, e - b));
}

std::vector<std::string> ctd_params(std::string_view signature) {
    const std::size_t open = signature.find('(');
    const std::size_t close = signature.rfind(')');
    const std::string_view inside = ctd_trim(signature.substr(open + 1, close - open - 1));
    if (inside.empty() || inside == "void") return {};
    if (inside == "void...") return {"..."};   // (a function whose callers agree on no word at all)
    return ctd_args(inside);
}

// The declared name of a parameter or local: its last identifier.
std::string ctd_declared(std::string_view declaration) {
    const std::vector<std::string_view> ids = ctd_identifiers(declaration);
    return ids.empty() ? std::string() : std::string(ids.back());
}

// The words a parameter of this type is (large model: a data pointer is far, two words), 0 for one that is not a type this
// knows the size of.
std::size_t ctd_words(std::string_view type) {
    type = ctd_trim(type);
    if (type.ends_with("__near *")) return 1;   // (a real-mode program's 2-byte pointer: an offset in the data segment)
    if (type.ends_with('*')) return 2;
    for (const std::string_view two : {"int4", "uint4", "xunknown4", "long", "unsigned long", "float4"})
        if (type == two) return 2;
    for (const std::string_view one : {"int2", "uint2", "xunknown2", "int", "unsigned", "short", "unsigned short", "int1", "uint1",
                                       "xunknown1", "char", "unsigned char"})
        if (type == one) return 1;
    return 0;
}

// The bytes a local of this type takes in the frame, 0 for one this does not know.
std::size_t ctd_bytes(std::string_view type) {
    type = ctd_trim(type);
    if (type.ends_with("__near *")) return 2;
    if (type.ends_with('*')) return 4;
    for (const std::string_view b1 : {"char", "bool", "int1", "uint1", "xunknown1", "unsigned char"})
        if (type == b1) return 1;
    for (const std::string_view b2 : {"int2", "uint2", "xunknown2", "int", "unsigned", "short", "unsigned short"})
        if (type == b2) return 2;
    for (const std::string_view b4 : {"int4", "uint4", "xunknown4", "long", "unsigned long", "float4", "float"})
        if (type == b4) return 4;
    for (const std::string_view b8 : {"int8", "uint8", "xunknown8", "float8", "double"})
        if (type == b8) return 8;
    return 0;
}

// A function's stack locals as the one frame they are in the original, when the function takes the address of one (`&uStack_6`
// handed to the long-multiply helper, which writes four bytes there: uStack_6 and the word after it, uStack_4) or reads two of
// them as one (`_piStack_a`): the decompiler names each local by its place (xStack_6: 6 bytes below the return address), and a
// compiler is free to put separate locals anywhere, so every one of them is written as its place in one array laid out as the
// original's frame. C1's sub_184A1 read a long split into two words the compiler had not put side by side.
struct CtdFrame {
    std::string body;                 // the body, its locals' declarations replaced by the frame's
    std::string defines;              // `#define uStack_6 (*(uint2 *)&codebreaker_frame[0])` ... before the function
    std::vector<std::string> names;   // the locals now in the frame (#undef after it); empty: the body as it was
};

// The stack and data segment registers a function reads as it was given them (`int2 unaff_SS;`, then `CONCAT22(unaff_SS,
// (int2)&uStack_6)`: a far pointer to a local): a declaration alone left them whatever the frame held, so they start as the
// registers' values -- which no Microsoft C function changes (DS is DGROUP, SS the stack) -- `codebreaker_ss()`, `codebreaker_ds()`.
// The other registers a function reads as it was entered with them -- `in_DX` (what its caller left in DX: C1's
// check_node_operands hands back the caller's DX on one way out), `unaff_SI` -- start as those registers' values too
// (`codebreaker_dx()`: no code, the register where the function begins). They are read first, in an order that reads each
// before anything uses it (SS, DS and ES go through AX).
std::string ctd_segment_registers(const std::string& body) {
    static constexpr std::string_view kOrder[] = {"AX", "BX", "CX", "DX", "SI", "DI", "ES", "SS", "DS"};
    std::map<std::string, std::pair<std::string, std::string>> found;   // register -> (its variable, its type)
    std::string rest;
    for (const std::string_view line : text::lines(body)) {
        const std::string_view t = ctd_trim(line);
        bool taken = false;
        if (line.starts_with("  ") && t.ends_with(';') && t.find_first_of("=(*[") == std::string_view::npos && !t.starts_with("return ")) {
            const std::string name = ctd_declared(t.substr(0, t.size() - 1));
            for (const std::string_view reg : kOrder)
                if ((name == "in_" + std::string(reg) || name == "unaff_" + std::string(reg)) && !found.contains(std::string(reg))) {
                    found[std::string(reg)] = {name, std::string(ctd_trim(t.substr(0, t.size() - 1 - name.size())))};
                    taken = true;
                }
        }
        if (taken) continue;
        rest += line;
        rest += '\n';
    }
    if (!body.ends_with('\n') && !rest.empty()) rest.pop_back();
    if (found.empty()) return body;
    std::string reads;
    for (const std::string_view reg : kOrder)
        if (const auto f = found.find(std::string(reg)); f != found.end())
            reads += std::format("  {} {} = ({})codebreaker_{}();\n", f->second.second, f->second.first, f->second.second, text::lower(std::string(reg)));
    const std::size_t open = rest.find("{\n");
    if (open == std::string::npos) return reads + rest;
    return rest.substr(0, open + 2) + reads + rest.substr(open + 2);
}

// The program's segment numbers as the code writes them (0x28e9: the segment at 18E9h in the load module, loaded at 1000h)
// and what the C writes for each: the data segment is DS (`codebreaker_ds()`: no Microsoft C function changes it), every
// other one the segment of its assembly's label, `CODEBREAKER_SEG(codebreaker_seg_18e9)`. C1's 0x28e9 and 0x2a38 pointed
// at the original's memory map, not the build's, once the C's code was linked in before them.
struct CtdSegments {
    std::map<std::uint32_t, std::string> names;   // value -> the label (not the data segment)
    std::optional<std::uint32_t> data;            // the data segment's value
    std::uint32_t load = 0;                       // the load module's segment
};

CtdSegments ctd_segment_names(const Layout& layout) {
    CtdSegments out;
    out.load = layout.base / 16;
    if (!layout.data_segment.empty()) out.data = static_cast<std::uint32_t>(std::stoul(layout.data_segment, nullptr, 16));
    for (const std::uint32_t v : layout.segments)
        // (not the load module's first segment: its number, 0x1000, is as often a flag -- `& 0x1000` -- as a segment)
        if (v > out.load && (!out.data || v != *out.data)) out.names[v] = std::format("codebreaker_seg_{:04x}", v - out.load);
    return out;
}

// Each whole hex literal that is a segment of the program -- `0x28e9`, or a far pointer's `0x28e913c8` -- by name.
std::string ctd_segments_by_name(const std::string& s, const CtdSegments& segs, std::size_t& count) {
    if (segs.names.empty() && !segs.data) return s;
    auto segment = [&](std::uint32_t v) -> std::optional<std::string> {
        if (segs.data && v == *segs.data) return std::string("codebreaker_ds()");
        const auto n = segs.names.find(v);
        if (n != segs.names.end()) return "CODEBREAKER_SEG(" + n->second + ")";
        return std::nullopt;
    };
    std::string out;
    std::size_t at = 0;
    for (std::size_t k = s.find("0x"); k != std::string::npos; k = s.find("0x", k + 2)) {
        if (k > 0 && (ctd_word(s[k - 1]) || s[k - 1] == '.')) continue;
        std::size_t e = k + 2;
        while (e < s.size() && ctd_hex(s[e])) ++e;
        if (e < s.size() && (ctd_word(s[e]) || s[e] == '.')) continue;   // (0x2a38U, 0x1fL: a number written as one)
        const std::size_t digits = e - k - 2;
        if (digits != 4 && digits != 8) continue;
        // (inside a comment or a string: as it is)
        const std::size_t line = s.rfind('\n', k);
        const std::string_view before(s.data() + (line == std::string::npos ? 0 : line + 1), k - (line == std::string::npos ? 0 : line + 1));
        if (before.find("/*") != std::string_view::npos || before.find("//") != std::string_view::npos ||
            std::count(before.begin(), before.end(), '"') % 2 != 0 || before.starts_with("#"))
            continue;
        const std::uint32_t value = static_cast<std::uint32_t>(std::stoul(s.substr(k + 2, digits), nullptr, 16));
        std::optional<std::string> named;
        if (digits == 4) named = segment(value);
        else if (const auto seg = segment(value >> 16)) named = std::format("CONCAT22({},0x{:x})", *seg, value & 0xFFFF);
        if (!named) continue;
        out += s.substr(at, k - at);
        out += *named;
        at = e;
        ++count;
    }
    out += s.substr(at);
    return out;
}

// `(int2 __near *)0x5162` -- a pointer constant into the data segment -- as the far pointer it is, DS:5162:
// `(int2 *)CONCAT22(codebreaker_ds(),0x5162)`. OpenWatcom widens a near pointer *constant* to far with segment 0 (`xor dx, dx
// / mov es, dx`), so `piVar1 = (int2 __near *)0x5162; *piVar1 -= 1` (piVar1 far) decremented 0000:5162 -- C1's sub_15FDD.
// A near pointer variable widens with DS, as the original's code reads it; the null pointer (0) is left as it is.
std::string ctd_near_constants(const std::string& s, std::size_t& count) {
    static constexpr std::string_view kNear = " __near *)0x";
    std::string out;
    std::size_t at = 0;
    for (std::size_t k = s.find(kNear); k != std::string::npos; k = s.find(kNear, k + kNear.size())) {
        const std::size_t open = s.rfind('(', k);
        if (open == std::string::npos) continue;
        const std::string_view type = ctd_trim(std::string_view(s).substr(open + 1, k - open - 1));
        if (type.empty() || type.find_first_of("()*,;=") != std::string_view::npos) continue;
        std::size_t e = k + kNear.size();
        const std::size_t digits = e;
        while (e < s.size() && ctd_hex(s[e])) ++e;
        if (e == digits || e - digits > 4 || (e < s.size() && ctd_word(s[e]))) continue;
        if (open > 0 && s[open - 1] == '*') continue;   // (read through at once: the data segment's word, g_NNNN)
        const std::uint32_t value = static_cast<std::uint32_t>(std::stoul(s.substr(digits, e - digits), nullptr, 16));
        if (value == 0) continue;
        out += s.substr(at, open - at);
        out += std::format("(({} *)CONCAT22(codebreaker_ds(),0x{:x}))", type, value);
        at = e;
        ++count;
    }
    out += s.substr(at);
    return out;
}

// The definition's heading with the two arguments a joined name reads as one (`_a1`: a1 and a2, the far pointer they make)
// `volatile`: the body writes them through `*(T **)&a1` and reads them by name, and OpenWatcom kept a2 in a register across
// such a write (C1's sub_075E9 walked its list on a stale segment and never ended). Only the definition: the prototype is the
// same function (a parameter's qualifier is not its type).
std::string ctd_volatile_joined(const std::string& signature, const std::set<std::string>& joined) {
    if (joined.empty()) return signature;
    const std::vector<std::string> params = ctd_params(signature);
    std::set<std::size_t> marked;
    for (std::size_t k = 0; k < params.size(); ++k)
        if (joined.contains("_" + ctd_declared(params[k]))) {
            marked.insert(k);
            if (k + 1 < params.size()) marked.insert(k + 1);
        }
    if (marked.empty()) return signature;
    const std::size_t open = signature.find('(');
    const std::size_t close = signature.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close < open) return signature;
    std::string list;
    for (std::size_t k = 0; k < params.size(); ++k) {
        std::string p = params[k];
        if (marked.contains(k) && p.find('*') == std::string::npos && p.find("...") == std::string::npos) {
            const std::string name = ctd_declared(p);
            const std::size_t at = p.rfind(name);
            if (at != std::string::npos) p = p.substr(0, at) + "volatile " + p.substr(at);
        }
        list += (k ? "," : "") + p;
    }
    return signature.substr(0, open + 1) + list + signature.substr(close);
}

// A word of the caller's stack the function reads past the arguments its prototype names (`int2 in_stack_00000010;`: the
// word 10h above the return address, a variadic function's seventh -- C1's new_body_node handed it on to its allocator):
// that word, through SS at the entry SP, not a local nothing sets. The declarations go; a #define before the function says
// where each is (`names`: #undef after it).
CtdFrame ctd_caller_stack(const std::string& body) {
    CtdFrame out{body, {}, {}};
    std::string b;
    for (const std::string_view line : text::lines(body)) {
        const std::string_view t = ctd_trim(line);
        if (line.starts_with("  ") && t.ends_with(';') && t.find_first_of("=(*[") == std::string_view::npos) {
            const std::string name = ctd_declared(t.substr(0, t.size() - 1));
            if (t.find(')') == std::string_view::npos && name.starts_with("in_stack_") && name.size() == 17 && std::all_of(name.begin() + 9, name.end(), ctd_hex)) {
                const std::string type(ctd_trim(t.substr(0, t.size() - 1 - name.size())));
                const auto off = std::stoul(name.substr(9), nullptr, 16);
                out.defines += std::format("\n#define {} (*({} __far *)codebreaker_far(codebreaker_ss(),(uint2)(codebreaker_entry_sp() + 0x{:x})))", name, type, off);
                out.names.push_back(name);
                continue;
            }
        }
        b += line;
        b += '\n';
    }
    if (out.names.empty()) return out;
    if (!body.ends_with('\n') && !b.empty()) b.pop_back();
    out.body = std::move(b);
    return out;
}

CtdFrame ctd_stack_frame(const std::string& body, const std::set<std::string>& joined) {
    CtdFrame out{body, {}, {}};
    bool taken = std::any_of(joined.begin(), joined.end(), [](const std::string& j) { return j.find("Stack_") != std::string::npos; });
    for (std::size_t k = body.find('&'); k != std::string::npos && !taken; k = body.find('&', k + 1)) {
        if ((k + 1 < body.size() && body[k + 1] == '&') || (k > 0 && body[k - 1] == '&')) continue;
        std::size_t e = k + 1;
        while (e < body.size() && ctd_word(body[e])) ++e;
        const std::string_view id(body.data() + k + 1, e - k - 1);
        const std::size_t at = id.find("Stack_");
        taken = at != std::string_view::npos && at + 6 < id.size();
    }
    if (!taken) return out;
    struct Local { std::string name, type, decl; std::size_t offset = 0, bytes = 0, count = 0; };
    std::vector<Local> locals;
    for (const std::string_view line : text::lines(body)) {
        const std::string_view t = ctd_trim(line);
        if (!line.starts_with(' ') || !t.ends_with(';') || t.find_first_of("=(") != std::string_view::npos || t.starts_with("return ")) continue;
        std::string_view d = t.substr(0, t.size() - 1);
        std::size_t count = 0;
        if (d.ends_with(']')) {   // `xunknown1 auStack_10 [8]`
            const std::size_t open = d.rfind('[');
            if (open == std::string_view::npos) continue;
            count = static_cast<std::size_t>(std::strtoul(std::string(d.substr(open + 1, d.size() - open - 2)).c_str(), nullptr, 0));
            d = ctd_trim(d.substr(0, open));
            if (count == 0) return out;
        }
        const std::string name = ctd_declared(d);
        const std::size_t at = name.find("Stack_");
        if (at == std::string::npos || at + 6 >= name.size()) continue;
        const std::string_view hex = std::string_view(name).substr(at + 6);
        if (!std::all_of(hex.begin(), hex.end(), ctd_hex)) continue;
        const std::string type(ctd_trim(d.substr(0, d.size() - name.size())));
        const std::size_t bytes = ctd_bytes(type);
        if (bytes == 0) return out;   // (a type this does not know the size of: the frame is not laid out)
        locals.push_back({name, type, std::string(line), static_cast<std::size_t>(std::stoul(std::string(hex), nullptr, 16)), bytes, count});
    }
    if (locals.empty()) return out;
    std::size_t deepest = 0;
    for (const Local& l : locals) deepest = std::max(deepest, l.offset);
    std::size_t size = 0;
    for (const Local& l : locals) {
        size = std::max(size, deepest - l.offset + l.bytes * std::max<std::size_t>(l.count, 1));
        // (`_piStack_6`: piStack_6 and the word after it read as one far pointer -- four bytes from its place: C1's sub_14BBF
        // wrote them past a frame of two)
        if (joined.contains("_" + l.name)) size = std::max(size, deepest - l.offset + 4);
    }
    for (const Local& l : locals) {
        const std::size_t index = deepest - l.offset;
        out.defines += l.count ? std::format("\n#define {} (({} *)&codebreaker_frame[{}])", l.name, l.type, index)
                               : std::format("\n#define {} (*({} *)&codebreaker_frame[{}])", l.name, l.type, index);
        out.names.push_back(l.name);
    }
    std::string b;
    bool placed = false;
    for (const std::string_view line : text::lines(body)) {
        const bool local = std::any_of(locals.begin(), locals.end(), [&](const Local& l) { return l.decl == line; });
        if (local) {
            if (!placed) b += std::format("  uint1 codebreaker_frame[{}];   /* the locals as the original's frame holds them */\n", size);
            placed = true;
            continue;
        }
        b += line;
        b += '\n';
    }
    if (!body.ends_with('\n') && !b.empty()) b.pop_back();
    out.body = std::move(b);
    return out;
}

// Each call in `body` of a function of `merged` that passes its words one by one (as many arguments as the words of its
// parameters, more than its parameters) passes each two-word parameter's pair as one value.
std::string ctd_join_words(const std::string& body, const std::map<std::string, std::vector<std::string>>& merged) {
    std::string out = body;
    for (std::size_t k = 0; k < out.size(); ++k) {
        if (const std::size_t past = ctd_skip(out, k); past != k) {
            k = past - 1;
            continue;
        }
        if (!std::isalpha(static_cast<unsigned char>(out[k])) && out[k] != '_') continue;
        std::size_t e = k;
        while (e < out.size() && ctd_word(out[e])) ++e;
        if (k > 0 && ctd_word(out[k - 1])) { k = e - 1; continue; }
        const auto m = merged.find(out.substr(k, e - k));
        if (m == merged.end() || e >= out.size() || out[e] != '(') { k = e - 1; continue; }
        const std::size_t end = ctd_close(out, e);
        const std::vector<std::string> args = ctd_args(std::string_view(out).substr(e + 1, end - e - 2));
        std::size_t words = 0;
        for (const std::string& t : m->second) words += ctd_words(t);
        if (args.size() != words || args.size() == m->second.size()) { k = e - 1; continue; }
        std::vector<std::string> joined;
        std::size_t a = 0;
        for (const std::string& t : m->second) {
            if (ctd_words(t) == 2) joined.push_back(std::format("({})CONCAT22({},{})", t, args[a + 1], args[a])), a += 2;
            else joined.push_back(args[a++]);
        }
        const std::string call = "(" + text::join(joined, ",") + ")";
        out.replace(e, end - e, call);
        k = e;   // (the arguments' own calls next)
    }
    return out;
}

// Each call in `body` of a function of `reads` with more arguments than it has parameters, where every argument past them
// does nothing (no call, no store, no increment), written with as many as it has.
std::string ctd_drop_surplus(const std::string& body, const std::map<std::string, std::size_t>& reads) {
    std::string out = body;
    for (std::size_t k = 0; k < out.size(); ++k) {
        if (const std::size_t past = ctd_skip(out, k); past != k) {
            k = past - 1;
            continue;
        }
        if (!std::isalpha(static_cast<unsigned char>(out[k])) && out[k] != '_') continue;
        std::size_t e = k;
        while (e < out.size() && ctd_word(out[e])) ++e;
        if (k > 0 && ctd_word(out[k - 1])) { k = e - 1; continue; }
        const auto m = reads.find(out.substr(k, e - k));
        if (m == reads.end() || e >= out.size() || out[e] != '(') { k = e - 1; continue; }
        const std::size_t end = ctd_close(out, e);
        std::vector<std::string> args = ctd_args(std::string_view(out).substr(e + 1, end - e - 2));
        if (args.size() <= m->second) { k = e - 1; continue; }
        bool pure = true;
        for (std::size_t a = m->second; a < args.size(); ++a) {
            std::string_view x = args[a];
            for (std::size_t p = 0; p < x.size() && pure; ++p) {
                if (x[p] == '(' && p > 0 && ctd_word(x[p - 1])) {   // a call (but a far pointer made: no code)
                    std::size_t b = p;
                    while (b > 0 && ctd_word(x[b - 1])) --b;
                    const std::string_view callee = x.substr(b, p - b);
                    if (callee != "codebreaker_far" && !callee.starts_with("CONCAT") && !callee.starts_with("CODEBREAKER_PIECE")) pure = false;
                }
                if (x[p] == '=' && (p + 1 >= x.size() || x[p + 1] != '=') && (p == 0 || std::string_view("=!<>").find(x[p - 1]) == std::string_view::npos))
                    pure = false;   // a store
                if ((x[p] == '+' || x[p] == '-') && p + 1 < x.size() && x[p + 1] == x[p]) pure = false;
            }
        }
        if (!pure) { k = e - 1; continue; }
        args.resize(m->second);
        out.replace(e, end - e, "(" + text::join(args, ",") + ")");
        k = e;
    }
    return out;
}

// A number, with the comment the strings pass may have put beside it: `0x31a /* "MSC_CMD_FLAGS" */`, `0`.
bool ctd_literal(std::string_view s) {
    s = ctd_trim(s.substr(0, s.find("/*")));
    if (s.empty()) return false;
    for (const char c : s)
        if (!std::isxdigit(static_cast<unsigned char>(c)) && c != 'x' && c != 'X') return false;
    return std::isdigit(static_cast<unsigned char>(s[0])) != 0;
}

// `iVar4 = exit(...)`: a library function whose header says it returns nothing is called alone (the decompiler gave its
// result a name where the analysis saw AX read after it).
std::string ctd_library_void(const std::string& body, const std::set<std::string>& nothing) {
    if (nothing.empty()) return body;
    std::string out;
    for (const std::string_view line : text::lines(body)) {
        const std::size_t eq = line.find(" = ");
        if (eq != std::string_view::npos && line.ends_with(");")) {
            const std::string_view lhs = ctd_trim(line.substr(0, eq));
            const std::string_view rhs = line.substr(eq + 3);
            const std::size_t open = rhs.find('(');
            bool simple = !lhs.empty();
            for (const char c : lhs) simple = simple && ctd_word(c);
            if (simple && open != std::string_view::npos && nothing.contains(std::string(rhs.substr(0, open))) && ctd_close(rhs, open) == rhs.size() - 1) {
                out += std::string(line.substr(0, line.find_first_not_of(' '))) + std::string(rhs) + "\n";
                continue;
            }
        }
        out += line;
        out += '\n';
    }
    return out;
}

// `_chkstk();`: the stack probe Microsoft C puts at the start of a function compiled with stack checking (`mov ax, <frame>` /
// `call _chkstk`, the size in AX). It is the compiler's, not the program's -- the source never wrote it -- and called from C
// without its AX it moves the stack by whatever AX holds. The statement goes; a compiler that checks the stack adds its own.
std::string ctd_drop_stack_probe(const std::string& body, std::size_t& dropped) {
    std::string out;
    out.reserve(body.size());
    for (const std::string_view line : text::lines(body)) {
        const std::string_view t = ctd_trim(line);
        if (t == "_chkstk();" || t == "__chkstk();" || t == "_aNchkstk();" || t == "_aFchkstk();") {
            ++dropped;
            continue;
        }
        out += line;
        out += '\n';
    }
    return out;
}

// A call of a library function that returns a double, whose result the code reads through as a pointer (Microsoft C before
// 5.1 returned a double as the address of the library's floating-point accumulator, __fac): the call is written as giving
// that address, `codebreaker_fac(atof(s))` (the value kept where the result is read from, as the library kept it).
std::string ctd_library_double(const std::string& body, const std::set<std::string>& doubles, bool& used) {
    if (doubles.empty()) return body;
    std::string out = body;
    for (std::size_t k = 0; k < out.size(); ++k) {
        if (const std::size_t past = ctd_skip(out, k); past != k) {
            k = past - 1;
            continue;
        }
        if (!ctd_word(out[k]) || (k > 0 && ctd_word(out[k - 1]))) continue;
        std::size_t e = k;
        while (e < out.size() && ctd_word(out[e])) ++e;
        if (e >= out.size() || out[e] != '(' || !doubles.contains(out.substr(k, e - k)) || k < 2 || out.compare(k - 2, 2, "*)") != 0) {
            k = e - 1;
            continue;
        }
        const std::size_t close = ctd_close(out, e);   // (`(T *)atof(...)`: read through as a pointer)
        out.insert(close, ")");
        out.insert(k, "codebreaker_fac(");
        used = true;
        k = close + 16;
    }
    return out;
}

// Each call in `body` of a library function passes each pointer argument as the type its header declares (`(FILE *)pxVar3`):
// the decompiler typed the pointer by how this program uses it, the header by what the library does with it. A number stays
// as it is unless it was already a pointer cast (`(xunknown1 *)0x31a` becomes `(char *)0x31a`), and 0 is the null pointer.
std::string ctd_library_casts(const std::string& body, const std::map<std::string, std::vector<std::string>>& library) {
    if (library.empty()) return body;
    std::string out = body;
    for (std::size_t k = 0; k < out.size(); ++k) {
        if (const std::size_t past = ctd_skip(out, k); past != k) {
            k = past - 1;
            continue;
        }
        if (!std::isalpha(static_cast<unsigned char>(out[k])) && out[k] != '_') continue;
        std::size_t e = k;
        while (e < out.size() && ctd_word(out[e])) ++e;
        if (k > 0 && ctd_word(out[k - 1])) { k = e - 1; continue; }
        const auto m = library.find(out.substr(k, e - k));
        if (m == library.end() || e >= out.size() || out[e] != '(') { k = e - 1; continue; }
        const std::size_t end = ctd_close(out, e);
        std::vector<std::string> args = ctd_args(std::string_view(out).substr(e + 1, end - e - 2));
        if (args.size() != m->second.size()) { k = e - 1; continue; }   // (as many as the header says, or left alone)
        bool changed = false;
        for (std::size_t a = 0; a < args.size(); ++a) {
            const std::string& type = m->second[a];
            std::string& arg = args[a];
            if (type.empty() || arg.starts_with("(" + type + ")") || ctd_trim(arg) == "0") continue;
            if (ctd_literal(arg)) continue;
            const std::size_t close = arg.starts_with('(') ? ctd_close(arg, 0) : std::string::npos;
            if (close != std::string::npos && arg.substr(0, close).ends_with("*)") && ctd_literal(std::string_view(arg).substr(close)))
                arg = "(" + type + ")" + arg.substr(close);   // a pointer cast of a number: the header's
            else {
                bool word = true;
                for (const char c : arg) word = word && ctd_word(c);
                arg = "(" + type + ")" + (word ? arg : "(" + arg + ")");
            }
            changed = true;
        }
        if (changed) out.replace(e, end - e, "(" + text::join(args, ",") + ")");
        k = e;   // (the arguments' own calls next)
    }
    return out;
}

struct CtdFunction {
    std::string signature;   // its first line, as written
    std::string body;        // every line after it, to the next function
};

// ---- one function's text -------------------------------------------------------------------------------------------------

// The type `T *name;` declares `name` to point to, for each pointer declared in the function (its parameters too).
std::map<std::string, std::string> ctd_pointees(const CtdFunction& f) {
    std::map<std::string, std::string> out;
    auto add = [&](std::string_view decl) {
        decl = ctd_trim(decl);
        if (!decl.empty() && decl.back() == ';') decl.remove_suffix(1);
        const std::size_t star = decl.rfind('*');
        if (star == std::string_view::npos || decl.find('(') != std::string_view::npos) return;
        const std::string_view type = ctd_trim(decl.substr(0, star));
        const std::string_view name = ctd_trim(decl.substr(star + 1));
        if (type.empty() || name.empty() || type.find('*') != std::string_view::npos) return;
        for (const char c : name)
            if (!ctd_word(c)) return;
        out[std::string(name)] = std::string(type);
    };
    for (const std::string& p : ctd_params(f.signature)) add(p);
    for (const std::string_view line : text::lines(f.body))
        if (line.size() > 2 && line[0] == ' ' && line.back() == ';' && line.find('=') == std::string_view::npos) add(line);
    return out;
}

// MK_FP(segment, (T *)offset) as a far pointer to T made by codebreaker_far (DX:AX, no code); an offset with no cast points
// where the pointer it is made of points, else to a word.
std::string ctd_far(std::string_view s, const std::map<std::string, std::string>& pointees) {
    std::string out;
    std::size_t at = 0;
    for (std::size_t k = s.find("MK_FP("); k != std::string_view::npos; k = s.find("MK_FP(", at)) {
        if (!ctd_whole(s, k, 5)) {
            out += s.substr(at, k + 6 - at);
            at = k + 6;
            continue;
        }
        out += s.substr(at, k - at);
        const std::size_t end = ctd_close(s, k + 5);
        const std::string inner = ctd_far(s.substr(k + 6, end - k - 7), pointees);
        const std::vector<std::string> args = ctd_args(inner);
        if (args.size() != 2) {
            out += "MK_FP(" + inner + ")";
            at = end;
            continue;
        }
        const std::string& seg = args[0];
        std::string_view offset = args[1];
        std::string type = "xunknown2";
        if (offset.starts_with('(')) {
            const std::size_t close = offset.find(')');
            const std::string_view cast = close == std::string_view::npos ? std::string_view() : ctd_trim(offset.substr(1, close - 1));
            // (the cast is the whole offset's only when what follows it is one operand: `(xunknown2 *)a1 + 1` is a word past a1)
            const std::string_view rest = close == std::string_view::npos ? std::string_view() : ctd_trim(offset.substr(close + 1));
            const bool whole = !rest.empty() && (rest.front() == '(' ? ctd_close(rest, 0) == rest.size()
                                                                     : std::all_of(rest.begin(), rest.end(), [](char c) { return ctd_word(c); }));
            if (cast.ends_with('*') && cast.find('(') == std::string_view::npos && ctd_trim(cast.substr(0, cast.size() - 1)).find('*') == std::string_view::npos) {
                type = std::string(ctd_near_off(ctd_trim(cast.substr(0, cast.size() - 1))));   // (the offset's own near-ness is the pointer's no more)
                if (whole) offset = offset.substr(close + 1);
            }
        }
        if (type == "xunknown2" && !ctd_trim(offset).starts_with('&')) {   // (no cast: the pointer the offset is made of; &x->f a field's word)
            const std::vector<std::string_view> ids = ctd_identifiers(offset);
            if (!ids.empty()) {
                const auto p = pointees.find(std::string(ids.front()));
                if (p != pointees.end() && ctd_trim(offset).find(ids.front()) <= 1) type = p->second;
            }
        }
        if (type == "void") type = "xunknown2";   // (a `void *` says nothing of what is there: the word the access reads)
        out += "((" + type + " __far *)codebreaker_far(" + seg + ",(uint2)(" + std::string(ctd_trim(offset)) + ")))";
        at = end;
    }
    out += s.substr(at);
    return out;
}

// The function without the declarations of registers no statement uses (in_BX, unaff_SI, written for every register read
// before it is written, most of which the statements no longer read).
std::string ctd_drop_registers(const CtdFunction& f, std::size_t& dropped) {
    std::string out;
    const std::string whole = f.signature + "\n" + f.body;
    for (const std::string_view line : text::lines(f.body)) {
        const std::string_view t = ctd_trim(line);
        if (line.starts_with(' ') && t.ends_with(';') && t.find('=') == std::string_view::npos && !t.starts_with("return ")) {
            const std::string name = ctd_declared(t.substr(0, t.size() - 1));
            const bool reg = (name.starts_with("in_") || name.starts_with("unaff_")) && name.size() <= 9;
            if (reg && ctd_count(whole, name) == 1) {
                ++dropped;
                continue;
            }
        }
        out += line;
        out += '\n';
    }
    return out;
}

// Whether the `)` at `close` ends a cast (`(xunknown2 *)`, `(uint4)`), not a parenthesized value: what it encloses is a type.
bool ctd_cast_before(std::string_view body, std::size_t close) {
    const std::size_t open = body.rfind('(', close);
    if (open == std::string_view::npos) return false;
    std::string_view inside = ctd_trim(body.substr(open + 1, close - open - 1));
    if (inside.empty()) return false;
    if (inside.back() == '*') return true;
    for (const std::string_view type : {"int", "uint", "xunknown", "char", "byte", "short", "long", "unsigned", "s_", "struct "})
        if (inside.starts_with(type) && inside.find_first_of(" +-&|^<>=!?:()[],.") == (type == "struct " ? 6 : std::string_view::npos)) return true;
    return false;
}

// A local the decompiler declared as four bytes (`xunknown4 xStack_6;`) that its statements dereference (`*xStack_6`) is a
// far pointer: declared as the pointer the statements most often store in it (`xStack_6 = (char *)CONCAT22(...)`).
std::string ctd_pointer_locals(const std::string& body, std::size_t& retyped) {
    std::map<std::string, std::size_t> wide;   // name -> its declaration's line start
    std::size_t at = 0;
    for (const std::string_view line : text::lines(body)) {
        const std::string_view t = ctd_trim(line);
        for (const std::string_view type : {"xunknown4 ", "int4 ", "uint4 "})
            if (line.starts_with("  ") && t.starts_with(type) && t.ends_with(';') && t.find_first_of("=*(,[") == std::string_view::npos)
                wide[std::string(ctd_trim(t.substr(type.size(), t.size() - type.size() - 1)))] = at;
        at += line.size() + 1;
    }
    std::string out = body;
    std::vector<std::pair<std::size_t, std::string>> edits;   // (declaration line start, its new line)
    for (const auto& [name, line_at] : wide) {
        bool deref = false;
        std::map<std::string, std::size_t> stored;
        for (std::size_t k = body.find(name); k != std::string::npos; k = body.find(name, k + name.size())) {
            if (!ctd_whole(body, k, name.size())) continue;
            std::size_t b = k;
            while (b > 0 && body[b - 1] == ' ') --b;
            if (b > 0 && body[b - 1] == '*' && (b < 2 || (body[b - 2] != '*' && !ctd_word(body[b - 2]) && (body[b - 2] != ')' || ctd_cast_before(body, b - 2)))))
                deref = true;
            const std::size_t e = k + name.size();
            if (body.compare(e, 4, " = (") == 0) {
                const std::size_t close = body.find(')', e + 4);
                const std::string cast = close == std::string::npos ? "" : body.substr(e + 4, close - e - 4);
                if (cast.ends_with(" *") && cast.find_first_of("()") == std::string::npos && cast.find("__far") == std::string::npos)
                    ++stored[cast];
            }
        }
        if (!deref) continue;
        if (stored.empty()) stored["xunknown2 *"] = 1;   // (nothing stored says what it points at: a word, the general far datum)
        const auto best = std::max_element(stored.begin(), stored.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
        edits.emplace_back(line_at, "  " + best->first + name + ";");
    }
    std::sort(edits.rbegin(), edits.rend());
    for (const auto& [line_at, line] : edits) {
        const std::size_t end = out.find('\n', line_at);
        out.replace(line_at, (end == std::string::npos ? out.size() : end) - line_at, line);
        ++retyped;
    }
    return out;
}

// The string the data segment holds at `offset`: printable text from the start of a string (the byte before it ends another,
// or it is the first) to its NUL, at least three characters; as a C literal.
std::optional<std::string> ctd_string_at(std::string_view data, std::uint32_t offset) {
    if (offset >= data.size() || (offset > 0 && data[offset - 1] != '\0')) return std::nullopt;
    std::string out = "\"";
    std::size_t k = offset;
    for (; k < data.size() && data[k] != '\0'; ++k) {
        const auto c = static_cast<unsigned char>(data[k]);
        if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == '"' || c == '\\') out += std::string("\\") + static_cast<char>(c);
        else if (c == '/' && !out.empty() && out.back() == '*') out += "\\/";   // (no end of the comment it stands in)
        else if (c >= 0x20 && c < 0x7F) out += static_cast<char>(c);
        else return std::nullopt;
        if (out.size() > 70) {   // (a long one shortened)
            out += "...";
            while (k < data.size() && data[k] != '\0') ++k;
            break;
        }
    }
    if (k >= data.size() || k - offset < 3) return std::nullopt;
    return out + "\"";
}

// Each pointer constant of the text that points at a string of the data segment, with the string beside it: a near pointer
// `(xunknown1 *)0x31a`, and a far one passed as its two words, `0x22a,unaff_DS` / `0x22a,0x2a38` (the offset, then the segment).
std::string ctd_strings(std::string_view s, std::string_view data, std::string_view segment, std::size_t& named) {
    if (data.empty()) return std::string(s);
    std::string out;
    std::size_t at = 0;
    for (std::size_t k = s.find("0x"); k != std::string_view::npos; k = s.find("0x", k + 2)) {
        if (k > 0 && (ctd_word(s[k - 1]))) continue;
        std::size_t e = k + 2;
        const std::size_t digits = e;
        while (e < s.size() && ctd_hex(s[e])) ++e;
        if (e == digits || e - digits > 4 || (e < s.size() && ctd_word(s[e]))) continue;
        const bool cast = k >= 3 && s.substr(k - 3, 3) == " *)";
        const std::string_view rest = s.substr(e);
        const bool far = rest.starts_with(",unaff_DS") || (!segment.empty() && rest.starts_with(std::string(",") + std::string(segment)) &&
                                                           (rest.size() == segment.size() + 1 || !ctd_word(rest[segment.size() + 1])));
        if (!cast && !far) continue;
        const std::optional<std::string> text = ctd_string_at(data, static_cast<std::uint32_t>(std::stoul(std::string(s.substr(digits, e - digits)), nullptr, 16)));
        if (!text) continue;
        out += s.substr(at, e - at);
        out += " /* " + *text + " */";
        at = e;
        ++named;
    }
    out += s.substr(at);
    return out;
}

// A label the block ends with (`case 3:` and then `}`) given the empty statement C wants after it.
std::string ctd_label_statements(std::string_view body) {
    std::string out;
    const std::vector<std::string_view> lines = text::lines(body);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        out += lines[i];
        out += '\n';
        const std::string_view t = ctd_trim(lines[i]);
        const bool label = t.ends_with(':') && (t.starts_with("case ") || t == "default:" || (t.find(' ') == std::string_view::npos && t.size() > 1));
        if (label && i + 1 < lines.size() && ctd_trim(lines[i + 1]).starts_with('}'))
            out += std::string(std::min(lines[i].find_first_not_of(' '), lines[i].size()) + 2, ' ') + ";\n";
    }
    return out;
}

// x._N_M_ (the M bytes of x from byte N) as CODEBREAKER_PIECEM(x, N).
std::string ctd_pieces(std::string_view s) {
    std::string out;
    std::size_t at = 0;
    for (std::size_t k = s.find("._"); k != std::string_view::npos; k = s.find("._", k + 2)) {
        std::size_t b = k;
        while (b > 0 && ctd_word(s[b - 1])) --b;
        std::size_t e = k + 2, n1 = e;
        while (e < s.size() && std::isdigit(static_cast<unsigned char>(s[e])) != 0) ++e;
        if (e == n1 || e >= s.size() || s[e] != '_') continue;
        const std::size_t n2 = ++e;
        while (e < s.size() && std::isdigit(static_cast<unsigned char>(s[e])) != 0) ++e;
        if (e == n2 || e >= s.size() || s[e] != '_' || (e + 1 < s.size() && ctd_word(s[e + 1])) || b == k) continue;
        out += s.substr(at, b - at);
        out += std::format("CODEBREAKER_PIECE{}({},{})", s.substr(n2, e - n2), s.substr(b, k - b), s.substr(n1, n2 - 1 - n1));
        at = e + 1;
    }
    out += s.substr(at);
    return out;
}

// *(T *)0x5cd4 -- a word of the data segment -- as g_5cd4, once for every place; the places and their types.
struct CtdGlobal {
    std::map<std::string, std::size_t> types;   // how often each type reads it
    std::vector<std::string> first_seen;         // the types in the order the program first reads it with each (a tie goes to the first)
};

std::string ctd_globals(std::string_view s, std::map<std::uint32_t, CtdGlobal>& globals) {
    std::string out;
    std::size_t at = 0;
    for (std::size_t k = s.find("*("); k != std::string_view::npos; k = s.find("*(", k + 2)) {
        const std::size_t close = s.find(')', k + 2);
        if (close == std::string_view::npos) break;
        const std::string_view cast = ctd_trim(s.substr(k + 2, close - k - 2));
        if (!cast.ends_with('*')) continue;
        const std::string_view type = ctd_near_off(ctd_trim(cast.substr(0, cast.size() - 1)));   // (`(T __near *)0x5cd4` is the same word)
        if (type.empty() || type.find_first_of("*( ") != std::string_view::npos) continue;
        std::size_t e = close + 1;
        if (s.substr(e, 2) != "0x") continue;
        e += 2;
        const std::size_t digits = e;
        while (e < s.size() && ctd_hex(s[e])) ++e;
        if (e == digits || e - digits > 4 || (e < s.size() && (ctd_word(s[e]) || s[e] == '.'))) continue;
        if (k > 0 && ctd_word(s[k - 1])) continue;   // (a product, not a read; after a `)` it is a read: C multiplies no pointer)
        const std::uint32_t address = static_cast<std::uint32_t>(std::stoul(std::string(s.substr(digits, e - digits)), nullptr, 16));
        CtdGlobal& g = globals[address];
        if (g.types[std::string(type)]++ == 0) g.first_seen.emplace_back(type);
        out += s.substr(at, k - at);
        out += std::format("@G{:x}:{}@", address, type);   // (named below, once every use's type is known)
        at = e;
    }
    out += s.substr(at);
    return out;
}

}  // namespace

// The program as its source files: `<stem>.h` (everything before the functions: the header, the declarations, every
// prototype), each source file's functions after `#include "<stem>.h"` (a file the compiler was given under another name --
// `grammar.y`, through yacc -- is the C it became, `grammar.c`), and `<stem>.c` for the functions no file is known of.
std::vector<std::pair<std::string, std::string>> ctd_source_files(const std::string& common, const std::vector<std::string>& order,
                                                                  const std::map<std::string, std::string>& texts, const std::string& stem,
                                                                  const std::map<std::string, std::string>& notes) {
    std::vector<std::pair<std::string, std::string>> out;
    const std::string guard = "CODEBREAKER_" + text::upper(stem) + "_H";
    const std::size_t title_end = common.find('\n');
    const std::string title = title_end == std::string::npos ? std::string() : common.substr(0, title_end + 1);
    out.emplace_back(stem + ".h", title + "#ifndef " + guard + "\n#define " + guard + "\n" +
                                      (title_end == std::string::npos ? common : common.substr(title_end + 1)) + "\n#endif\n");
    std::set<std::string> used = {text::lower(stem + ".h")};
    auto trimmed = [](std::string s) {
        while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
        return s + "\n";
    };
    auto add = [&](std::string name, const std::string& said, const std::string& body) {
        std::string base = name.substr(0, name.rfind('.'));
        for (int n = 2; used.contains(text::lower(name)); ++n) name = base + "_" + std::to_string(n) + ".c";
        used.insert(text::lower(name));
        const std::string head = said.empty() ? "/* " + name + " -- the functions no source file is known of */\n"
                                              : "/* " + name + " -- " + said + " */\n";
        out.emplace_back(name, head + "\n#include \"" + stem + ".h\"\n" + trimmed(body));
    };
    for (const std::string& file : order) {
        if (file.empty()) continue;
        std::string name = file.substr(file.find_last_of("/\\") == std::string::npos ? 0 : file.find_last_of("/\\") + 1);
        const bool c = text::lower(name).ends_with(".c");
        if (!c) name = name.substr(0, name.rfind('.')) + ".c";
        const auto note = notes.find(file);
        add(name, note != notes.end() ? note->second : c ? "its functions, where the program's version strings place them" : "the C " + file + " became", texts.at(file));
    }
    if (const auto rest = texts.find(""); rest != texts.end()) add(stem + ".c", "", rest->second);
    return out;
}

// A function's first line whole: one broken after its convention or between its parameters is joined, and one that names no convention
// (`char sub_04365(int2 a1)`) is given the near one every other has.
static std::string ctd_whole_signatures(std::string_view text) {
    static const Regex begins(R"(^[A-Za-z_][\w ]*[\w*][ *]*$)");
    static const Regex plain(R"(^([A-Za-z_]\w*(?: [A-Za-z_]\w*)*(?: \*)?) ?\b(\w+\([^;{}]*\))$)");
    const std::vector<std::string_view> lines = text::lines(text);
    std::string out;
    for (std::size_t n = 0; n < lines.size(); ++n) {
        std::string line(lines[n]);
        static const Regex unnamed(R"(^[A-Za-z_]\w*(?: [A-Za-z_]\w*)*(?: \*)? ?\w+\([^;{}]*,$)");   // (broken between its parameters, no convention)
        static const Regex returns_pointer(R"(^[A-Za-z_]\w*(?: [A-Za-z_]\w*)* \*$)");   // (broken before its name, no convention: `s_X *` / `find_block(int2 a1)`)
        const bool name_next = n + 1 < lines.size() && returns_pointer.search(ctd_trim(line)) && std::isalpha(static_cast<unsigned char>(line.front())) && !lines[n + 1].empty() &&
                               ctd_word(lines[n + 1].front()) && lines[n + 1].find('(') != std::string_view::npos && lines[n + 1].find(';') == std::string_view::npos;
        const bool open = (conventions::mentions_16bit(line) || unnamed.search(line) || name_next) && !line.empty() && line.find(';') == std::string::npos && !ctd_trim(line).ends_with(')') && std::isalpha(static_cast<unsigned char>(line.front())) != 0;
        if (open && (line.find('(') != std::string::npos || begins.search(line))) {
            std::size_t e = n + 1;
            std::string whole(ctd_trim(line));
            for (constexpr std::size_t kMost = 12; e < lines.size() && e < n + kMost && !whole.ends_with(')'); ++e) {
                const std::string_view more = ctd_trim(lines[e]);
                if (more.empty() || more.find_first_of(";{}") != std::string_view::npos) break;
                if (!whole.ends_with(',')) whole += ' ';
                whole += more;
            }
            if (whole.ends_with(')')) line = std::move(whole), n = e - 1;
        }
        if (!line.empty() && line.back() == ')' && !conventions::mentions_16bit(line)) {
            std::size_t e = n + 1;
            while (e < lines.size() && ctd_trim(lines[e]).empty()) ++e;
            if (const auto m = plain.search(line); m && e < lines.size() && lines[e] == "{" && !std::string_view((*m)[2]).starts_with("entry(")) line = std::format("{} __cdecl16near {}", (*m)[1], (*m)[2]);
        }
        out += line;
        out += '\n';
    }
    return out;
}

// `(*((xunknown2 __far *)codebreaker_far(SEG,(uint2)(p))))(`: a call through the near pointer `p`, whose code is in the caller's segment. What
// is called is where `p` points, not a word read there. Typed as code, `(*((code __far *)codebreaker_far(CS,(uint2)((code __near *)p))))(`, it is one where the
// segment is a number, the function's own code segment (a far pointer's is a value read with it): called as a far one it would leave four bytes for its return address where `p`'s function takes two.
static std::string ctd_near_calls(std::string body) {
    static constexpr std::string_view kWord = "(*((xunknown2 __far *)codebreaker_far(", kCode = "(*((code __far *)codebreaker_far(";
    for (const std::string_view begin : {kWord, kCode}) {
        for (std::size_t k = body.find(begin); k != std::string::npos; k = body.find(begin, k + 1)) {
            const std::size_t end = ctd_close(body, k);
            if (end == std::string::npos || end >= body.size() || body[end] != '(') continue;
            const std::size_t open = k + begin.size() - 1, close = ctd_close(body, open);
            const std::vector<std::string> parts = ctd_args(std::string_view(body).substr(open + 1, close - open - 2));
            if (parts.size() != 2 || !ctd_trim(parts[1]).starts_with("(uint2)")) continue;
            std::string to(ctd_trim(parts[1]));
            if (begin == kCode) {
                const std::string_view segment = ctd_trim(parts[0]);
                if (!segment.starts_with("0x") && !segment.starts_with("codebreaker_cs(")) continue;
                static constexpr std::string_view kNear = "(uint2)((code __near *)";
                if (to.starts_with(kNear) && ctd_close(to, kNear.find("((")) == to.size()) to = to.substr(kNear.size(), to.size() - kNear.size() - 1);
            }
            body.replace(k, end - k, std::format("(*(code __near *){})", to));
        }
    }
    return body;
}

// What C has no operation for, said with the variable's own bytes: a structure called through is the word at its start; a product's operand
// declared a pointer is the long it is.
static std::string ctd_values(std::string body) {
    static const Regex called(R"(\(\*\((code4?)( __far| __near)? \*\)(sVar\d+)\)\()");
    body = called.replace_all(body, "(*($1$2 *)*(xunknown2 *)&$3)(");
    static const Regex twice(R"(\b(xStack_[0-9a-f]+|p*[a-z]Var\d+) = \(code \*\*\))");   // (given a pointer to a code pointer: it is one)
    std::set<std::string> deeper;
    twice.for_each_match(body, [&](const RegexMatch& m) {
        deeper.emplace(m[1]);
        return true;
    });
    for (const std::string& name : deeper) body = Regex("\\n  code \\*" + name + ";").replace_all(body, "\n  code **" + name + ";");
    static const Regex declared(R"(\n  (?:xunknown|u?int)[124](?: __far| __near)? \*([ui]Var\d+);)");
    std::vector<std::string> names;
    declared.for_each_match(body, [&](const RegexMatch& m) {
        names.emplace_back(m[1]);
        return true;
    });
    for (const std::string& name : names) {
        if (!Regex("[\\w)] \\* " + name + "\\b|[=(,] ?" + name + " \\* ").search(body)) continue;
        body = Regex("\n  (?:xunknown|u?int)[124](?: __far| __near)? \\*" + name + ";").replace_all(body, std::format("\n  {}int4 {};", name.front() == 'u' ? "u" : "", name));
    }
    return body;
}

Result compilable(std::string_view said, std::string_view header, const Layout& layout) {
    Result result;
    Report& r = result.report;
    const std::string text = ctd_whole_signatures(said);

    // the lines before the first function (the title, the #includes), and the functions
    std::string pre;
    std::vector<CtdFunction> fns;
    for (const std::string_view line : text::lines(text)) {
        if (ctd_signature(line)) {
            // (a comparison's result is a word in Microsoft C -- `mov ax, 1` / `sub ax, ax` -- not the decompiler's one-byte
            // bool, which left AH whatever it held: C1's sub_171C6)
            std::string signature(ctd_trim(line));
            if (signature.starts_with("bool ")) signature = "int2 " + signature.substr(5);
            fns.push_back({std::move(signature), {}});
        } else if (fns.empty()) {
            pre += line;
            pre += '\n';
        } else {
            fns.back().body += line;
            fns.back().body += '\n';
        }
    }
    r.functions = fns.size();

    // a call the decompiler broke after its function's name (`is_unprototyped_func\n      (a1,...)`: a long name and long
    // arguments) is one again -- the passes below read a call as the name and its `(`; `sub_0D4C4` never broke so
    for (CtdFunction& f : fns) {
        std::string joined;
        joined.reserve(f.body.size());
        for (std::size_t k = 0; k < f.body.size(); ++k) {
            if (f.body[k] == '\n' && !joined.empty() && ctd_word(joined.back())) {
                std::size_t e = k + 1;
                while (e < f.body.size() && f.body[e] == ' ') ++e;
                if (e < f.body.size() && f.body[e] == '(') {
                    // (only after a name a call is made with: not after a keyword or a declaration's type)
                    std::size_t b = joined.size();
                    while (b > 0 && ctd_word(joined[b - 1])) --b;
                    const std::string word = joined.substr(b);
                    if (word != "if" && word != "while" && word != "for" && word != "switch" && word != "return" && word != "sizeof") {
                        k = e - 1;
                        continue;
                    }
                }
            }
            joined += f.body[k];
        }
        f.body = std::move(joined);
    }

    // each function: its unused registers dropped, its far pointers and pieces written as C
    bool fac = false;   // a double's result read through as the address it was returned as
    for (CtdFunction& f : fns) {
        const std::map<std::string, std::string> pointees = ctd_pointees(f);
        f.body = ctd_strings(ctd_label_statements(ctd_pieces(ctd_far(ctd_drop_registers(f, r.registers_dropped), pointees))), layout.data, layout.data_segment, r.strings);
        f.body = ctd_library_void(ctd_library_casts(ctd_pointer_locals(f.body, r.pointers), layout.library_pointers), layout.library_void);
        f.body = ctd_library_double(f.body, layout.library_double, fac);
        f.body = ctd_drop_stack_probe(f.body, r.stack_probes);
        f.signature = ctd_pieces(f.signature);
    }

    // a structure stored as the word it is, `*((s_X __far *)p) = (s_X)(n)`: C casts nothing to a structure
    for (CtdFunction& f : fns) {
        static const Regex stored(R"(\*\(\((s_\w+)((?: __near| __far)*) \*\)([^;={}]*?)\s*=\s*\((s_\w+)\)([^;{}]*;))");
        f.body = stored.replace_all(f.body, [](const RegexMatch& m) {
            return m[1] == m[4] ? std::format("*((xunknown2{} *){} = (xunknown2){}", m[2], m[3], m[5]) : std::string(m.whole());
        });
        static const Regex compared(R"(\(code\)(0x[0-9a-f]+))");
        f.body = compared.replace_all(f.body, "(code *)$1");
        static const Regex array_piece(R"(CODEBREAKER_PIECE([124])\((a\w*Stack_\w+),)");   // (an array is where it begins)
        f.body = array_piece.replace_all(f.body, "CODEBREAKER_PIECE$1(*$2,");
        f.body = ctd_values(ctd_near_calls(std::move(f.body)));
        // the stack pointer moved by hand
        static const Regex moved(R"(register0x00000010 = (?:\(BADSPACEBASE \*\))?([^;]*);)");
        f.body = moved.replace_all(f.body, "codebreaker_set_sp((uint2)($1));");
    }

    // the structures the decompiler named: a word at each offset a field is read at
    std::map<std::string, std::set<std::uint32_t>> structures;
    std::map<std::pair<std::string, std::uint32_t>, std::string> field_names;
    for (const CtdFunction& f : fns) {
        const std::string whole = f.signature + "\n" + f.body;
        for (const std::string_view id : ctd_identifiers(whole))
            if (id.starts_with("s_")) structures[std::string(id)];
        // T *var; then var->f_8 / var->field_0x8; T var; then var.f_8
        std::map<std::string, std::string> typed;
        for (const auto& [var, type] : ctd_pointees(f))
            if (type.starts_with("s_")) typed[var] = std::string(ctd_near_off(type));   // (`s_X __near *v`: the structure s_X)
        for (const std::string_view line : text::lines(f.body)) {
            const std::string_view t = ctd_trim(line);
            if (t.starts_with("s_") && t.ends_with(';') && t.find_first_of("*=(") == std::string_view::npos) {
                const std::vector<std::string_view> ids = ctd_identifiers(t);
                if (ids.size() == 2) typed[std::string(ids[1])] = std::string(ids[0]);
            }
        }
        auto field_at = [&](std::string_view s, std::size_t k, const std::string& type) {
            const std::string_view rest = s.substr(k);
            for (const std::string_view prefix : {std::string_view("f_"), std::string_view("field_0x")}) {
                if (!rest.starts_with(prefix)) continue;
                std::size_t e = prefix.size();
                while (e < rest.size() && ctd_hex(rest[e])) ++e;
                if (e == prefix.size() || (e < rest.size() && ctd_word(rest[e]))) continue;
                const std::uint32_t off = static_cast<std::uint32_t>(std::stoul(std::string(rest.substr(prefix.size(), e - prefix.size())), nullptr, 16));
                structures[type].insert(off);
                field_names[{type, off}] = std::string(prefix);
            }
        };
        for (const auto& [var, type] : typed) {
            for (std::size_t k = whole.find(var); k != std::string::npos; k = whole.find(var, k + var.size())) {
                if (!ctd_whole(whole, k, var.size())) continue;
                std::size_t after = k + var.size();
                if (after < whole.size() && whole[after] == '[')   // (`v[-1].f_2`)
                    if (const std::size_t close = whole.find(']', after); close != std::string::npos) after = close + 1;
                if (whole.compare(after, 2, "->") == 0) field_at(whole, after + 2, type);
                else if (whole.compare(after, 1, ".") == 0) field_at(whole, after + 1, type);
            }
        }
        // ((s_X *)expr)->f_8, ((s_X __far *)codebreaker_far(...))->f_8: a cast to the structure, the whole cast in parentheses
        for (std::size_t k = whole.find("((s_"); k != std::string::npos; k = whole.find("((s_", k + 4)) {
            const std::size_t star = whole.find(" *)", k);
            if (star == std::string::npos) continue;
            std::string type = whole.substr(k + 2, star - k - 2);
            if (type.ends_with(" __far")) type.resize(type.size() - 6);
            type = std::string(ctd_near_off(type));
            if (type.find_first_of(" ()") != std::string::npos) continue;
            const std::size_t end = ctd_close(whole, k);
            if (whole.compare(end, 2, "->") == 0) field_at(whole, end + 2, type);
        }
    }
    std::string declarations;
    for (const auto& [name, offsets] : structures) {
        std::string fields;
        std::uint32_t at = 0;
        const auto known = layout.structure_fields.find(name);
        std::uint32_t word_at = 0;       // the field before, where this one may be its second byte
        std::size_t word_from = 0;
        for (const std::uint32_t off : offsets) {
            if (off < at) {   // (a byte of the word before, named too: both are kept)
                if (off != word_at + 1 || at != off + 1) continue;
                const auto named = field_names.find({name, off});
                fields = fields.substr(0, word_from) + "union { " + fields.substr(word_from) +
                         std::format("struct {{ uint1 low_{:x}; xunknown1 {}{:x}; }}; }}; ", word_at, named == field_names.end() ? "f_" : named->second, off);
                continue;
            }
            if (off > at) fields += std::format("uint1 pad_{:x}[{}]; ", at, off - at);
            const auto named = field_names.find({name, off});
            std::string type = "xunknown2";
            if (known != layout.structure_fields.end())
                if (const auto t = known->second.find(off); t != known->second.end()) type = t->second;
            word_at = off, word_from = fields.size();
            fields += std::format("{} {}{:x}; ", type, named == field_names.end() ? "f_" : named->second, off);
            at = off + static_cast<std::uint32_t>(ctd_words(type) == 2 ? 4 : type.ends_with('1') ? 1 : 2);
        }
        if (fields.empty()) fields = "xunknown2 f_0; ";
        declarations += "typedef struct " + name + " { " + fields + "} " + name + ";\n";
    }
    r.structures = structures.size();

    // a function written void whose result a caller uses returns what it leaves in AX (the program's own functions, whatever
    // they are called: a name given to one -- `parse_flag_number`, not `sub_0E1F6` -- is the same function)
    std::set<std::string> defined;
    for (const CtdFunction& f : fns) defined.insert(ctd_name(f.signature));
    std::set<std::string> used;
    for (const CtdFunction& f : fns)
        for (std::size_t k = f.body.find("= "); k != std::string::npos; k = f.body.find("= ", k + 2)) {
            std::size_t b = k + 2;   // (`x = sub_...(`, or through a cast: `x = (xunknown2 *)sub_...(`)
            if (b < f.body.size() && f.body[b] == '(') {
                const std::size_t close = ctd_close(f.body, b);
                if (close <= b + 2 || f.body[close - 2] != '*') continue;
                b = close;
            }
            std::size_t e = b;
            while (e < f.body.size() && ctd_word(f.body[e])) ++e;
            if (e < f.body.size() && f.body[e] == '(' && defined.contains(f.body.substr(b, e - b))) used.insert(f.body.substr(b, e - b));
        }
    for (CtdFunction& f : fns)
        if (f.signature.starts_with("void ") && used.contains(ctd_name(f.signature))) f.signature = "xunknown2 " + f.signature.substr(5);

    // a function whose parameters the clean-C pass made far pointers of (two words each: `void *a1` for the words a1 and a2)
    // is still called with the words, by callers decompiled on their own: such a call passes each pair as the one value
    // it is, `(void *)CONCAT22(high, low)` (cdecl pushes the low word last: it is the first of the two)
    std::map<std::string, std::vector<std::string>> merged;   // function -> each parameter's type, where a parameter is two words
    for (const CtdFunction& f : fns) {
        std::vector<std::string> types;
        bool wide = false;
        for (const std::string& p : ctd_params(f.signature)) {
            const std::string id = ctd_declared(p);
            std::string type(ctd_trim(std::string_view(p).substr(0, p.size() - id.size())));
            wide = wide || ctd_words(type) == 2;
            types.push_back(std::move(type));
        }
        if (wide) merged[ctd_name(f.signature)] = std::move(types);
    }
    for (CtdFunction& f : fns) f.body = ctd_join_words(f.body, merged);

    // a call passing more than its function reads (the decompiler guessed the words of a call it was told nothing of): the
    // callee never reads the rest, and the caller removes what it pushed, so an argument past them that does nothing (no call,
    // no store) is not written
    std::map<std::string, std::size_t> parameters;   // function -> its parameters, where none is `...`
    for (const CtdFunction& f : fns) {
        const std::vector<std::string> params = ctd_params(f.signature);
        if (std::none_of(params.begin(), params.end(), [](const std::string& p) { return ctd_trim(p) == "..."; }))
            parameters[ctd_name(f.signature)] = params.size();
    }
    for (CtdFunction& f : fns) f.body = ctd_drop_surplus(f.body, parameters);

    // the arguments each function is called with
    std::map<std::string, std::set<std::size_t>> calls;
    for (const CtdFunction& f : fns) {
        for (const std::string_view id : ctd_identifiers(f.body)) {
            if (!defined.contains(std::string(id))) continue;
            const std::size_t k = static_cast<std::size_t>(id.data() - f.body.data());
            if (k + id.size() >= f.body.size() || f.body[k + id.size()] != '(') continue;
            const std::size_t end = ctd_close(f.body, k + id.size());
            calls[std::string(id)].insert(ctd_args(std::string_view(f.body).substr(k + id.size() + 1, end - k - id.size() - 2)).size());
        }
    }
    std::vector<std::string> prototypes;
    std::map<std::string, std::vector<std::size_t>> old_bytes;   // the bytes of each of their parameters
    std::map<std::string, std::pair<std::size_t, std::string>> old_style;   // defined without a prototype -> its parameters, its type as a cast
    for (CtdFunction& f : fns) {
        const std::string name = ctd_name(f.signature);
        std::vector<std::string> params = ctd_params(f.signature);
        // a function whose callers pass different numbers of words is written `(int2 a1, ...)`, and where its body reads a word
        // past those by name, `(int2 a1, ..., xunknown2 param_3)`: that `...` is the word between, and one last is dropped --
        // such a function is defined the old way, which lets each caller pass what it passes
        bool variadic = false;
        std::size_t fixed = 0;   // the words every caller passes (each a word: the lane states them so)
        for (std::size_t k = 0; k < params.size(); ++k) {
            if (ctd_trim(params[k]) != "...") continue;
            if (!variadic) fixed = k;
            variadic = true;
            if (k + 1 == params.size()) params.pop_back();
            else params[k] = std::format("xunknown2 param_{}", k + 1);
        }
        const auto seen = calls.find(name);
        const std::string head = f.signature.substr(0, f.signature.find('(') + 1);
        if (variadic && fixed > 0) {
            // `T f(int2 a1, ...)`: a prototype every caller agrees with; a word the body reads past the fixed ones is the word
            // at its place beside the first argument (cdecl pushes the last first: they lie in order up the stack)
            const std::vector<std::string> named(params.begin(), params.begin() + static_cast<std::ptrdiff_t>(fixed));
            f.signature = head + text::join(named, ",") + ",...)";
            prototypes.push_back(f.signature + ";");
            const std::string first = ctd_declared(params[0]);
            std::string reads;
            for (std::size_t k = fixed; k < params.size(); ++k) {
                const std::string p(ctd_trim(params[k]));
                const std::string id = ctd_declared(p);
                if (ctd_count(f.body, id) == 0) continue;   // (a word between that the body never reads)
                const std::string type(ctd_trim(std::string_view(p).substr(0, p.size() - id.size())));
                reads += std::format("  {} = *({} *)((xunknown2 *)&{} + {});\n", p, type, first, k);
            }
            const std::size_t open = f.body.find("{\n");
            if (!reads.empty() && open != std::string::npos) f.body.insert(open + 2, reads);
            ++r.old_style;
            continue;
        }
        if (!variadic && (seen == calls.end() || (seen->second.size() == 1 && *seen->second.begin() == params.size()))) {
            prototypes.push_back(f.signature + ";");
            continue;
        }
        const std::size_t most = std::max(seen == calls.end() ? 0 : *seen->second.rbegin(), params.size());
        const bool agreed = !variadic && seen->second.size() == 1;
        for (std::size_t k = params.size(); k < most && (agreed || !params.empty()); ++k) params.push_back(std::format("xunknown2 param_{}", k + 1));
        if (!variadic && seen->second.size() == 1 && *seen->second.begin() == most) {   // every caller passes the same number: the function takes them all
            f.signature = head + text::join(params, ",") + ")";
            prototypes.push_back(f.signature + ";");
            ++r.widened;
            continue;
        }
        // callers disagree: defined the old way (C as it was written in 1986), declared without a prototype
        std::vector<std::string> names;
        for (const std::string& p : params) names.push_back(ctd_declared(p));
        std::string declared;
        for (const std::string& p : params) declared += "  " + p + ";\n";
        f.signature = head + text::join(names, ",") + ")\n" + declared;
        if (f.signature.ends_with('\n')) f.signature.pop_back();
        prototypes.push_back(head + ");");
        ++r.old_style;
        const std::string_view before = ctd_trim(std::string_view(head).substr(0, head.rfind(name)));
        const std::size_t convention = before.find("__cdecl");
        for (const std::string& p : params) old_bytes[name].push_back(ctd_bytes(ctd_trim(std::string_view(p).substr(0, p.size() - ctd_declared(p).size()))));
        old_style[name] = {params.size(), std::format("({} ({}*)())", ctd_trim(before.substr(0, convention)),
                                                      convention == std::string_view::npos ? std::string() : std::string(ctd_trim(before.substr(convention))) + " ")};
    }
    // (a call with another number of words than the definition has, which Open Watcom refuses where it has seen that one: through a cast)
    for (CtdFunction& f : fns) {
        std::string out;
        std::size_t from = 0;
        std::map<std::string, std::size_t> bytes;   // of its own variables
        for (const std::string_view line : text::lines(f.body)) {
            const std::string_view t = ctd_trim(line);
            if (!line.starts_with("  ") || !t.ends_with(';') || t.find_first_of("=([") != std::string_view::npos || t.starts_with("return ")) continue;
            const std::string var = ctd_declared(t.substr(0, t.size() - 1));
            bytes[var] = ctd_bytes(ctd_trim(t.substr(0, t.size() - 1 - var.size())));
        }
        for (const std::string_view id : ctd_identifiers(f.body)) {
            const auto old = old_style.find(std::string(id));
            const std::size_t k = static_cast<std::size_t>(id.data() - f.body.data()), open = k + id.size();
            if (old == old_style.end() || open >= f.body.size() || f.body[open] != '(') continue;
            const std::size_t end = ctd_close(f.body, open);
            const std::vector<std::string> given = ctd_args(std::string_view(f.body).substr(open + 1, end - open - 2));
            const std::vector<std::size_t>& taken = old_bytes[old->first];
            bool same = given.size() == old->second.first;
            for (std::size_t n = 0; same && n < given.size(); ++n)
                if (const auto v = bytes.find(std::string(ctd_trim(given[n]))); v != bytes.end() && (v->second == 4) != (taken[n] == 4)) same = false;
            if (same) continue;
            out += f.body.substr(from, k - from) + "(" + old->second.second + std::string(id) + ")";
            from = open;
        }
        if (from != 0) f.body = out + f.body.substr(from);
    }

    // the data segment's words, named; memory outside the program; the helpers nothing declares
    std::map<std::uint32_t, CtdGlobal> globals;
    for (CtdFunction& f : fns) f.body = ctd_globals(f.body, globals);

    // the source files: each code segment votes, with every data-segment word its functions read, for the file whose data
    // that is (between its version string and the next; the last file's data runs on into the shared data, so it gets no votes)
    std::map<std::string, std::string> file_of;   // function name -> its file
    std::map<std::string, std::string> file_notes;   // a file named for want of its name -> what it is
    if (layout.files.size() >= 2) {
        std::map<std::uint32_t, std::map<std::size_t, std::size_t>> votes;   // segment -> file -> words
        for (const CtdFunction& f : fns) {
            const auto seg = layout.segment_of.find(ctd_name(f.signature));
            if (seg == layout.segment_of.end()) continue;
            for (std::size_t k = f.body.find("@G"); k != std::string::npos; k = f.body.find("@G", k + 2)) {
                const std::uint32_t address = static_cast<std::uint32_t>(std::stoul(f.body.substr(k + 2, f.body.find(':', k) - k - 2), nullptr, 16));
                const auto after = std::upper_bound(layout.files.begin(), layout.files.end(), address,
                                                    [](std::uint32_t a, const auto& file) { return a < file.first; });
                if (after == layout.files.begin() || after == layout.files.end()) continue;
                ++votes[seg->second][static_cast<std::size_t>(after - layout.files.begin()) - 1];
            }
        }
        // a segment is a file's where that file has most of its words, twice the next
        std::vector<std::pair<std::uint32_t, std::size_t>> placed;   // (segment, file), segments ascending
        for (const auto& [segment, by_file] : votes) {
            std::size_t best = 0, first = 0, second = 0;
            for (const auto& [file, n] : by_file) {
                if (n > first) second = first, first = n, best = file;
                else if (n > second) second = n;
            }
            if (first >= 2 && first >= 2 * second) placed.emplace_back(segment, best);
        }
        // the files were linked in the order their data is, each one code segment (Microsoft C gives a module's code one segment,
        // `main1p_TEXT`): keep the longest run of placements in that order, no file twice
        std::vector<std::size_t> length(placed.size(), 1), previous(placed.size(), SIZE_MAX);
        std::size_t end = SIZE_MAX;
        for (std::size_t i = 0; i < placed.size(); ++i) {
            for (std::size_t j = 0; j < i; ++j)
                if (placed[j].second < placed[i].second && length[j] + 1 > length[i]) length[i] = length[j] + 1, previous[i] = j;
            if (end == SIZE_MAX || length[i] > length[end]) end = i;
        }
        std::map<std::uint32_t, std::size_t> file_of_segment;
        for (std::size_t i = end; i != SIZE_MAX; i = previous[i]) file_of_segment[placed[i].first] = placed[i].second;
        // a segment no data places is, by the link order, the file between the placed segments around it, where as many files
        // as segments lie between them; where fewer segments do (a file of data alone, the message tables, has no code) which
        // is which is not known, and each such segment is a file of its own, `seg10F3.c`, said to be one of those files. The
        // compiler's library's segment is its run-time code (`runtime.c`): code of it no signature names, not the program's.
        std::set<std::uint32_t> segments;
        for (const CtdFunction& f : fns)   // (the segments of the functions written: a segment of the library's alone is no file here)
            if (const auto seg = layout.segment_of.find(ctd_name(f.signature)); seg != layout.segment_of.end()) segments.insert(seg->second);
        std::map<std::uint32_t, std::string> name_of_segment;
        for (const auto& [segment, file] : file_of_segment) name_of_segment[segment] = layout.files[file].second;
        std::vector<std::uint32_t> gap;   // unplaced segments since the last placed one
        std::size_t before = SIZE_MAX;    // the file of the last placed segment (SIZE_MAX: none yet)
        auto settle = [&](std::size_t after) {   // the gap's files lie between `before` and `after`
            const std::size_t from = before == SIZE_MAX ? 0 : before + 1;
            const std::size_t count = after > from ? after - from : 0;
            for (std::size_t i = 0; i < gap.size(); ++i) {
                if (count == gap.size()) {
                    name_of_segment[gap[i]] = layout.files[from + i].second;
                    file_notes[layout.files[from + i].second] = "its functions, where the link order places them (between the files around it)";
                    continue;
                }
                std::string candidates;
                for (std::size_t f = from; f < after; ++f) candidates += (candidates.empty() ? "" : ", ") + layout.files[f].second;
                const std::string file = std::format("seg{:04X}.c", (gap[i] - std::min(gap[i], layout.base)) >> 4);   // (as the program's segment)
                name_of_segment[gap[i]] = file;
                file_notes[file] = candidates.empty() ? "a file the program's version strings do not name"
                                                      : "one of " + candidates + " (the link order leaves which one open)";
            }
            gap.clear();
        };
        for (const std::uint32_t segment : segments) {
            if (layout.runtime_segments.contains(segment)) {
                name_of_segment[segment] = "runtime.c";
                file_notes["runtime.c"] = "code in the compiler's run-time library's segment that no signature names: the library's, not the program's";
                continue;
            }
            const auto placed_file = file_of_segment.find(segment);
            if (placed_file == file_of_segment.end()) {
                gap.push_back(segment);
                continue;
            }
            settle(placed_file->second);
            before = placed_file->second;
        }
        settle(layout.files.size());
        for (const auto& [name, segment] : layout.segment_of)
            if (const auto file = name_of_segment.find(segment); file != name_of_segment.end()) file_of[name] = file->second;
    }
    std::string defines;
    std::map<std::uint32_t, std::string> global_type;
    for (const auto& [address, g] : globals) {
        std::string best;
        std::size_t most = 0;
        for (const std::string& type : g.first_seen)
            if (g.types.at(type) > most) best = type, most = g.types.at(type);
        global_type[address] = best;
        defines += std::format("#define g_{:x} (*({} __near *)0x{:x})\n", address, best, address);
    }
    r.globals = globals.size();
    for (CtdFunction& f : fns) {
        std::string out;
        std::size_t at = 0;
        for (std::size_t k = f.body.find("@G"); k != std::string::npos; k = f.body.find("@G", at)) {
            const std::size_t colon = f.body.find(':', k);
            const std::size_t end = f.body.find('@', colon);
            const std::uint32_t address = static_cast<std::uint32_t>(std::stoul(f.body.substr(k + 2, colon - k - 2), nullptr, 16));
            const std::string type = f.body.substr(colon + 1, end - colon - 1);
            out += f.body.substr(at, k - at);
            out += type == global_type[address] ? std::format("g_{:x}", address) : std::format("(*({} __near *)&g_{:x})", type, address);
            at = end + 1;
        }
        out += f.body.substr(at);
        f.body = std::move(out);
    }
    for (CtdFunction& f : fns) {   // (C1's match_flag kept a callback's far pointer, its segment cut to FFFF by `code`'s int2)
        std::map<std::string, std::string> types;
        for (const std::string_view line : text::lines(f.body)) {
            const std::string_view t = ctd_trim(line);
            if (!line.starts_with("  ") || !t.ends_with(';') || t.find_first_of("=(") != std::string_view::npos) continue;
            const std::string var = ctd_declared(t.substr(0, t.size() - 1));
            types[var] = std::string(ctd_trim(t.substr(0, t.size() - 1 - var.size())));
        }
        for (std::size_t k = f.body.find(" = (*("); k != std::string::npos; k = f.body.find(" = (*(", k + 1)) {
            std::size_t b = k;
            while (b > 0 && ctd_word(f.body[b - 1])) --b;
            const auto ty = types.find(f.body.substr(b, k - b));
            if (ty == types.end() || ctd_bytes(ty->second) != 4) continue;
            for (const std::string_view cast : {std::string_view("(*(code *)"), std::string_view("(*((code __far *)"), std::string_view("(*(code __near *)")})
                if (f.body.compare(k + 3, cast.size(), cast) == 0) f.body.replace(k + 3 + cast.find("code"), 4, "code4");
        }
    }
    std::set<std::string> ram, helpers, kept_long;
    for (const CtdFunction& f : fns) {   // (`xVar3 = check_binary_operands(` with xVar3 four bytes: the callee's result is)
        std::map<std::string, std::string> types;
        for (const std::string_view line : text::lines(f.body)) {
            const std::string_view t = ctd_trim(line);
            if (!line.starts_with("  ") || !t.ends_with(';') || t.find_first_of("=(") != std::string_view::npos) continue;
            const std::string name = ctd_declared(t.substr(0, t.size() - 1));
            types[name] = std::string(ctd_trim(t.substr(0, t.size() - 1 - name.size())));
        }
        for (std::size_t k = f.body.find(" = "); k != std::string::npos; k = f.body.find(" = ", k + 3)) {
            std::size_t b = k;
            while (b > 0 && ctd_word(f.body[b - 1])) --b;
            const auto ty = types.find(f.body.substr(b, k - b));
            if (ty == types.end() || ctd_bytes(ty->second) != 4) continue;
            std::size_t e = k + 3;
            while (e < f.body.size() && ctd_word(f.body[e])) ++e;
            if (e < f.body.size() && f.body[e] == '(') kept_long.insert(f.body.substr(k + 3, e - k - 3));
        }
    }
    for (const CtdFunction& f : fns) {
        const std::vector<std::string_view> ids = ctd_identifiers(f.body);
        for (std::size_t i = 0; i < ids.size(); ++i) {
            const std::string_view id = ids[i];
            const std::size_t ram_at = id.find("Ram");
            if (ram_at != std::string_view::npos && ram_at > 0 && id.size() == ram_at + 11 &&
                std::all_of(id.begin() + static_cast<std::ptrdiff_t>(ram_at + 3), id.end(), ctd_hex))
                ram.insert(std::string(id));
            const std::size_t k = static_cast<std::size_t>(id.data() - f.body.data());
            const bool called = k + id.size() < f.body.size() && f.body[k + id.size()] == '(';
            const bool interrupt = id.size() >= 5 && id.starts_with("int") && ctd_hex(id[3]) && ctd_hex(id[4]) && !defined.contains(std::string(id));
            // (and a function of the program the C calls but does not hold -- one kept as its assembly: C1's
            // check_binary_operands -- declared with the result it returns)
            if (called && !defined.contains(std::string(id)) &&
                (interrupt || id.starts_with("func_0x") || id.starts_with("FUN_") || layout.program_functions.contains(std::string(id))))
                helpers.insert(std::string(id));
        }
    }
    // (the width a body gives it: `pxStack_8 = &xRam00028e91;` with pxStack_8 an `xunknown1 *` -- C1's scan_number wrote the
    // digits of a number there a byte at a time, and a word-wide name cleared the next digit with each)
    std::map<std::string, std::string> ram_type;
    for (const CtdFunction& f : fns) {
        std::map<std::string, std::string> types;
        for (const std::string_view line : text::lines(f.body)) {
            const std::string_view t = ctd_trim(line);
            if (!line.starts_with("  ") || !t.ends_with(';') || t.find_first_of("=(") != std::string_view::npos) continue;
            const std::string var = ctd_declared(t.substr(0, t.size() - 1));
            types[var] = std::string(ctd_trim(t.substr(0, t.size() - 1 - var.size())));
        }
        for (const std::string& name : ram)
            for (std::size_t k = f.body.find(" = &" + name); k != std::string::npos; k = f.body.find(" = &" + name, k + 1)) {
                if (k + 4 + name.size() < f.body.size() && ctd_word(f.body[k + 4 + name.size()])) continue;
                std::size_t b = k;
                while (b > 0 && ctd_word(f.body[b - 1])) --b;
                const auto ty = types.find(f.body.substr(b, k - b));
                if (ty != types.end() && ty->second.ends_with('*') && !ty->second.ends_with("* *"))
                    ram_type.try_emplace(name, std::string(ctd_near_off(ctd_trim(std::string_view(ty->second).substr(0, ty->second.size() - 1)))));
            }
    }
    const CtdSegments ram_segments = ctd_segment_names(layout);
    const auto place_of = [](const std::string& name) {
        const std::uint64_t value = std::stoull(name.substr(name.find("Ram") + 3), nullptr, 16);
        return value > 0xFFFFF ? (value >> 16) * 16 + (value & 0xFFFF) : value;   // (linear)
    };
    std::set<std::uint64_t> places;
    for (const std::string& name : ram) places.insert(place_of(name));
    for (const std::string& name : ram)   // (one with another at the very next byte is a byte: 28E9:0000 beside 28E9:0001)
        if (name.front() == 'x' && !ram_type.contains(name) && places.contains(place_of(name) + 1)) ram_type[name] = "xunknown1";
    for (const std::string& name : ram) {
        const std::size_t ram_at = name.find("Ram");
        const std::uint64_t value = std::stoull(name.substr(ram_at + 3), nullptr, 16);
        // (eight digits past 1 MB are a segment and an offset, `xRam28e90000` 28E9:0000; else an address, `xRam00028e91`)
        const bool segmented = value > 0xFFFFF;
        const std::uint32_t seg = segmented ? static_cast<std::uint32_t>(value >> 16) : static_cast<std::uint32_t>(value >> 4);
        const std::uint32_t off = segmented ? static_cast<std::uint32_t>(value & 0xFFFF) : static_cast<std::uint32_t>(value & 15);
        const char kind = name.front();
        std::string type = kind == 'b' ? "uint1" : kind == 'c' ? "char" : kind == 'i' ? "int2" : kind == 'u' ? "uint2" : "xunknown2";
        if (const auto given = ram_type.find(name); given != ram_type.end() && kind == 'x') type = given->second;
        // (given a segment and an offset: a far pointer)
        const Regex made("\\b" + name + " = \\((\\w+) \\*\\)\\s*CONCAT22\\(");
        for (const CtdFunction& f : fns)
            if (kind != 'p')
                if (const auto m = made.search(f.body)) type = std::format("{} __far *", (*m)[1]);
        // (called through: a code pointer, far -- near where it is a jump's whose table was not read)
        if (kind == 'p' && name.starts_with("pc") && std::ranges::any_of(fns, [&](const CtdFunction& f) { return f.body.find("(*" + name + ")(") != std::string::npos; }))
            type = std::ranges::any_of(fns, [&](const CtdFunction& f) { return Regex("jumptable[^\n]*\n[^\n]*\n *\\(\\*" + name + "\\)\\(").search(f.body).has_value(); })
                       ? "code __near *"
                       : "code __far *";
        else if (kind == 'p' && std::ranges::any_of(fns, [&](const CtdFunction& f) { return f.body.find("*" + name) != std::string::npos; })) {
            // (read through: a pointer, far unless the word after it is another variable)
            const char to = name[1];
            const bool letters = ram.contains("pc" + name.substr(2)) || to == 'c';
            type = std::format("{} __{} *", letters ? "char" : to == 'i' ? "int2" : to == 'b' || to == 'u' ? "uint1" : "xunknown1", places.contains(place_of(name) + 2) ? "near" : "far");
        }
        std::string segment = std::format("0x{:x}", seg);
        if (ram_segments.data && seg == *ram_segments.data) segment = "codebreaker_ds()";
        else if (const auto n = ram_segments.names.find(seg); n != ram_segments.names.end()) segment = "CODEBREAKER_SEG(" + n->second + ")";
        defines += std::format("#define {} (*({} __far *)codebreaker_far({}, 0x{:x}))   /* {:04X}:{:04X} */\n", name, type, segment, off, seg, off);
    }

    for (CtdFunction& f : fns) {   // (a word past a two-byte structure, `v[0xb] = (s_X)((uint2)v[0xb] | 1)`: a number, which C makes of no structure)
        static const Regex read_far(R"(\((u?int2|xunknown2)\)\s*\*\(\(s_\w+(?: __near)? __far \*\)codebreaker_far\()");
        static const Regex written(R"(\b(\w+)\[(\w+)\] = \(s_\w+\)\(\(uint2\)(\w+)\[(\w+)\])");
        f.body = read_far.replace_all(f.body, "($1)*(($1 __far *)codebreaker_far(");
        f.body = written.replace_all(f.body, "((uint2 __near *)$1)[$2] = (uint2)(((uint2 __near *)$3)[$4]");
    }

    // a word kept among the code, at a place the program also begins a function at: `_sub_005A9`
    std::set<std::string> words_in_code;
    for (const CtdFunction& f : fns)
        for (const std::string_view id : ctd_identifiers(f.body))
            if (id.starts_with("_") && defined.contains(std::string(id.substr(1))) && !defined.contains(std::string(id))) words_in_code.insert(std::string(id));
    for (const std::string& name : words_in_code)
        defines += std::format("#define {} (*(xunknown2 __far *)codebreaker_far(codebreaker_cs(),(uint2){}))\n", name, name.substr(1));

    // the whole: the title, the header, the program's declarations, then the functions
    std::string out;
    const std::size_t title_end = pre.find('\n');
    out += pre.substr(0, title_end == std::string::npos ? pre.size() : title_end + 1);
    out += "\n";
    out += header;
    out += "/* a far pointer made of a segment and an offset: DX:AX, no code */\n"
           "void __far *codebreaker_far(uint2 seg, uint2 off);\n"
           "#pragma aux codebreaker_far = parm [dx] [ax] value [dx ax] modify exact [];\n"
           "/* the bytes of a variable from byte n, read or written in place */\n"
           "#define CODEBREAKER_PIECE1(x, n) (*(uint1 *)((uint1 *)&(x) + (n)))\n"
           "#define CODEBREAKER_PIECE2(x, n) (*(uint2 *)((uint1 *)&(x) + (n)))\n"
           "#define CODEBREAKER_PIECE4(x, n) (*(uint4 *)((uint1 *)&(x) + (n)))\n"
           "/* the stack pointer, where the decompiler names it as the register it is (a program's start-up code sets it) */\n"
           "uint2 codebreaker_sp(void);\n"
           "#pragma aux codebreaker_sp = \"mov ax,sp\" value [ax] modify exact [ax];\n"
           "void codebreaker_set_sp(uint2 sp);\n"
           "#pragma aux codebreaker_set_sp = \"mov sp,ax\" parm [ax] modify exact [];\n"
           "#define register0x00000010 codebreaker_sp()\n";
    if (title_end != std::string::npos) out += pre.substr(title_end + 1);
    if (!declarations.empty()) out += "\n/* structures the functions read through (a word at each offset a field is read at) */\n" + declarations;
    if (!defines.empty()) out += "\n/* the data segment's words, and memory outside the program */\n" + defines;
    if (fac)
        out += "\n/* Microsoft C before 5.1 returned a double as the address of the library's floating-point accumulator (__fac),\n"
               "   and the code reads the result through it: the value kept, and its address given */\n"
               "static double codebreaker_fac_value;\n"
               "#define codebreaker_fac(x) (codebreaker_fac_value = (x), (void *)&codebreaker_fac_value)\n";
    const CtdSegments segment_names = ctd_segment_names(layout);
    if (!segment_names.names.empty()) {
        out += "\n/* the program's other segments, by name: each is the segment its assembly's label begins (the C does not write\n"
               "   the original's numbers, which move when a build links the C's code in) */\n"
               "#define CODEBREAKER_SEG(s) ((uint2)((uint4)(void __far *)&(s) >> 16))\n";
        for (const auto& [value, name] : segment_names.names) out += "extern char __far " + name + ";\n";
    }
    if (!helpers.empty()) {
        out += "\n";
        // (one that returns DX:AX -- a far pointer, a long -- is declared so: C1's check_binary_operands, assembly only, handed
        // back the node in DX:AX and an `int2` declaration kept AX alone)
        for (const std::string& h : helpers) out += (layout.long_results.contains(h) || kept_long.contains(h) ? "int4 " : "int2 ") + h + "();\n";
    }
    out += "\n";
    for (const std::string& p : prototypes) out += p + "\n";
    const std::string common = out;   // (what every source file shares: its header)
    std::vector<std::string> file_order;              // the source files, as their functions come
    std::map<std::string, std::string> file_texts;    // source file ("" none known) -> its functions
    std::optional<std::string> current;   // the source file the functions written last are from
    for (const CtdFunction& f : fns) {
        std::string here;
        if (!file_of.empty()) {
            const auto file = file_of.find(ctd_name(f.signature));
            here = file == file_of.end() ? std::string() : file->second;
            if (!current || *current != here) {
                out += here.empty() ? "\n/* ---- (not placed in a source file) ---- */\n" : "\n/* ---- " + here + " ---- */\n";
                current = here;
            }
            if (!here.empty()) ++result.placed;
        }
        const std::size_t text_at = out.size();
        // _a1: the decompiler's name for a1 and the word after it read as one far pointer -- the two arguments sit side by side
        // on the stack, so the name is that place read as one
        // (a local the same way: _piStack_a, piStack_a and the word after it in the frame)
        std::set<std::string> joined, declared;
        for (const std::string& p : ctd_params(f.signature)) declared.insert(ctd_declared(p));
        for (const std::string_view line : text::lines(f.body)) {
            const std::string_view t = ctd_trim(line);
            if (line.starts_with(' ') && t.ends_with(';') && t.find_first_of("=(") == std::string_view::npos && !t.starts_with("return ") &&
                !t.starts_with("goto "))
                declared.insert(ctd_declared(t.substr(0, t.size() - 1)));
        }
        for (const std::string_view id : ctd_identifiers(f.body))
            if (id.size() >= 2 && id.starts_with('_') && declared.contains(std::string(id.substr(1))) && !declared.contains(std::string(id)))
                joined.insert(std::string(id));
        const CtdFrame above = ctd_caller_stack(ctd_segment_registers(f.body));
        const CtdFrame frame = ctd_stack_frame(above.body, joined);
        r.frames += frame.names.empty() ? 0 : 1;
        // (the pointer's type as the body gives it, `_a1 = (char *)CONCAT22(a2,...)`: read through as a word, `*_a1 == '\0'`
        // compared two bytes where the original compared one -- C1's strchr, sub_18CE7)
        auto joined_type = [&](const std::string& j) -> std::string {
            if (Regex("\\b" + j + " (?:[<>]=?|[-+*/]) \\(\\*\\(u?int4 ").search(f.body)) return "uint4 ";   // (a long beside a long)
            const std::string assign = j + " = (";
            for (std::size_t k = f.body.find(assign); k != std::string::npos; k = f.body.find(assign, k + 1)) {
                if (k > 0 && ctd_word(f.body[k - 1])) continue;
                const std::size_t close = f.body.find(')', k + assign.size());
                if (close == std::string::npos) break;
                const std::string_view cast = ctd_trim(std::string_view(f.body).substr(k + assign.size(), close - k - assign.size()));
                if (cast.ends_with('*') && !cast.ends_with("__near *") && cast.find_first_of("()") == std::string_view::npos) return std::string(cast);
            }
            return "xunknown2 *";
        };
        for (const std::string& j : joined) out += "\n#define " + j + " (*(" + joined_type(j) + "*)&" + j.substr(1) + ")";
        out += above.defines;
        out += frame.defines;
        out += "\n" + ctd_volatile_joined(f.signature, joined) + "\n" + frame.body;
        for (const std::string& j : joined) out += "#undef " + j + "\n";
        for (const std::string& n : frame.names) out += "#undef " + n + "\n";
        for (const std::string& n : above.names) out += "#undef " + n + "\n";
        if (!file_of.empty()) {
            if (!file_texts.contains(here)) file_order.push_back(here);
            file_texts[here] += out.substr(text_at);
        }
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    out += '\n';
    // (a far pointer made from a near one's offset is far: `int2 __near __far *` is `int2 __far *`)
    auto far_not_near = [](std::string& s) {
        for (std::size_t k = s.find(" __near __far"); k != std::string::npos; k = s.find(" __near __far", k)) s.erase(k, 7);
    };
    far_not_near(out);
    for (auto& [name, t] : file_texts) far_not_near(t);
    const std::size_t body_from = common.size();   // (the header's own lines name the segments; the functions' numbers go)
    if (body_from <= out.size())
        out = out.substr(0, body_from) + ctd_near_constants(ctd_segments_by_name(out.substr(body_from), segment_names, r.segments_named), r.near_constants);
    for (auto& [name, t] : file_texts) {
        std::size_t ignored = 0;
        t = ctd_near_constants(ctd_segments_by_name(t, segment_names, ignored), ignored);
    }
    result.text = std::move(out);
    if (!file_of.empty()) result.files = ctd_source_files(common, file_order, file_texts, layout.stem.empty() ? "program" : layout.stem, file_notes);
    return result;
}

}  // namespace cb::decompile::c_text_dos
