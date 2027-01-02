// decompile/c_text_text.cpp -- the C text c_text writes of its own: the headers' constants, the declarations of the
// structures recovered, the types of the globals, the helpers of the software interrupts a 16-bit module takes.
#include <algorithm>
#include <cstdlib>
#include <format>

#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "decompile/c_text_internal.hpp"

namespace cb::decompile::c_text {

namespace {

#include "decompile/c_text_consts.inc"

constexpr std::string_view kCtCFlags[] = {"-bt=nt", "-zq", "-w0", "-s", "-zastd=c99", "-ecd", "-j"};   // (-j: char has a sign here, as in case -1)
constexpr std::string_view kCtInterruptRegisters[] = {"ax", "bx", "cx", "dx", "si", "di", "ds", "es"};
constexpr std::string_view kCtLibm[] = {"sqrt", "sin", "cos", "tan", "atan2", "pow", "ldexp", "log", "floor", "fmod"};

bool ct_is_word_char(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

bool ct_is_hex_digit(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

// The types a header declares: the word before the `;` of each `typedef ...;` that holds no parenthesis.
std::set<std::string> ct_typedef_names(std::string_view header) {
    std::set<std::string> names;
    std::size_t at = 0;
    while ((at = header.find("typedef ", at)) != std::string_view::npos) {
        const std::size_t from = at + 8;
        std::size_t end = from;
        while (end < header.size() && header[end] != ';' && header[end] != '(' && header[end] != ')') ++end;
        at = from;
        if (end >= header.size() || header[end] != ';') continue;
        std::size_t word = end;
        while (word > from && ct_is_word_char(header[word - 1])) --word;
        if (word < end) names.emplace(header.substr(word, end - word));
    }
    return names;
}

}  // namespace

std::span<const std::string_view> cflags() { return kCtCFlags; }
std::string_view header16() { return HEADER_TEXT; }
std::string_view seg_ptr() { return SEG_PTR_TEXT; }
std::span<const std::string_view> interrupt_registers() { return kCtInterruptRegisters; }

const OrderedMap<std::string, std::string>& intrinsics16() {
    static const OrderedMap<std::string, std::string> table = {
        {"in", "uint1 in(uint2 port);\n#pragma aux in = 0xEC parm [dx] value [al];"},
        {"out", "void out(uint2 port, uint1 value);\n#pragma aux out = 0xEE parm [dx] [al];"},
        {"LOCK", "#define LOCK()    /* the next instruction carries a LOCK prefix */"},
        {"UNLOCK", "#define UNLOCK()  /* (the end of that instruction) */"},
        // LSL, as the description of the processor says it: the limit's low 16 bits, and above them whether the selector has one (ZF)
        // -- lsl ax, ax / mov dx, 1 / jz over / dec dx
        {"SegmentLimit",
         "uint4 SegmentLimit(uint2 selector);\n#pragma aux SegmentLimit = 0x0f 0x03 0xc0 0xba 0x01 0x00 0x74 0x01 0x4a "
         "parm [ax] value [dx ax] modify exact [ax dx];"},
        // VERR, VERW: whether the selector's segment can be read, written -- verr ax / mov al, 1 / jz over / dec al
        {"verr", "uint1 verr(uint2 selector);\n#pragma aux verr = 0x0f 0x00 0xe0 0xb0 0x01 0x74 0x02 0xfe 0xc8 parm [ax] value [al] modify exact [ax];"},
        {"verw", "uint1 verw(uint2 selector);\n#pragma aux verw = 0x0f 0x00 0xe8 0xb0 0x01 0x74 0x02 0xfe 0xc8 parm [ax] value [al] modify exact [ax];"},
        // Bytes joined and cut where the whole has more than four: a union, for a shift of 8 bytes needs a routine of a library.
        {"CONCAT24", "static uint8 CONCAT24(uint2 high, uint4 low) { union { uint4 part[2]; uint8 whole; } v; v.part[0] = low; v.part[1] = high; return v.whole; }"},
        {"CONCAT44", "static uint8 CONCAT44(uint4 high, uint4 low) { union { uint4 part[2]; uint8 whole; } v; v.part[0] = low; v.part[1] = high; return v.whole; }"},
        {"CONCAT26", "static uint8 CONCAT26(uint2 high, uint8 low) { union { uint2 part[4]; uint8 whole; } v; v.whole = low; v.part[3] = high; return v.whole; }"},
        {"SUB81", "static uint1 SUB81(uint8 x, int2 n) { union { uint1 part[8]; uint8 whole; } v; v.whole = x; return v.part[n]; }"},
        {"SUB82", "static uint2 SUB82(uint8 x, int2 n) { union { uint1 part[8]; uint8 whole; } v; v.whole = x; return CONCAT11(v.part[n + 1], v.part[n]); }"},
        {"SUB84",
         "static uint4 SUB84(uint8 x, int2 n) { union { uint1 part[8]; uint8 whole; } v; v.whole = x; "
         "return CONCAT22(CONCAT11(v.part[n + 3], v.part[n + 2]), CONCAT11(v.part[n + 1], v.part[n])); }"},
        // FRNDINT as a program finds the processor set: to the nearest whole number, a half to the even one. A number of 2^63 and more is whole.
        {"ROUND",
         "static float10 ROUND(float10 x)\n{\n  float10 y = x < 0 ? -x : x, whole;\n  uint4 low;\n  if (!(y < 9223372036854775808.0) || y == 0) return x;\n"
         "  whole = (float10)(uint4)(y / 4294967296.0) * 4294967296.0;\n  y = y - whole;\n  low = (uint4)y;\n  y = y - (float10)low;\n  whole = whole + (float10)low;\n"
         "  if (y > 0.5 || (y == 0.5 && (low & 1) != 0)) whole = whole + 1.0;\n  return x < 0 ? -whole : whole;\n}"},
        {"NAN", "#define NAN(x) ((x) != (x))"},
        {"ABS", "#define ABS(x) ((x) < 0 ? -(x) : (x))"},
        // The same bits as a float and as a number, of a value that has no address. (Of a float as a double: a call without a prototype gives it so.)
        {"codebreaker_float4", "static float4 codebreaker_float4(uint4 bits) { union { uint4 bits; float4 value; } v; v.bits = bits; return v.value; }"},
        {"codebreaker_bits4", "static uint4 codebreaker_bits4(float8 value) { union { uint4 bits; float4 value; } v; v.value = (float4)value; return v.bits; }"},
        {"codebreaker_float8", "static float8 codebreaker_float8(uint8 bits) { union { uint8 bits; float8 value; } v; v.bits = bits; return v.value; }"},
        {"codebreaker_bits8", "static uint8 codebreaker_bits8(float8 value) { union { uint8 bits; float8 value; } v; v.value = value; return v.bits; }"},
        {"POPCOUNT", "static uint2 POPCOUNT(uint4 x) { uint2 n = 0; while (x) { n += (uint2)(x & 1); x >>= 1; } return n; }"},
    };
    return table;
}

Policy Policy::from_environment() {
    Policy p;
    p.selector_structs = env::flag("CB_SELECTOR_STRUCTS", true);
    p.code_data = env::flag("CB_CODE_DATA", true);
    p.prototypes = env::flag("CB_PROTOTYPES", true);
    return p;
}

// ---- the helpers of the interrupts -----------------------------------------------------------------------------------------

std::string interrupt_helper_name(std::uint32_t vector, std::span<const std::string> registers) {
    return std::format("int{:02x}_{}", vector, registers.empty() ? std::string("none") : text::join(registers, "_"));
}

std::vector<std::string> interrupt_helpers(const Interrupts& used) {
    std::vector<std::string> out;
    if (used.empty()) return out;
    out.push_back("struct codebreaker_registers { uint2 ax, bx, cx, dx, si, di, ds, es; uint1 cf, zf; uint2 set; };");
    // The registers are a local of each function that takes an interrupt (interrupt_local), as the last one left them: in the data segment they were
    // lost where a module trims its own (KRNL386's first read of WIN.INI stored past the end), and an interrupt taken inside another shared them.
    out.push_back("#define codebreaker_int_here ((volatile struct codebreaker_registers __far *)(((uint4)codebreaker_ss() << 16) | (uint2)&codebreaker_int))");
    std::vector<std::string> regs(std::begin(kCtInterruptRegisters), std::end(kCtInterruptRegisters));
    regs.push_back("cf");
    regs.push_back("zf");
    for (const std::string& r : regs) out.push_back("#define int_" + text::upper(r) + " codebreaker_int." + r);
    for (const char* r : {"ax", "bx", "cx", "dx"}) {   // and their bytes: AL AH, BL BH ...
        const std::string name = r;
        const std::string up = text::upper(name.substr(0, 1));
        out.push_back("#define int_" + up + "L (*(volatile uint1 *)&codebreaker_int." + name + ")");
        out.push_back("#define int_" + up + "H (*((volatile uint1 *)&codebreaker_int." + name + " + 1))");
    }
    std::set<std::uint32_t> vectors;
    for (const Interrupt& i : used) vectors.insert(i.vector);
    for (const std::uint32_t v : vectors) out.push_back(std::format("void __far __cdecl codebreaker_int{:02x}(volatile struct codebreaker_registers __far *r);   /* INT {:02X}h */", v, v));
    for (const Interrupt& i : used) {
        std::vector<std::string> params{"volatile struct codebreaker_registers __far *r"}, sets;
        std::uint32_t mask = 0;
        for (const std::string& r : i.registers) {
            params.push_back("uint2 " + r);
            sets.push_back("r->" + r + " = " + r + ";");
            const auto* where = std::find(std::begin(kCtInterruptRegisters), std::end(kCtInterruptRegisters), r);
            CB_ASSERT(where != std::end(kCtInterruptRegisters), "an interrupt sets a register the record has no place for: " + r);
            mask += 1u << (where - std::begin(kCtInterruptRegisters));
        }
        const std::string name = interrupt_helper_name(i.vector, i.registers);
        out.push_back("static uint4 codebreaker_" + name + "(" + text::join(params, ", ") + ") { " + text::join(sets, " ") +
                      std::format(" r->set = 0x{:02x}; codebreaker_int{:02x}(r); return (uint4)r->dx << 16 | r->ax; }}", mask, i.vector));
        out.push_back("#define " + name + "(" + text::join(i.registers, ", ") + ") codebreaker_" + name + "(codebreaker_int_here" +
                      (i.registers.empty() ? std::string() : ", " + text::join(i.registers, ", ")) + ")");
    }
    return out;
}

std::string with_interrupt_local(std::string text) {
    static const Regex takes(R"(\bint[0-9a-f]{2}_[a-z]|\bint_[A-Z]{2}\b)");
    if (!takes.test(text)) return text;
    const std::size_t open = text.starts_with("{\n") ? 0 : text.find("\n{\n");
    CB_ASSERT(open != std::string::npos, "a function that takes an interrupt has no body");
    const std::size_t after = text.find('{', open) + 2;
    return text.insert(after, "  volatile struct codebreaker_registers codebreaker_int;\n");
}

std::string with_function_bytes(std::string text, const std::function<bool(std::string_view)>& is_function, std::set<std::string>& read) {
    static const Regex compared(R"(\b(\w+) ([!=]=) \(code\)(0x[0-9a-f]+|\d+)\b)");
    if (text.find("(code)") == std::string::npos) return text;
    std::string out;
    std::size_t at = 0;
    compared.for_each_match(text, [&](const RegexMatch& c) {
        if (!is_function(c[1])) return true;
        read.emplace(c[1]);
        out.append(text, at, c.start() - at);
        out += std::format("*(uint1 __far *){} {} {}", c[1], c[2], c[3]);
        at = c.end();
        return true;
    });
    return out.append(text, at, std::string::npos);
}

std::string with_split_parameters(std::string text) {
    static const Regex word(R"(\bstack0x([0-9a-f]{4})\b)");
    const std::size_t body = text.find("\n{\n");
    if (body == std::string::npos || text.find("stack0x") == std::string::npos) return text;
    std::map<std::string, std::string> local;   // {the decompiler's name: ours}
    bool set_first = true;
    word.for_each_match(text, [&](const RegexMatch& w) {
        if (local.contains(std::string(w[0]))) return true;
        const std::size_t line = text.rfind('\n', w.start()) + 1;
        set_first = text::trim(std::string_view(text).substr(line, w.start() - line)).empty() && std::string_view(text).substr(w.end(), 3) == " = ";
        local.emplace(w[0], std::format("param_bytes_{:x}", text::parse_int<std::uint32_t>(w[1], 16).value_or(0)));
        return set_first;
    });
    if (!set_first) return text;
    std::string declared;
    for (const auto& [theirs, ours] : local) {
        text = text::replace_all(text, theirs, ours);
        declared += "  uint4 " + ours + ";\n";
    }
    return text.insert(body + 3, declared);
}

std::string with_narrower_globals(std::string text, const std::function<std::optional<std::string>(std::string_view, std::uint32_t)>& narrower) {
    static const Regex global(R"(\b([a-z]+)Ram([0-9a-f]{8})\b)");
    if (text.find("Ram") == std::string::npos) return text;
    std::string out;
    std::size_t at = 0;
    global.for_each_match(text, [&](const RegexMatch& g) {
        const auto type = narrower(g[1], text::parse_int<std::uint32_t>(g[2], 16).value_or(0));
        if (!type) return true;
        out.append(text, at, g.start() - at);
        out += std::format("(*({})&{})", *type, g[0]);
        at = g.end();
        return true;
    });
    return out.append(text, at, std::string::npos);
}

// codebreaker_int<n> loads the registers the helper set (`set`, a bit each in the registers' order) from the record its caller has on the stack, which it
// reaches through BP -- the others keep what they hold, DS and ES the caller's -- takes INT n, and stores every register and CF and ZF back.
std::string interrupt_routines(const std::set<std::uint32_t>& vectors, const std::string& segment, const std::string& segment_class) {
    std::map<std::string, int> off, bit;
    for (int i = 0; i < 8; ++i) {
        off[std::string(kCtInterruptRegisters[i])] = 2 * i;
        bit[std::string(kCtInterruptRegisters[i])] = 1 << i;
    }
    std::vector<std::string> out{"; the software interrupts the module takes, each as the original takes it: the registers",
                                 "; from the caller's codebreaker_int, INT n, the registers and the carry and zero flags back into it",
                                 ".286", segment + " segment word public '" + segment_class + "'", "        assume cs:" + segment};
    for (const std::uint32_t v : vectors) {
        const std::string name = std::format("_codebreaker_int{:02x}", v);
        const auto add = [&](std::initializer_list<std::string> lines) { out.insert(out.end(), lines); };
        const auto at = [&](int offset) { return std::format("[bp+{}]", offset); };
        add({"        public " + name, name + " proc far", "        push bp", "        mov  bp, sp", "        push si", "        push di", "        push ds", "        push es",
             "        mov  bp, " + at(6) + "                              ; the record, in the caller's frame"});
        for (const char* r : {"bx", "cx", "dx", "si", "di", "ds", "es", "ax"}) {
            const std::string skip = std::format("L_{:02x}_{}", v, r);
            add({"        test word ptr " + at(18) + ", " + std::to_string(bit[r]), "        jz   short " + skip, std::format("        mov  {}, word ptr {}", r, at(off[r])), skip + ":"});
        }
        add({std::format("        int  {:03X}h", v), "        pushf"});
        for (const char* r : {"ax", "bx", "cx", "dx", "si", "di", "ds", "es"}) add({std::format("        mov  word ptr {}, {}", at(off[r]), r)});
        add({"        pop  ax", "        mov  byte ptr " + at(16) + ", al", "        and  byte ptr " + at(16) + ", 1", "        shr  ax, 6", "        and  al, 1",
             "        mov  byte ptr " + at(17) + ", al", "        pop  es", "        pop  ds", "        pop  di", "        pop  si", "        pop  bp", "        retf", name + " endp"});
    }
    out.push_back(segment + " ends");
    out.push_back("end");
    out.push_back("");
    return text::join(out, "\n");
}

// ---- strings and selectors ---------------------------------------------------------------------------------------------------

std::optional<std::string> string_literal(ByteView chunk) {
    if (chunk.size() < 2 || chunk.back() != 0) return std::nullopt;
    std::size_t printable = 0;
    for (const std::uint8_t c : chunk)
        if (c >= 32 && c < 127) ++printable;
    if (printable * 2 < chunk.size()) return std::nullopt;
    for (const std::uint8_t c : chunk)
        if (c != 0 && !(c >= 32 && c < 127) && c != 9 && c != 10 && c != 13) return std::nullopt;
    std::string out = "\"";
    for (std::size_t i = 0; i + 1 < chunk.size(); ++i) {
        switch (chunk[i]) {
            case 0: out += "\\000"; break;
            case 9: out += "\\t"; break;
            case 10: out += "\\n"; break;
            case 13: out += "\\r"; break;
            case 34: out += "\\\""; break;
            case 92: out += "\\\\"; break;
            case 63: out += "\\?"; break;
            default: out.push_back(static_cast<char>(chunk[i]));
        }
    }
    return out + "\"";
}

SharedSelectorStructs shared_selector_structs(const translate::native_l2::Library& library,
                                              const std::map<std::string, std::map<std::string, std::map<std::int64_t, std::string>>>& shared) {
    SharedSelectorStructs out;
    for (const auto& [name, per] : shared) {   // (std::map: sorted by name, as the module's header is)
        std::map<std::int64_t, std::string> every;
        bool agree = true;
        for (const auto& [function, fields] : per) {
            for (const auto& [offset, type] : fields) {
                const auto [slot, added] = every.try_emplace(offset, type);
                if (!added && slot->second != type) {
                    agree = false;
                    break;
                }
            }
            if (!agree) break;
        }
        auto layout = [&](const std::map<std::int64_t, std::string>& fields) {
            OrderedMap<std::int64_t, std::string> in;
            for (const auto& [offset, type] : fields) in.insert_or_assign(offset, type);
            return library.seg_layout(in);
        };
        std::optional<std::vector<std::string>> body;
        if (agree) body = layout(every);
        if (body) {
            out.declarations.push_back("typedef _Packed struct " + name + " { " + text::join(*body, " ") + " } " + name + ";");
            continue;
        }
        for (const auto& [function, fields] : per) {
            const std::string own = "seg_" + text::sanitize_identifier(function) + "_" + name.substr(std::min<std::size_t>(4, name.size()));
            const std::optional<std::vector<std::string>> own_body = layout(fields);
            if (!own_body) continue;   // (fields that overlap have no declaration to give)
            out.declarations.push_back("typedef _Packed struct " + own + " { " + text::join(*own_body, " ") + " } " + own + ";");
            out.renames[function][name] = own;
        }
    }
    return out;
}

std::map<std::string, std::int64_t> call_counts(const std::map<std::string, std::set<std::int64_t>>& calls, const std::set<std::string>& names) {
    std::map<std::string, std::int64_t> out;
    for (const auto& [callee, counts] : calls)
        if (names.contains(callee) && counts.size() == 1) out[callee] = *counts.begin();
    return out;
}

// ---- internal ---------------------------------------------------------------------------------------------------------------

namespace internal {

std::string_view types_text() { return TYPES_TEXT; }
std::string_view helpers_text() { return HELPERS_TEXT; }
std::string_view float_bits_text() { return FLOAT_BITS_TEXT; }
std::string_view powerpc_text() { return POWERPC_TEXT; }
std::span<const std::string_view> libm_names() { return kCtLibm; }

std::string by_size(std::int64_t size, std::string_view fallback) {
    switch (size) {
        case 1: return "uint1";
        case 2: return "uint2";
        case 4: return "uint4";
        case 8: return "uint8";
        default: return std::string(fallback);
    }
}

bool is_by_size_type(std::string_view type) { return type == "uint1" || type == "uint2" || type == "uint4" || type == "uint8"; }

const std::string& x86_helpers() {
    static const std::string helpers = [] {
        const std::string have(helpers_text());
        auto kind = [](int n, bool is_signed) {
            const int w = n == 1 ? 1 : n == 2 ? 2 : n <= 4 ? 4 : 8;
            return std::string(is_signed ? "int" : "uint") + std::to_string(w);
        };
        auto mask = [](int n) {
            std::string s = "0x";
            for (int i = 0; i < n; ++i) s += "FF";
            return s + "ULL";
        };
        std::vector<std::string> out;
        for (int a = 1; a < 8; ++a) {
            for (int b = 1; b < 9 - a; ++b) {
                if (!internal::has(have, std::format("CONCAT{}{}(", a, b)))
                    out.push_back(std::format("#define CONCAT{}{}(a,b) ((", a, b) + kind(a + b, false) + ")((((uint8)(a) & " + mask(a) +
                                  std::format(") << {}) | ((uint8)(b) & ", 8 * b) + mask(b) + ")))");
            }
        }
        for (int a = 2; a < 9; ++a) {
            for (int b = 1; b < a; ++b) {
                if (!internal::has(have, std::format("SUB{}{}(", a, b)))
                    out.push_back(std::format("#define SUB{}{}(x,n) ((", a, b) + kind(b, false) + ")((((uint8)(x) & " + mask(a) + ") >> (8 * (n))) & " +
                                  mask(b) + "))");
                if (!internal::has(have, std::format("ZEXT{}{}(", b, a)))
                    out.push_back(std::format("#define ZEXT{}{}(x) ((", b, a) + kind(a, false) + ")((uint8)(x) & " + mask(b) + "))");
                if (!internal::has(have, std::format("SEXT{}{}(", b, a)) && (b == 1 || b == 2 || b == 4))
                    out.push_back(std::format("#define SEXT{}{}(x) ((", b, a) + kind(a, true) + ")(" + kind(b, true) + ")(x))");
            }
        }
        for (const char* x : {
                 "double sqrt(double); double sin(double); double cos(double); double tan(double);",
                 "double atan2(double, double); double pow(double, double); double ldexp(double, int);",
                 "double log(double); double floor(double); double fmod(double, double);",
                 // (to the nearest whole number, halves to the even one -- written out, so that a
                 // module that never rounds does not have the mathematics library linked into it)
                 "#define ROUND(x) (((double)(x) - floor((double)(x)) > 0.5 || ((double)(x) - floor((double)(x)) == 0.5 && "
                 "fmod(floor((double)(x)), 2.0) != 0)) ? floor((double)(x)) + 1 : floor((double)(x)))",
                 "#define SQRT(x) sqrt((double)(x))", "#define ABS(x) ((x) < 0 ? -(x) : (x))", "#define NAN(x) ((x) != (x))",
                 "#define fsin(x) sin((double)(x))", "#define fcos(x) cos((double)(x))", "#define fptan(x) tan((double)(x))",
                 "#define fpatan(a,b) atan2((double)(a), (double)(b))", "#define f2xm1(x) (pow(2.0, (double)(x)) - 1.0)",
                 "#define fscale(a,b) ldexp((double)(a), (int)(b))", "#define log2(x) (log((double)(x)) / 0.6931471805599453)"})
            out.push_back(x);
        return text::join(out, "\n") + "\n";
    }();
    return helpers;
}

std::map<std::string, std::int64_t> struct_sizes(const std::vector<StructNote>& structs) {
    std::map<std::string, std::int64_t> out;
    for (const StructNote& s : structs) out.try_emplace(s.name, s.bytes);
    return out;
}

std::map<std::string, int> wide_fields(const std::vector<StructNote>& structs) {
    std::map<std::string, int> out;
    for (const StructNote& s : structs)
        for (const core16::StructField& f : s.fields)
            if (f.bytes > 8 && f.bytes <= 16 && f.type.find_first_of("*^") == std::string::npos) out.try_emplace(s.name + ".f_" + text::signed_hex(f.offset), static_cast<int>(f.bytes));
    return out;
}

std::string lines_of(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& t : v) out += t + "\n";
    return out;
}

std::vector<std::string> struct_decls(const std::vector<StructNote>& structs, std::string_view header, bool far16, bool arrays) {
    struct Layout {
        std::int64_t size = 0;
        std::vector<core16::StructField> fields;
    };
    OrderedMap<std::string, Layout> found;   // (declared in the order the decompiler found them)
    for (const StructNote& s : structs) {
        if (found.contains(s.name)) continue;
        Layout layout{s.bytes, s.fields};
        std::sort(layout.fields.begin(), layout.fields.end(), [](const core16::StructField& a, const core16::StructField& b) {
            return std::tie(a.offset, a.bytes, a.type) < std::tie(b.offset, b.bytes, b.type);
        });
        found.insert_or_assign(s.name, std::move(layout));
    }
    std::vector<std::string> out;
    if (found.empty()) return out;
    std::set<std::string> known = ct_typedef_names(header);
    for (const char* w : {"char", "short", "int", "long", "float", "double", "void", "code"}) known.insert(w);
    for (const auto& [name, layout] : found) known.insert(name);
    for (const auto& [name, layout] : found) out.push_back("typedef struct " + name + " " + name + ";");
    for (const auto& [name, layout] : found) {
        std::vector<std::string> body;
        std::int64_t at = 0;
        for (const core16::StructField& f : layout.fields) {
            if (f.offset < at || f.offset + f.bytes > layout.size) continue;   // (overlapping or outside: left as bytes)
            if (f.offset > at) body.push_back("uint1 _pad_" + text::signed_hex(at) + "[" + std::to_string(f.offset - at) + "];");
            const std::size_t stars_at = f.type.find_last_not_of("*^") + 1;   // the type's word, then its stars
            std::string base = f.type.substr(0, stars_at);
            const std::string stars = f.type.substr(stars_at);
            const bool whole_width = f.bytes == 1 || f.bytes == 2 || f.bytes == 4 || f.bytes == 8;
            if (!known.contains(base)) base = (stars.empty() && whole_width) ? "xunknown" + std::to_string(f.bytes) : "xunknown1";
            if (stars.empty() && found.contains(base))   // (a structure held whole: its bytes)
                base = whole_width ? "xunknown" + std::to_string(f.bytes) : "xunknown1";
            if (stars.empty() && (base == "code" || base == "void")) base = "xunknown1";   // (a function held whole: C has no such field, and JSCRIPT no header with it)
            std::string pointer;
            for (const char c : stars) pointer += (c == '^') ? " __far *" : " *";
            const bool bytes_of_it = stars.empty() && base == "xunknown1" && f.bytes > 1;
            body.push_back(base + pointer + " f_" + text::signed_hex(f.offset) + (bytes_of_it && arrays ? "[" + std::to_string(f.bytes) + "];" : ";"));
            at = f.offset + f.bytes;
            if (bytes_of_it && !arrays) body.push_back("uint1 _pad_" + text::signed_hex(f.offset + 1) + "[" + std::to_string(f.bytes - 1) + "];");
        }
        if (layout.size > at) body.push_back("uint1 _pad_" + text::signed_hex(at) + "[" + std::to_string(layout.size - at) + "];");
        out.push_back(std::string(far16 ? "_Packed " : "") + "struct " + name + " { " + text::join(body, " ") + " };");
    }
    return out;
}

std::optional<std::pair<std::string, std::string>> parse_ram_name(std::string_view name) {
    std::size_t letters = 0;
    while (letters < name.size() && name[letters] >= 'a' && name[letters] <= 'z') ++letters;
    const std::string_view rest = name.substr(letters);
    if (rest.size() != 11 ||   // (no letter before it: bytes of no known type, `&Ram01d37c00`. OS2)
        rest.substr(0, 3) != "Ram") return std::nullopt;
    for (const char c : rest.substr(3))
        if (!ct_is_hex_digit(c)) return std::nullopt;
    return std::make_pair(std::string(name.substr(0, letters)), std::string(rest.substr(3)));
}

namespace {
bool variable_word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
// Each word of a text (outside strings and comments) given to `f`, which answers with what takes its place; it may move `end` past what goes with the word.
template <class F> std::string with_words(std::string_view text, const F& f) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        if (text.substr(i, 2) == "/*") {   // (`the original's frame`: no beginning of a character)
            const std::size_t end = text.find("*/", i + 2), next = end == std::string_view::npos ? text.size() : end + 2;
            out += text.substr(i, next - i);
            i = next;
        } else if (text[i] == '"' || text[i] == '\'') {
            const std::size_t from = i;
            for (++i; i < text.size() && text[i] != text[from]; ++i)
                if (text[i] == '\\') ++i;
            i = std::min(i + 1, text.size());
            out += text.substr(from, i - from);
        } else if (variable_word(text[i])) {
            std::size_t end = i;
            while (end < text.size() && variable_word(text[end])) ++end;
            const std::string_view word = text.substr(i, end - i);
            out += f(word, i, end);
            i = end;
        } else {
            out += text[i++];
        }
    }
    return out;
}
constexpr std::string_view kNoCode = " (code)0x0";   // (what a byte of another module is compared with)
}  // namespace

std::vector<std::string> ImportedVariables::declarations() const {
    std::vector<std::string> out;
    for (const std::string& n : names) out.push_back("extern __declspec(dllimport) " + by_size(bytes.at(n)) + " " + n + (arrays.contains(n) ? "[];" : ";"));
    return out;
}

std::string ImportedVariables::placed(const std::string& macro, std::span<const std::string> places) const {
    const std::size_t at = macro.rfind(")0x");
    if (names.empty() || at == std::string::npos || !macro.ends_with(")")) return macro;
    const std::optional<Va> address = text::parse_int<Va>(std::string_view(macro).substr(at + 3, macro.size() - at - 4), 16);
    if (!address || *address < describe::kImportPlaces) return macro;
    const std::size_t i = static_cast<std::size_t>((*address - describe::kImportPlaces) / describe::kImportStride);
    if (i >= places.size() || !names.contains(places[i])) return macro;
    return macro.substr(0, at + 1) + std::format("((char *)&{} + {}))", places[i], (*address - describe::kImportPlaces) % describe::kImportStride);
}

std::string ImportedVariables::named(std::string_view text) const {
    if (names.empty()) return std::string(text);
    return with_words(text, [&](std::string_view word, std::size_t at, std::size_t& end) {
        if (word.starts_with("_") && names.contains(std::string(word.substr(1)))) return std::string(word.substr(1));
        std::string name(word);
        if (!names.contains(name) || arrays.contains(name)) return name;
        const std::string value = bytes.at(name) == 1 || (at > 0 && text[at - 1] == '&') ? name : "(char)" + name;
        for (const std::string_view compared : {" ==", " !="})
            if (text.substr(end).starts_with(std::string(compared) + std::string(kNoCode))) {
                end += compared.size() + kNoCode.size();
                return value + std::string(compared) + " 0";
            }
        return value;
    });
}

ImportedVariables imported_variables(std::span<const std::string> places, const std::set<std::string>& names, const std::set<std::string>& not_these,
                                     const std::map<Va, std::set<std::int64_t>>& sizes, std::span<const std::string* const> texts) {
    ImportedVariables out;
    std::map<std::string, std::size_t> place;
    for (std::size_t i = 0; i < places.size(); ++i) place.emplace(places[i], i);
    const auto add = [&](std::size_t i, std::int64_t bytes) {
        const std::string& name = places[i];
        if (not_these.contains(name) || !out.names.insert(name).second) return;
        const auto known = sizes.find(describe::kImportPlaces + static_cast<Va>(i) * describe::kImportStride);
        if (known != sizes.end())
            for (const std::int64_t n : known->second)
                if (n == 1 || n == 2 || n == 4 || n == 8) bytes = known->second.size() == 1 ? n : std::max(bytes, n);
        out.bytes[name] = bytes;
    };
    for (const std::string& n : names) {
        if (n.starts_with("_") && !place.contains(n) && !not_these.contains(n))
            if (const auto i = place.find(n.substr(1)); i != place.end()) add(i->second, 4);
        if (const auto ram = parse_ram_name(n)) {
            const Va at = text::parse_int<Va>(ram->second, 16).value_or(0);
            if (at >= describe::kImportPlaces && static_cast<std::size_t>((at - describe::kImportPlaces) / describe::kImportStride) < places.size()) add(static_cast<std::size_t>((at - describe::kImportPlaces) / describe::kImportStride), 4);
        }
    }
    // (a byte read by a cast, `(char)KeNumberProcessors`; the address of a table worked with, `_sys_errlist + i * 4`: a program's use of an import of its own)
    for (const std::string* text : texts)
        with_words(*text, [&](std::string_view word, std::size_t at, std::size_t& end) {
            const auto i = place.find(std::string(word));
            if (i == place.end() || not_these.contains(i->first)) return std::string(word);
            const std::string_view before = std::string_view(*text).substr(0, at), after = std::string_view(*text).substr(end);
            // (or compared with a byte: `KeNumberProcessors == (uint1)0x1`, NBF's only use of it)
            const bool beside_a_byte = [&] {
                for (const std::string_view with : {" == (code)", " != (code)", " == (uint1)", " != (uint1)", " == (char)", " != (char)"})
                    if (after.starts_with(with)) return true;
                return false;
            }();
            if ((before.ends_with("(char)") && !after.starts_with("(")) || beside_a_byte) add(i->second, 1);
            else if (after.starts_with(" + ") && !out.names.contains(i->first)) {
                add(i->second, 1);
                out.arrays.insert(i->first);
            }
            return std::string(word);
        });
    for (const std::string* text : texts)
        for (std::size_t at = text->find(kNoCode); at != std::string::npos; at = text->find(kNoCode, at + 1)) {
            if (at < 4 || (text->compare(at - 3, 3, " ==") != 0 && text->compare(at - 3, 3, " !=") != 0)) continue;
            std::size_t from = at - 3;
            while (from > 0 && variable_word((*text)[from - 1])) --from;
            if (const auto i = place.find(text->substr(from, at - 3 - from)); i != place.end()) add(i->second, 1);
        }
    return out;
}

std::string without_stubs(std::string_view text, const std::map<std::string, std::string>& stubs) {
    if (stubs.empty()) return std::string(text);
    return with_words(text, [&](std::string_view word, std::size_t, std::size_t&) {
        const auto to = stubs.find(std::string(word));
        return to == stubs.end() ? std::string(word) : to->second;
    });
}

bool named_in(std::string_view name, std::span<const std::string* const> texts) {
    const auto of_a_word = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    for (const std::string* text : texts)
        for (std::size_t at = text->find(name); at != std::string::npos; at = text->find(name, at + 1))
            if ((at == 0 || !of_a_word((*text)[at - 1])) && (at + name.size() >= text->size() || !of_a_word((*text)[at + name.size()]))) return true;
    return false;
}

bool handed_on(std::string_view name, std::span<const std::string* const> texts) {
    bool found = false;
    for (const std::string* text : texts) {
        if (found || text->find(name) == std::string::npos) continue;
        with_words(*text, [&](std::string_view word, std::size_t at, std::size_t& end) {
            if (word == name && at > 0) {
                const std::string_view before = text::rtrim(std::string_view(*text).substr(0, at));
                const char next = end < text->size() ? (*text)[end] : ';';
                found = found || (!before.empty() && std::string_view("=,()").find(before.back()) != std::string_view::npos && std::string_view(";,)").find(next) != std::string_view::npos);
            }
            return std::string(word);
        });
    }
    return found;
}

bool called_with(std::string_view name, std::size_t count, std::span<const std::string* const> texts) {
    bool all = true;
    for (const std::string* text : texts) {
        if (!all || text->find(name) == std::string::npos) continue;
        with_words(*text, [&](std::string_view word, std::size_t, std::size_t& end) {
            if (word != name || text->compare(end, 1, "(") != 0) return std::string(word);
            std::size_t depth = 1, commas = 0;
            bool any = false;
            for (std::size_t i = end + 1; i < text->size() && depth != 0; ++i) {
                const char c = (*text)[i];
                if (c == '"' || c == '\'') {   // (to the end of the text or the character)
                    while (++i < text->size() && (*text)[i] != c)
                        if ((*text)[i] == '\\') ++i;
                    any = true;
                } else if (c == '(') ++depth;
                else if (c == ')') --depth;
                else if (c == ',' && depth == 1) ++commas;
                any = any || (depth != 0 && std::isspace(static_cast<unsigned char>(c)) == 0);
            }
            all = all && (any ? commas + 1 : 0) == count;
            return std::string(word);
        });
    }
    return all;
}

std::vector<bool> fractions_taken(std::string_view heading) {
    const std::size_t open = heading.find('('), close = heading.rfind(')');
    if (open == std::string_view::npos || close == std::string_view::npos || close < open || heading.substr(open).find("float4 ") == std::string_view::npos) return {};
    std::vector<bool> out;
    for (const std::string_view p : text::split(heading.substr(open + 1, close - open - 1), ',')) {
        if (p.find('(') != std::string_view::npos) return {};   // (a parameter that is a function's address)
        const std::string_view one = text::trim(p);
        out.push_back(one.starts_with("float4 ") && one.find('*') == std::string_view::npos);
    }
    return std::ranges::find(out, true) == out.end() ? std::vector<bool>() : out;
}

std::string with_fractions_kept_in_pointers(std::string text, const std::map<std::string, std::vector<bool>, std::less<>>& fractions) {
    if (fractions.empty()) return text;
    // (a variable of the function, by itself or in the structure of its frame)
    const auto pointer = [&](std::string_view argument) {
        std::string_view name = argument.starts_with("_f.") ? argument.substr(3) : argument;
        if (name.empty() || !std::ranges::all_of(name, variable_word)) return false;
        for (std::size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + 1)) {
            if (at + name.size() >= text.size() || std::string_view(";,)").find(text[at + name.size()]) == std::string_view::npos) continue;
            std::size_t star = at;
            while (star > 0 && text[star - 1] == ' ') --star;
            if (star == 0 || text[star - 1] != '*') continue;
            while (star > 0 && (text[star - 1] == '*' || text[star - 1] == ' ')) --star;
            std::size_t from = star;
            while (from > 0 && variable_word(text[from - 1])) --from;   // (`type *name;` and nothing but a beginning before it: no product)
            std::size_t before = from;
            while (before > 0 && (text[before - 1] == ' ' || text[before - 1] == '\n')) --before;
            if (from != star && (before == 0 || std::string_view(";{(,").find(text[before - 1]) != std::string_view::npos)) return true;
        }
        return false;
    };
    return with_words(text, [&](std::string_view word, std::size_t, std::size_t& end) {
        const auto takes = fractions.find(word);
        if (takes == fractions.end() || text.compare(end, 1, "(") != 0) return std::string(word);
        std::vector<std::string> arguments(1);
        std::size_t depth = 1, i = end + 1;
        for (; i < text.size() && depth != 0; ++i) {
            const char c = text[i];
            if (c == '"' || c == '\'') return std::string(word);
            if (c == '(') ++depth;
            if (c == ')' && --depth == 0) break;
            if (c == ',' && depth == 1) arguments.emplace_back();
            else arguments.back() += c;
        }
        if (depth != 0 || arguments.size() != takes->second.size()) return std::string(word);
        bool any = false;
        for (std::size_t k = 0; k < arguments.size(); ++k)
            if (takes->second[k] && pointer(text::trim(arguments[k]))) {
                arguments[k] = "*(float4 *)&" + std::string(text::trim(arguments[k]));
                any = true;
            }
        if (!any) return std::string(word);
        end = i + 1;
        return std::string(word) + "(" + text::join(arguments, ",") + ")";
    });
}

std::string helpers_used(std::span<const std::string* const> texts) {
    static constexpr std::string_view kPorts[] = {"_inp", "_inpw", "_inpd", "_outp", "_outpw", "_outpd"};
    static constexpr std::string_view kCopies[] = {"builtin_strncpy", "builtin_memcpy", "builtin_wcsncpy"}, kTables[] = {"sgdt", "sidt", "lgdt", "lidt"};
    std::set<std::string, std::less<>> ports, own_ports, copies, interrupts, tables;
    std::set<std::string, std::less<>> leaves;   // (the names the decompiler has for CPUID with one number or another)
    bool three = false, locked = false, bits = false, wide = false, limit = false, forgets = false, ends = false, clock = false, reads_msr = false, writes_msr = false;
    for (const std::string* text : texts)
        with_words(*text, [&](std::string_view word, std::size_t, std::size_t& end) {
            if (text->compare(end, 1, "(") != 0) return std::string(word);
            if (std::ranges::find(kPorts, word) != std::end(kPorts)) ports.emplace(word);
            if (std::ranges::find(kCopies, word) != std::end(kCopies)) copies.emplace(word);
            three = three || word == "codebreaker_set3";
            locked = locked || word == "LOCK" || word == "UNLOCK";
            bits = bits || word == "POPCOUNT";
            wide = wide || word == "codebreaker_part10";
            limit = limit || word == "SegmentLimit";
            forgets = forgets || word == "invlpg";
            ends = ends || word == "halt_baddata";
            clock = clock || word == "rdtsc";
            reads_msr = reads_msr || word == "rdmsr";
            writes_msr = writes_msr || word == "wrmsr";
            if (std::ranges::find(kTables, word) != std::end(kTables)) tables.emplace(word);
            if (word == "cpuid" || (word.starts_with("cpuid_") && word.ends_with("_info"))) leaves.emplace(word);
            if (word == "swi")
                if (const std::size_t close = text->find(')', end); close != std::string::npos && close - end < 8) interrupts.insert(text->substr(end + 1, close - end - 1));
            return std::string(word);
        });
    std::string out;
    // (not one the module itself is: MSVCRT40's own _outp, declared twice, and no header that compiles)
    for (const std::string* text : texts)
        if (const std::string own = defined_port(*text); !own.empty()) own_ports.insert(own);
    if (std::ranges::any_of(ports, [&](const std::string& p) { return !own_ports.contains(p); })) {
        struct Port { std::string_view name, ours, microsofts; };
        static constexpr Port kDeclared[] = {
            {"_inp", "uint1 _inp(uint2 port);\n#pragma aux _inp = 0xEC parm [dx] value [al];\n", "int __cdecl _inp(unsigned short port);\n"},
            {"_inpw", "uint2 _inpw(uint2 port);\n#pragma aux _inpw = 0x66 0xED parm [dx] value [ax];\n", "unsigned short __cdecl _inpw(unsigned short port);\n"},
            {"_inpd", "uint4 _inpd(uint2 port);\n#pragma aux _inpd = 0xED parm [dx] value [eax];\n", "unsigned long __cdecl _inpd(unsigned short port);\n"},
            {"_outp", "void _outp(uint2 port, uint1 value);\n#pragma aux _outp = 0xEE parm [dx] [al];\n", "int __cdecl _outp(unsigned short port, int value);\n"},
            {"_outpw", "void _outpw(uint2 port, uint2 value);\n#pragma aux _outpw = 0x66 0xEF parm [dx] [ax];\n",
             "unsigned short __cdecl _outpw(unsigned short port, unsigned short value);\n"},
            {"_outpd", "void _outpd(uint2 port, uint4 value);\n#pragma aux _outpd = 0xEF parm [dx] [eax];\n", "unsigned long __cdecl _outpd(unsigned short port, unsigned long value);\n"}};
        std::string ours, microsofts, names;
        for (const Port& p : kDeclared) {
            if (own_ports.contains(p.name)) continue;
            ours += p.ours;
            microsofts += p.microsofts;
            names += (names.empty() ? "" : ", ") + std::string(p.name);
        }
        out += "#ifdef __WATCOMC__\n" + ours + "#else\n" + microsofts + "#pragma intrinsic(" + names + ")\n#endif\n";
    }
    if (!interrupts.empty()) out += "#define swi(n) swi_##n\n";
    if (three) out += "static void codebreaker_set3(void *to, uint4 v) { uint1 *t = (uint1 *)to; t[0] = (uint1)v; t[1] = (uint1)(v >> 8); t[2] = (uint1)(v >> 16); }\n";
    // (the processor's own number of 80 bits, in memory: the exponent is at its 8th byte. Microsoft's C has no type for it.)
    if (wide)
        out += "static uint4 codebreaker_part10(float8 value, int4 at)\n{\n  uint4 place[3];\n  place[2] = 0;\n#if defined(__GNUC__) && !defined(_MSC_VER)\n  __asm__ __volatile__(\"fldl %1\\n\\tfstpt %0\" : \"=m\"(place) : \"m\"(value));\n"
               "#else\n  __asm {\n    fld value\n    fstp tbyte ptr place\n  }\n#endif\n  return place[at / 4];\n}\n";
    if (bits) out += "static int4 codebreaker_popcount(uint4 v) { int4 n = 0; for (; v != 0; v &= v - 1) ++n; return n; }\n#define POPCOUNT(v) codebreaker_popcount(v)\n";
    if (!leaves.empty()) {   // (EAX, EBX, EDX, ECX, in that order, as the decompiler reads them; its bytes, for a compiler older than the instruction)
        out += "static uint4 *codebreaker_cpuid(uint4 leaf)\n{\n  static uint4 r[4];\n  uint4 a, b, c, d;\n#if defined(__GNUC__) && !defined(_MSC_VER)\n"
               "  __asm__(\"cpuid\" : \"=a\"(a), \"=b\"(b), \"=c\"(c), \"=d\"(d) : \"a\"(leaf), \"c\"(0));\n#else\n"
               "  __asm {\n    push ebx\n    mov eax, leaf\n    xor ecx, ecx\n    _emit 0x0F\n    _emit 0xA2\n    mov a, eax\n    mov b, ebx\n    mov c, ecx\n    mov d, edx\n    pop ebx\n  }\n#endif\n"
               "  r[0] = a; r[1] = b; r[2] = d; r[3] = c;\n  return r;\n}\n";
        for (const std::string& name : leaves) out += "#define " + name + "(leaf) codebreaker_cpuid(leaf)\n";
    }
    // (LSL: how long the segment of a selector is; 0 for one that is none)
    if (limit)
        out += "static uint4 codebreaker_segment_limit(uint4 selector)\n{\n  uint4 limit;\n#if defined(__GNUC__) && !defined(_MSC_VER)\n  __asm__(\"xorl %0, %0\\n\\tlsll %1, %0\" : \"=&r\"(limit) : \"r\"(selector));\n#else\n"
               "  __asm {\n    mov ecx, selector\n    xor eax, eax\n    lsl eax, ecx\n    mov limit, eax\n  }\n#endif\n  return limit;\n}\n#define SegmentLimit(s) codebreaker_segment_limit(s)\n";
    // (the processor forgets what it kept of a page's address: INVLPG, the 486's, by its bytes)
    if (forgets)
        out += "static void codebreaker_invlpg(uint4 place)\n{\n#if defined(__GNUC__) && !defined(_MSC_VER)\n  __asm__ __volatile__(\"invlpg (%0)\" : : \"r\"(place) : \"memory\");\n#else\n"
               "  __asm {\n    mov eax, place\n    _emit 0x0F\n    _emit 0x01\n    _emit 0x38\n  }\n#endif\n}\n#define invlpg(p) codebreaker_invlpg((uint4)(p))\n";
    // (code that runs into bytes that are no instruction: the processor stops there. NTOSKRNL asks a 386 for its version by such)
    if (ends)
        out += "static void codebreaker_halt(void)\n{\n#if defined(__GNUC__) && !defined(_MSC_VER)\n  __asm__ __volatile__(\"int3\");\n#else\n  __asm int 3\n#endif\n}\n"
               "#define halt_baddata() codebreaker_halt()\n";
    // (the Pentium's: their bytes, for a compiler older than the instructions)
    if (clock)
        out += "static uint8 codebreaker_rdtsc(void)\n{\n  uint4 lower, upper;\n#if defined(__GNUC__) && !defined(_MSC_VER)\n  __asm__ __volatile__(\"rdtsc\" : \"=a\"(lower), \"=d\"(upper));\n#else\n"
               "  __asm {\n    _emit 0x0F\n    _emit 0x31\n    mov lower, eax\n    mov upper, edx\n  }\n#endif\n  return (uint8)upper << 32 | lower;\n}\n#define rdtsc() codebreaker_rdtsc()\n";
    if (reads_msr)
        out += "static uint8 codebreaker_rdmsr(uint4 number)\n{\n  uint4 lower, upper;\n#if defined(__GNUC__) && !defined(_MSC_VER)\n  __asm__ __volatile__(\"rdmsr\" : \"=a\"(lower), \"=d\"(upper) : \"c\"(number));\n#else\n"
               "  __asm {\n    mov ecx, number\n    _emit 0x0F\n    _emit 0x32\n    mov lower, eax\n    mov upper, edx\n  }\n#endif\n  return (uint8)upper << 32 | lower;\n}\n#define rdmsr(n) codebreaker_rdmsr(n)\n";
    if (writes_msr)
        out += "static void codebreaker_wrmsr(uint4 number, uint8 value)\n{\n  uint4 lower = (uint4)value, upper = (uint4)(value >> 32);\n#if defined(__GNUC__) && !defined(_MSC_VER)\n  __asm__ __volatile__(\"wrmsr\" : : \"a\"(lower), \"d\"(upper), \"c\"(number));\n#else\n"
               "  __asm {\n    mov ecx, number\n    mov eax, lower\n    mov edx, upper\n    _emit 0x0F\n    _emit 0x30\n  }\n#endif\n}\n#define wrmsr(n, v) codebreaker_wrmsr(n, v)\n";
    // (the processor's tables of segments and of interrupts: six bytes, how long the table is and where it is. Every HAL of Windows NT 4 reads the second.)
    for (const std::string& name : tables) {
        const bool stores = name[0] == 's';
        out += stores ? "static uint8 codebreaker_" + name + "(void)\n{\n  uint2 place[4];\n  place[3] = 0;\n" : "static void codebreaker_" + name + "(uint8 place)\n{\n";
        out += "#if defined(__GNUC__) && !defined(_MSC_VER)\n  __asm__ __volatile__(\"" + name + (stores ? " %0\" : \"=m\"(place)" : " %0\" : : \"m\"(place)") + ");\n#else\n"
               "  __asm { " + name + " fword ptr place }\n#endif\n" + (stores ? "  return *(uint8 *)place;\n}\n" : "}\n");
        out += stores ? "#define " + name + "() codebreaker_" + name + "()\n" : "#define " + name + "(v) codebreaker_" + name + "(v)\n";
    }
    // (most often an XCHG with memory, which locks without the prefix. The value is right; that it was one instruction is lost, so a rebuilt module keeps the original's code there.)
    if (locked)
        out += "/* LOCK() to UNLOCK(): one instruction in the original, which no other processor comes between (XCHG with memory, or a LOCK prefix). Here it may be several. */\n"
               "#ifndef LOCK\n#define LOCK()\n#define UNLOCK()\n#endif\n";
    for (const std::string& n : interrupts) out += "static int4 swi_" + n + "(void) { __asm int " + n + " }\n";
    for (const std::string& name : copies) {
        const std::string of = name == "builtin_wcsncpy" ? "uint2" : "uint1";
        out += "static void " + name + "(void *to, const void *from, int4 n) { " + of + " *t = (" + of + " *)to; const " + of + " *f = (const " + of + " *)from; while (n-- > 0) *t++ = *f++; }\n";
    }
    return out;
}

namespace {
// Where `heading` stands in the text, its lines broken wherever the printer broke them. -> where it begins and ends
std::optional<std::pair<std::size_t, std::size_t>> heading_in(std::string_view text, std::string_view heading) {
    const auto space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
    if (heading.empty() || space(heading[0])) return std::nullopt;
    for (std::size_t from = text.find(heading[0]); from != std::string_view::npos; from = text.find(heading[0], from + 1)) {
        if (from != 0 && text[from - 1] != '\n') continue;   // (a definition begins its line)
        std::size_t at = from, in = 0;
        for (;;) {
            while (at < text.size() && space(text[at])) ++at;
            while (in < heading.size() && space(heading[in])) ++in;
            if (in == heading.size() || at == text.size() || text[at] != heading[in]) break;
            ++at, ++in;
        }
        if (in != heading.size()) continue;
        while (at > from && space(text[at - 1])) --at;
        return std::make_pair(from, at);
    }
    return std::nullopt;
}
}  // namespace

// The arguments of the call whose `(` is at `open`: how many, and where its `)` is.
static std::pair<std::size_t, std::size_t> arguments_at(std::string_view text, std::size_t open) {
    std::size_t count = 0, deep = 0;
    char quote = 0;
    for (std::size_t i = open; i < text.size(); ++i) {
        const char c = text[i];
        if (quote != 0) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '(' || c == '[') {
            if (deep++ == 0 && i + 1 < text.size() && text[i + 1] != ')') count = 1;
        } else if (c == ')' || c == ']') {
            if (--deep == 0) return {count, i};
        } else if (c == ',' && deep == 1) {
            ++count;
        }
    }
    return {count, std::string_view::npos};
}

std::string with_all_arguments(std::string text, const std::map<std::string, std::size_t, std::less<>>& parameters) {
    std::vector<std::pair<std::size_t, std::string>> missing;   // where, and the zeros
    with_words(text, [&](std::string_view word, std::size_t, std::size_t& end) {
        const auto known = parameters.find(word);
        if (known == parameters.end() || end >= text.size() || text[end] != '(') return std::string(word);
        const auto [count, close] = arguments_at(text, end);
        if (close == std::string_view::npos || count >= known->second) return std::string(word);
        std::string zeros;
        for (std::size_t i = count; i < known->second; ++i) zeros += i == 0 ? "0" : ",0";
        missing.emplace_back(close, std::move(zeros));
        return std::string(word);
    });
    std::ranges::sort(missing, std::greater<>{});   // (a call among the arguments of another comes after it and ends before it)
    for (const auto& [at, zeros] : missing) text.insert(at, zeros);
    return text;
}

// The low three bytes of a number, `(uint4)(unkuint3)x`: C has no type of three bytes, and with four the cast clears nothing. VIDEOPRT.SYS clears
// all but them of a local nobody set, looks at the fourth for "a device was found", and said so when none was.
static std::string with_three_bytes(std::string text) {
    static constexpr std::string_view kThree = "(unkuint3)", kWhole = "(uint4)";
    const auto space = [](char c) { return c == ' ' || c == '\n'; };
    const auto closed = [&](std::size_t at) {   // (behind what the bracket at `at` opens)
        int deep = 0;
        do {
            if (text[at] == '(' || text[at] == '[') ++deep;
            else if (text[at] == ')' || text[at] == ']') --deep;
            ++at;
        } while (deep > 0 && at < text.size());
        return at;
    };
    for (std::size_t at = 0; (at = text.find(kThree, at)) != std::string::npos; ++at) {
        std::size_t whole = at;
        while (whole > 0 && space(text[whole - 1])) --whole;
        if (whole < kWhole.size() || text.compare(whole - kWhole.size(), kWhole.size(), kWhole) != 0) continue;
        whole -= kWhole.size();
        const std::size_t from = at + kThree.size();
        std::size_t end = from;
        const auto skip = [&] { while (end < text.size() && space(text[end])) ++end; };
        for (skip(); end < text.size() && (text[end] == '*' || text[end] == '&' || text[end] == '~' || text[end] == '-'); skip()) ++end;
        while (end < text.size() && text[end] == '(') {   // (casts, or an expression in brackets)
            const std::size_t next = closed(end);
            const std::string_view inside = std::string_view(text).substr(end + 1, next - end - 2);
            const bool cast = next < text.size() && (variable_word(text[next]) || text[next] == '(' || text[next] == '*' || text[next] == '&') &&
                              std::ranges::all_of(inside, [](char c) { return variable_word(c) || c == ' ' || c == '*'; });
            end = next;
            if (!cast) break;
            for (; end < text.size() && (text[end] == '*' || text[end] == '&');) ++end;
        }
        while (end < text.size() && variable_word(text[end])) ++end;
        while (end < text.size()) {   // (its members, its index, its arguments)
            if (text[end] == '(' || text[end] == '[') {
                end = closed(end);
            } else if (text[end] == '.' || text.compare(end, 2, "->") == 0) {
                end += text[end] == '.' ? 1 : 2;
                while (end < text.size() && variable_word(text[end])) ++end;
            } else {
                break;
            }
        }
        text = text.substr(0, whole) + "((uint4)" + text.substr(from, end - from) + " & 0xffffff)" + text.substr(end);
        at = whole;
    }
    return text;
}

// The stack where the function began, `register0x00000010`: its return address is there and its first parameter behind it. NTBACKUP copies its arguments
// from there on as so many bytes.
static std::string with_the_stack_at_entry(std::string text) {
    static constexpr std::string_view kStack = "register0x00000010";
    if (text.find(kStack) == std::string::npos) return text;
    const std::size_t body = text.find("\n{"), said = body == std::string::npos ? body : text.rfind("*/", body);   // (a comment may stand before its heading)
    const std::size_t open = text.find('(', said == std::string::npos ? 0 : said);
    if (body == std::string::npos || open == std::string::npos || open > body) return text;
    const std::size_t last = text.find_first_of(",)", open);
    std::size_t from = last;
    while (from > open + 1 && variable_word(text[from - 1])) --from;
    const std::string first = text.substr(from, last - from);
    if (first.empty() || first == "void" || text[last - 1] == '(') return text;
    if (Regex(R"(register0x00000010\s*=[^=])").search(text)) return text;   // (it is moved)
    return text::replace_all(text, kStack, "((int4)&" + first + " - 4)");
}

std::string with_numbers_as_structures(std::string text, const std::set<std::string, std::less<>>& wide) {
    static constexpr std::string_view kCast = " = (s_";
    if (wide.empty()) return text;
    for (std::size_t at = 0; (at = text.find(kCast, at)) != std::string::npos; ++at) {
        std::size_t close = at + 4;
        while (close < text.size() && variable_word(text[close])) ++close;
        const std::size_t name = text.find_first_not_of(" \n", close + 1);
        if (close >= text.size() || text[close] != ')' || name == std::string::npos) continue;
        std::size_t end = name;
        while (end < text.size() && variable_word(text[end])) ++end;
        const std::size_t open = text.find_first_not_of(" \n", end);
        if (open == std::string::npos || text[open] != '(' || !wide.contains(std::string_view(text).substr(name, end - name))) continue;
        const std::size_t from = text.find_first_not_of(' ', text.rfind('\n', at) + 1);   // (a statement: what it is given to begins the line)
        if (from >= at || !std::ranges::all_of(text.substr(from, at - from), [](char c) { return variable_word(c) || c == '.'; })) continue;
        text = text.substr(0, from) + "*(int8 *)&" + text.substr(from, at - from) + " = " + text.substr(name);
    }
    return text;
}

std::string with_shallow_blocks(std::string text) {
    constexpr std::size_t kDeep = 32;
    struct Block {
        std::size_t open = 0, close = 0, condition = 0, if_at = std::string::npos;   // `if_at`: of an `if` with no `else` before or behind it; `condition`: its `(`
        int parent = -1;
        std::size_t depth = 0;
    };
    const auto past_space = [&](std::size_t at) { return std::min(text.find_first_not_of(" \n", at), text.size()); };
    std::vector<Block> blocks;
    std::size_t deepest = 0;
    {
        std::vector<std::size_t> open, rounds;   // (the blocks, and the brackets, that are open)
        std::size_t round_from = 0, round_to = 0;
        for (std::size_t at = 0; at < text.size(); ++at) {
            const char c = text[at];
            if (c == '"' || c == '\'') {
                while (++at < text.size() && text[at] != c)
                    if (text[at] == '\\') ++at;
            } else if (c == '/' && text.compare(at, 2, "/*") == 0) {
                at = std::min(text.find("*/", at), text.size());
            } else if (c == '(') {
                rounds.push_back(at);
            } else if (c == ')' && !rounds.empty()) {
                round_from = rounds.back(), round_to = at;
                rounds.pop_back();
            } else if (c == '{') {
                Block b;
                b.open = at;
                b.parent = open.empty() ? -1 : static_cast<int>(open.back());
                b.depth = open.size();
                deepest = std::max(deepest, b.depth);
                if (round_to != 0 && past_space(round_to + 1) == at) {
                    const std::size_t word = text.find_last_not_of(" \n", round_from - 1);
                    if (word != std::string::npos && word >= 3 && text.compare(word - 1, 2, "if") == 0 && !variable_word(text[word - 2])) {
                        const std::size_t before = text.find_last_not_of(" \n", word - 2);
                        if (before != std::string::npos && (text[before] == ';' || text[before] == '{' || text[before] == '}' || text[before] == ':')) b.if_at = word - 1, b.condition = round_from;
                    }
                }
                open.push_back(blocks.size());
                blocks.push_back(b);
            } else if (c == '}' && !open.empty()) {
                Block& b = blocks[open.back()];
                b.close = at;
                if (text.compare(past_space(at + 1), 4, "else") == 0) b.if_at = std::string::npos;
                open.pop_back();
            }
        }
        if (!open.empty()) return text;
    }
    if (deepest <= kDeep) return text;
    // the label each block's end falls through to: that behind it, or its parent's when nothing but the parent's end is
    std::vector<std::string> to(blocks.size());
    std::map<std::size_t, std::string> put;      // (where a text begins, what stands there instead of one character)
    std::vector<std::pair<std::size_t, std::size_t>> gone;
    for (std::size_t i = 0; i < blocks.size(); ++i) {   // (a parent comes before its blocks)
        const Block& b = blocks[i];
        if (b.if_at == std::string::npos) continue;
        const std::size_t next = past_space(b.close + 1);
        std::size_t end = next;
        while (end < text.size() && variable_word(text[end])) ++end;
        if (end > next && end < text.size() && text[end] == ':' && text.compare(next, end - next, "default") != 0) to[i] = text.substr(next, end - next);
        else if (next < text.size() && text[next] == '}' && b.parent >= 0 && blocks[static_cast<std::size_t>(b.parent)].close == next) to[i] = to[static_cast<std::size_t>(b.parent)];
        if (to[i].empty()) continue;
        put.emplace(b.condition, "(!(");
        put.emplace(b.open, "goto " + to[i] + ";");
        gone.emplace_back(b.open, b.close);
        put.emplace(b.close, "");
        const std::size_t last = text.find_last_not_of(" \n", b.open - 1);   // (the condition's closing bracket)
        put.emplace(last, "))");
    }
    if (gone.empty()) return text;
    std::string out;
    std::size_t from = 0;
    for (const auto& [at, what] : put) {
        out.append(text, from, at - from).append(what);
        from = at + 1;
    }
    out.append(text, from, std::string::npos);
    // each line as far in as the blocks that are left have it, and none empty where a block ended
    std::string shallow;
    std::size_t less = 0, was = 0;
    std::sort(gone.begin(), gone.end());
    std::vector<std::size_t> opened, closed;
    for (const auto& [o, c] : gone) opened.push_back(o), closed.push_back(c);
    std::sort(closed.begin(), closed.end());
    std::size_t next_open = 0, next_close = 0;
    for (const std::string_view line : text::split(out, '\n')) {
        const std::size_t line_end = text.find('\n', was);
        while (next_close < closed.size() && closed[next_close] < std::min(line_end, text.size())) ++next_close, --less;
        const std::size_t space = std::min(line.find_first_not_of(' '), line.size());
        const bool ended = space == line.size() && !line.empty();
        if (!ended) {
            shallow.append(line.substr(std::min(space, 2 * less)));
            if (line_end != std::string::npos) shallow += '\n';
        }
        while (next_open < opened.size() && opened[next_open] < std::min(line_end, text.size())) ++next_open, ++less;
        was = line_end == std::string::npos ? text.size() : line_end + 1;
    }
    return shallow;
}

std::string with_parts_of_wide_numbers(std::string text) {
    text = with_the_stack_at_entry(std::move(text));
    static constexpr std::string_view kWide = "(unkuint10)", kBits = "(BADTYPE)";
    // where what a cast is of ends: casts, a name, and its members, its index or its arguments
    const auto end_of = [&](std::size_t at) -> std::optional<std::size_t> {
        while (at < text.size() && text[at] == '(') {
            const std::size_t close = text.find(')', at);
            if (close == std::string::npos || !std::ranges::all_of(text.substr(at + 1, close - at - 1), [](char c) { return variable_word(c) || c == ' ' || c == '*'; })) return std::nullopt;
            at = close + 1;
        }
        const std::size_t name = at;
        while (at < text.size() && variable_word(text[at])) ++at;
        if (at == name || (text[name] >= '0' && text[name] <= '9')) return std::nullopt;
        while (at < text.size()) {
            if (text[at] == '(' || text[at] == '[') {
                int deep = 0;
                do {
                    if (text[at] == '(' || text[at] == '[') ++deep;
                    else if (text[at] == ')' || text[at] == ']') --deep;
                    ++at;
                } while (deep > 0 && at < text.size());
            } else if (text[at] == '.' || text.compare(at, 2, "->") == 0) {
                at += text[at] == '.' ? 1 : 2;
                while (at < text.size() && variable_word(text[at])) ++at;
            } else {
                break;
            }
        }
        return at;
    };
    for (std::size_t at = 0; (at = text.find(kWide, at)) != std::string::npos; ++at) {
        const std::size_t from = at + kWide.size();
        const auto end = end_of(from);
        if (!end) continue;
        for (const auto& [shift, place] : {std::pair<std::string_view, std::string_view>{" >> 0x20", ",4)"}, {" >> 0x40", ",8)"}})
            if (text.compare(*end, shift.size(), shift) == 0) {
                text = text.substr(0, at) + "codebreaker_part10(" + text.substr(from, *end - from) + std::string(place) + text.substr(*end + shift.size());
                break;
            }
    }
    // (four bytes of one: the C library's remainder, in CALC of Windows NT 4)
    static constexpr std::string_view kFour = "SUB104(";
    for (std::size_t at = 0; (at = text.find(kFour, at)) != std::string::npos; ++at)
        if (at == 0 || !variable_word(text[at - 1])) text.replace(at, kFour.size(), "codebreaker_part10(");
    for (std::size_t at = 0; (at = text.find(kBits, at)) != std::string::npos; ++at)
        if (const auto end = end_of(at + kBits.size()))
            text = text.substr(0, at) + "codebreaker_bits8(" + text.substr(at + kBits.size(), *end - at - kBits.size()) + ")" + text.substr(*end);
    text = with_three_bytes(std::move(text));
    // (the processor makes no double of an unsigned number of 64 bits: such a cast is of a double's own eight bytes, kept in a local of bytes)
    static constexpr std::string_view kCounted = "(float8)(*(uint8 *)";
    if (text.find(kCounted) != std::string::npos) {
        text = text::replace_all(text, kCounted, "(*(float8 *)");
        static const Regex put(R"(\(\*\(uint8 \*\)([^\n;=]*\) = -\(\*\(float8 \*\)))");
        text = put.replace_all(text, "(*(float8 *)$1");
    }
    return text;
}

std::optional<std::string> open_list(const std::string& name, const std::string& heading, std::string& text, std::span<const std::string* const> texts) {
    const std::size_t open = heading.find('(');
    const auto place = heading_in(text, heading);
    if (!has(heading, "__cdecl") || open == std::string::npos || !heading.ends_with(")") || !place) return std::nullopt;
    const auto [body, after] = *place;
    const std::string inside = heading.substr(open + 1, heading.size() - open - 2);
    if (inside.find('(') != std::string::npos || inside.find("...") != std::string::npos) return std::nullopt;
    std::vector<std::string> parameters;
    for (std::size_t from = 0;;) {
        const std::size_t comma = inside.find(',', from);
        parameters.push_back(inside.substr(from, comma - from));
        if (comma == std::string::npos) break;
        from = comma + 1;
    }
    std::size_t fewest = parameters.size(), most = fewest;
    bool differ = false;
    for (const std::string* t : texts)
        with_words(*t, [&](std::string_view word, std::size_t at, std::size_t& end) {
            if (word != name || t->compare(end, 1, "(") != 0 || (t == &text && at < place->second)) return std::string(word);
            const std::size_t count = arguments_at(*t, end).first;
            differ = differ || count != parameters.size();
            fewest = std::min(fewest, count);
            most = std::max(most, count);
            return std::string(word);
        });
    if (!differ || fewest == 0) return std::nullopt;
    const auto name_of = [](const std::string& parameter) {
        std::size_t from = parameter.size();
        while (from > 0 && variable_word(parameter[from - 1])) --from;
        return std::make_pair(std::string(text::trim(std::string_view(parameter).substr(0, from))), parameter.substr(from));
    };
    // the first whose address is all that is used of it, with nothing said of any behind it (or is used, where a caller gives more than there are: RASDD's
    // WriteChannel reads the first by its name as well)
    std::map<std::string, std::pair<std::size_t, std::size_t>, std::less<>> uses;   // -> how often it is named, how often by its address
    with_words(std::string_view(text).substr(after), [&, after = after](std::string_view word, std::size_t at, std::size_t&) {
        auto& [all, by_address] = uses[std::string(word)];
        ++all;
        if (at > 0 && text[after + at - 1] == '&' && (at < 2 || text[after + at - 2] != '&')) ++by_address;
        return std::string(word);
    });
    std::size_t first = parameters.size();
    while (first > 0 && !uses.contains(name_of(parameters[first - 1]).second)) --first;
    if (first < 2) return std::nullopt;
    const auto [type, last] = name_of(parameters[first - 1]);
    if (const auto& [all, by_address] = uses[last]; (all != by_address && (by_address == 0 || most == parameters.size())) || fewest + 1 < first) return std::nullopt;
    const std::string before = name_of(parameters[first - 2]).second;
    std::string with = heading.substr(0, open + 1);
    for (std::size_t i = 0; i + 1 < first; ++i) with += parameters[i] + ",";
    with += "...)";
    std::string rest = with_words(std::string_view(text).substr(after), [&](std::string_view word, std::size_t, std::size_t& end) {
        if (word != last) return std::string(word);
        const std::string place = "*(" + type + " *)((int4 *)&" + before + " + 1)";
        const std::string_view behind = std::string_view(text).substr(after + end);   // (`argv->f_4`, `argv[1]` bind before the `*`)
        return behind.starts_with("->") || behind.starts_with("[") ? "(" + place + ")" : place;
    });
    text = text.substr(0, body) + with + text::replace_all(rest, "&*(", "(");
    return with;
}

bool is_underscored_ram_name(std::string_view name) { return name.size() > 1 && name[0] == '_' && parse_ram_name(name.substr(1)).has_value(); }

std::string ram_type(std::string_view prefix, std::int64_t size, bool called) {
    const std::size_t stars = prefix.find_first_not_of('p') == std::string_view::npos ? prefix.size() : prefix.find_first_not_of('p');
    std::string_view base = prefix.substr(stars);
    if (base.empty()) base = "x";
    const std::string star_text(stars, '*');
    if (stars != 0) {
        if (base[0] == 'c') return called ? "code " + star_text : "char " + star_text;
        const char* type = base[0] == 'i' ? "int4" : base[0] == 'u' ? "uint4" : base[0] == 'b' ? "bool" : base[0] == 'f' ? "float4" : "xunknown4";
        return std::string(type) + " " + star_text;
    }
    if (called) return "code *";
    if (base[0] == 'i') return "int" + std::to_string(size);
    if (base[0] == 'c') return "char";
    if (base[0] == 'f' && (size == 4 || size == 8)) return "float" + std::to_string(size);   // (as a number, `fmul qword ptr [k]` took the double's bits for a value)
    return by_size(size);
}

std::string global_type16(std::string_view prefix, std::int64_t size, std::optional<std::int64_t> elem) {
    if (prefix[0] == 'p' && prefix.size() > 1) {   // a pointer, by the decompiler's own naming (piRam: int *)
        const std::string_view body = prefix.substr(prefix.find_first_not_of('p') == std::string_view::npos ? prefix.size() : prefix.find_first_not_of('p'));
        const char first = body.empty() ? '\0' : body[0];
        std::string to = first == 'i' ? "int2" : first == 'u' ? "uint2" : first == 'c' ? "char" : first == 'b' ? "bool" : "xunknown2";
        // (px..: a pointer to an unknown of 1, 2 or 4 bytes -- the core says which; `p + 2` counts in those: USER's
        // DisableOEMLayer read [[12Eh]+4] for the original's [[12Eh]+2])
        if (elem && *elem != 0 && prefix.size() - body.size() == 1) {
            const std::string width = std::to_string(*elem);
            if (first == 'x') to = "xunknown" + width;
            else if (first == 'i') to = "int" + width;
            else if (first == 'u') to = "uint" + width;
            else if (first == 'c') to = "char";
            else if (first == 'b') to = "bool";
            else to = "xunknown" + width;
        }
        return to + " " + (size == 4 ? "__far " : "") + std::string(prefix.size() - body.size(), '*');
    }
    const bool is_signed = prefix.starts_with('i') || prefix.starts_with('c');
    if (size == 1) return is_signed ? "int1" : "uint1";
    if (size == 2) return is_signed ? "int2" : "uint2";
    if (size == 4) return is_signed ? "int4" : "uint4";
    return "uint2";
}

std::optional<std::pair<std::string, std::int64_t>> split_import_symbol(std::string_view symbol) {
    const std::size_t at = symbol.rfind('_');
    if (at == std::string_view::npos || at == 0 || at + 1 == symbol.size()) return std::nullopt;
    const auto number = text::parse_int<std::int64_t>(symbol.substr(at + 1), 10);
    if (!number || !std::all_of(symbol.begin() + at + 1, symbol.end(), [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
    return std::make_pair(std::string(symbol.substr(0, at)), *number);
}

}  // namespace internal

std::string defined_port(std::string_view text) {
    static const Regex head(R"(^(?:\s|/\*[^*]*\*/|//[^\n]*\n)*[\w \t*]*\b(_(?:inp|outp)[wd]?)\s*\([^;{]*[{;])");
    const auto m = head.search(text);
    return m ? std::string(m->group(1)) : std::string();
}

// The functions whose caller takes the arguments off, kept in or compared with a pointer to one that takes them off itself: `pcVar2 = strncmp;`.
std::string with_c_functions_as_code(std::string_view text, const std::set<std::string>& c_functions) {
    return internal::with_words(text, [&](std::string_view word, std::size_t at, std::size_t& end) {
        if (at < 3 || !c_functions.contains(std::string(word))) return std::string(word);
        const std::string_view before = text.substr(at - 2, 2), after = text.substr(end, 4);
        const bool kept = before == "= " && after.starts_with(";"), compared = after == " == " || after == " != " || ((after.starts_with(")") || after.starts_with(";")) && before == "= ");
        return (kept || compared ? "(code *)" : "") + std::string(word);
    });
}

}  // namespace cb::decompile::c_text
