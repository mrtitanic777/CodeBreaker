// cb-unity: alone
#include "build/compare/compiler_run.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <optional>
#include <random>
#include <set>
#include <utility>

#include "build/compare/compiler_compare.hpp"
#include "build/long_routines16.hpp"
#include "build/own_compiler.hpp"
#include "build/tools.hpp"
#include "core/bytes.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "core/unicorn_api.hpp"
#include "formats/omf.hpp"
#include "toolchain/microsoft_switches.hpp"
#include "toolchain/x86asm/x86asm.hpp"

namespace cb::build::compare {

namespace {

struct Variable {
    std::string name;
    std::string_view type;
};

constexpr std::string_view kGlobals =
    "struct S { int a; char b; unsigned char c; long d; struct S *next; };\n"
    "int g0 = 3, g1 = -7;\nunsigned u0 = 40000U;\nchar c0 = -3;\nunsigned char b0 = 200;\nlong l0 = 100000L;\nunsigned long m0 = 0xF0001234UL;\n"
    "int ga[16] = { 1, -2, 3, -4, 5, -6, 700, 8, 9, 10 };\nchar gt[16] = \"a text of 15 by\";\nstruct S gs[4];\n"
    "int _far *fp = ga;\nchar _far *ft = gt;\n";
// (what a program with a stack segment of its own has too)
constexpr std::string_view kFarGlobals =
    "struct R { int a; long d; int b[5]; int (_far *f)(int); };\nstruct O { char t[7]; };\ntypedef int (_far *FN)(int);\n"
    "int _far h0(int a) { return a + 3; }\nint _far h1(int a) { return g0 ^ a; }\nint _far h2(struct R r, int k) { return r.a + r.b[k & 3] + (int)r.d; }\n"
    "struct R gr = { 5, 70000L, { 1, 2, 3, 4, 5 }, h0 };\nstruct O go = { \"seven.\" };\nFN gf = h1;\n";
// (what a program with strings has; each array ends with a 0 that nothing is written over)
constexpr std::string_view kStrings =
    "unsigned strlen(const char *);\nchar *strcpy(char *, const char *);\nchar *strcat(char *, const char *);\nint strcmp(const char *, const char *);\n"
    "void *memcpy(void *, const void *, unsigned);\nvoid *memset(void *, int, unsigned);\nint memcmp(const void *, const void *, unsigned);\n"
    "unsigned _far _fstrlen(const char _far *);\nchar _far * _far _fstrcpy(char _far *, const char _far *);\nchar _far * _far _fstrcat(char _far *, const char _far *);\n"
    "int _far _fstrcmp(const char _far *, const char _far *);\nvoid _far * _far _fmemcpy(void _far *, const void _far *, unsigned);\n"
    "void _far * _far _fmemset(void _far *, int, unsigned);\nint _far _fmemcmp(const void _far *, const void _far *, unsigned);\n"
    "#pragma intrinsic(strlen, strcpy, strcat, strcmp, memcpy, memset, memcmp, _fstrlen, _fstrcpy, _fstrcat, _fstrcmp, _fmemcpy, _fmemset, _fmemcmp)\n"
    "char st0[64] = \"\", st1[64] = \"one\", st2[64] = \"a longer \\377 text\";\n";
// The same functions in C, for a compiler that calls them: no library is linked.
std::string string_functions() {
    std::string out;
    for (const auto& [prefix, reach] : {std::pair<std::string_view, std::string_view>{"", ""}, {"_f", "_far "}}) {
        for (const std::string_view name : {"strlen", "strcpy", "strcat", "strcmp", "memcpy", "memset", "memcmp"}) out += std::format("#define {0}{1} own_{0}{1}\n", prefix, name);
        out += std::format("unsigned {1}{0}strlen(const char {1}*s) {{ unsigned n = 0; while (s[n]) n++; return n; }}\n"
                           "char {1}* {1}{0}strcpy(char {1}*d, const char {1}*s) {{ unsigned n = 0; while ((d[n] = s[n]) != 0) n++; return d; }}\n"
                           "char {1}* {1}{0}strcat(char {1}*d, const char {1}*s) {{ {0}strcpy(d + {0}strlen(d), s); return d; }}\n"
                           "void {1}* {1}{0}memcpy(void {1}*d, const void {1}*s, unsigned n) {{ char {1}*t = d; const char {1}*f = s; while (n--) *t++ = *f++; return d; }}\n"
                           "void {1}* {1}{0}memset(void {1}*d, int c, unsigned n) {{ char {1}*t = d; while (n--) *t++ = (char)c; return d; }}\n"
                           "int {1}{0}memcmp(const void {1}*p, const void {1}*q, unsigned n) {{ const unsigned char {1}*a = p, {1}*b = q; for (; n--; a++, b++) if (*a != *b) return *a < *b ? -1 : 1; return 0; }}\n"
                           "int {1}{0}strcmp(const char {1}*a, const char {1}*b) {{ return {0}memcmp(a, b, {0}strlen(a) + 1); }}\n",
                           prefix, reach);
    }
    return out;
}
constexpr int kTimes = 4;
constexpr std::string_view kNoEnd = "it did not end: ";

class Maker {
public:
    Maker(std::uint32_t seed, bool own_stack) : random_(drawn_by(seed)), own_stack_(own_stack), with_fastcall_(drawn_by(seed) % 3 == 0), with_stdcall_(seed >= kFirstWithStdcall), with_pragma_(seed >= kFirstWithPragma), as_decompiled_(seed >= kFirstAsDecompiled), with_array_loops_(seed >= kFirstWithArrayLoops && seed < kFirstWithStrings), with_string_loops_(seed >= kFirstWithStringLoops && seed < kFirstWithStrings), with_meetings_(seed >= kFirstWithMeetings && seed < kFirstWithStrings), with_strings_(seed >= kFirstWithStrings && seed < kFirstWithChains), with_chains_(seed >= kFirstWithChains) {}

    RandomProgram run() {
        const int functions = 3 + pick(4);
        program_.source = kGlobals;
        if (own_stack_) program_.source += kFarGlobals;
        if (with_strings_) program_.source += kStrings;
        if (with_chains_) program_.source += "int halves(int low, int high) { return low ^ (high << 3) ^ high; }\nint _far _pascal turned(int high, int low) { return low + high * 5; }\n";
        for (int i = 0; i < functions; ++i) function(i);
        std::string start = "void _far start(void) {\n    gs[0].next = &gs[1]; gs[1].next = &gs[2]; gs[2].next = &gs[3]; gs[3].next = &gs[0];\n";
        std::size_t n = 0;
        const auto keep = [&](const std::string& what) {
            start += std::format("    results[{}] = (unsigned)({});\n", n++, what);
            program_.calls.push_back(what);
        };
        for (int t = 0; t < kTimes; ++t)
            for (const Made& f : made_) {
                std::string arguments;
                for (const std::string_view type : f.parameters) arguments += (arguments.empty() ? "" : ", ") + argument(type);
                const std::string call = std::format("{}({})", f.name, arguments);
                if (f.result == "long" || f.result == "unsigned long") {
                    start += std::format("    l0 = (long){};\n", call);
                    keep("l0");
                    program_.calls.back() = call;
                    keep("l0 >> 16");
                } else keep(call);
            }
        for (const std::string_view g : {"g0", "g1", "u0", "c0", "b0", "l0", "l0 >> 16", "m0", "m0 >> 16"}) keep(std::string(g));
        for (int i = 0; i < 16; ++i) keep(std::format("ga[{}]", i));
        for (int i = 0; i < 16; ++i) keep(std::format("gt[{}]", i));
        for (int i = 0; i < 4; ++i)
            for (const std::string_view m : {"a", "b", "c", "d", "d >> 16"}) keep(std::format("gs[{}].{}", i, m));
        if (own_stack_) {
            for (const std::string_view g : {"gr.a", "gr.d", "gr.d >> 16"}) keep(std::string(g));
            for (int i = 0; i < 5; ++i) keep(std::format("gr.b[{}]", i));
            for (int i = 0; i < 7; ++i) keep(std::format("go.t[{}]", i));
        }
        if (with_strings_)
            for (const std::string_view s : {"st0", "st1", "st2"})
                for (int i = 0; i < 32; ++i) keep(std::format("((int *){})[{}]", s, i));
        program_.source += std::format("unsigned results[{}] = {{ 1 }};\n", n) + start + "}\n";
        return std::move(program_);
    }

private:
    struct Made {
        std::string name;
        std::string_view result;
        std::vector<std::string_view> parameters;
    };

    // The names of the variables a far pointer's halves are in, and what it points to.
    struct Halves {
        std::string offset, segment;
        std::string_view of;
        int size;
    };

    int number_in(int n) { return static_cast<int>((random_() >> 8) % static_cast<std::uint32_t>(n)); }
    int pick(int n) { return static_cast<int>(random_() % static_cast<std::uint32_t>(n)); }
    template <class T, std::size_t N>
    const T& one_of(const T (&a)[N]) {
        return a[pick(static_cast<int>(N))];
    }
    std::string number() {
        static constexpr std::string_view kNumbers[] = {"0", "1", "2", "3", "5", "7", "8", "10", "15", "16", "48", "100", "127", "128", "255", "256", "1000", "4096", "32767", "-1", "-2", "-100", "0x8000", "0xFF00", "0x0F"};
        return std::string(one_of(kNumbers));
    }
    static constexpr std::string_view kDivisors[] = {"2", "3", "7", "10", "16", "100", "4096", "60000U", "65536L", "100000L", "-3", "-70000L"};
    std::string argument(std::string_view type) {
        if (type == "int *") return pick(2) ? "ga" : "ga + 4";
        if (type == "char *") return "gt";
        if (type == "struct S *") return pick(2) ? "gs" : "gs + 2";
        if (type == "int _far *") return "(int _far *)ga";
        if (type == "char _far *") return "(char _far *)gt";
        if (type == "struct R _far *") return "(struct R _far *)&gr";
        if (type == "FN") return pick(2) ? "h0" : "h1";
        if (type == "long" || type == "unsigned long") return pick(2) ? number() : "123456L";
        return std::format("({}){}", type, number());
    }

    static bool is_long(std::string_view type) { return type.ends_with("long"); }
    static bool is_pointer(std::string_view type) { return type.ends_with("*"); }

    // Something a value can be stored in, of a type that is no pointer.
    std::string place() {
        std::vector<std::string> all{"g0", "g1", "u0", "c0", "b0", "l0", "m0", "gs[1].a", "gs[2].b", "gs[1].d"};
        for (int again = 0; again < 3; ++again)
            for (const Variable& v : variables_) {
                if (!is_pointer(v.type)) all.push_back(v.name);
                else if (v.type == "struct S *") {
                    for (const std::string_view m : {"a", "b", "c", "d", "next->a"}) all.push_back(v.name + "->" + std::string(m));
                } else {
                    all.push_back("*" + v.name);
                    all.push_back(std::format("{}[{}]", v.name, pick(4)));
                }
            }
        all.push_back(std::format("ga[({}) & 15]", simple()));
        all.push_back(std::format("gt[({}) & 15]", simple()));
        all.push_back(std::format("fp[({}) & 7]", simple()));
        all.push_back(std::format("ft[{}]", pick(8)));
        for (const std::string_view a : arrays_) all.push_back(std::format("{}[({}) & 3]", a, simple()));
        if (has_record_)
            for (const std::string_view m : {"a", "b", "c", "d", "next->a"}) all.push_back("s0." + std::string(m));
        if (own_stack_)
            for (const std::string& r : records_) {
                for (const std::string_view m : {"a", "d", "b[4]"}) all.push_back(r + std::string(m));
                all.push_back(std::format("{}b[({}) & 3]", r, simple()));
            }
        for (const Halves& h : halves_)
            for (int again = 0; again < 3; ++again) all.push_back(std::format("(*({} _far *)(((unsigned long){} << 16) | (unsigned)({} + {})))", h.of, h.segment, h.offset, pick(4) * h.size));
        return all[static_cast<std::size_t>(pick(static_cast<int>(all.size())))];
    }
    std::string simple() {
        std::vector<std::string> all{number()};
        for (const Variable& v : variables_)
            if (!is_pointer(v.type) && !is_long(v.type)) all.push_back(v.name);
        for (const std::string& c : counters_) all.push_back(c);
        return all[static_cast<std::size_t>(pick(static_cast<int>(all.size())))];
    }
    std::string value(int depth) {
        if (depth <= 0 || pick(5) == 0) return pick(4) == 0 ? number() : pick(3) == 0 ? simple() : place();
        const auto a = [&] { return value(depth - 1); };
        switch (pick(25)) {
        case 0: case 1: case 2: return std::format("({} + {})", a(), a());
        case 3: case 4: return std::format("({} - {})", a(), a());
        case 5: return std::format("((int){} * {})", a(), number_or_int(depth));
        case 6: return std::format("({} & {})", a(), a());
        case 7: return std::format("({} | {})", a(), a());
        case 8: return std::format("({} ^ {})", a(), a());
        case 9: return std::format("({} << {})", a(), pick(3) ? std::to_string(pick(9)) : std::format("({} & 7)", simple()));
        case 10: return std::format("({} >> {})", a(), pick(3) ? std::to_string(pick(9)) : std::format("({} & 7)", simple()));
        case 11: return std::format("((int){} / {})", a(), 1 + pick(17));
        case 12: return std::format("((unsigned){} % (({} & 15) + 1))", a(), simple());
        case 13: return std::format("({} {} {})", a(), relation(), a());
        case 14: return std::format("({} ? {} : {})", test(depth - 1), a(), a());
        case 15: return std::format("(- {})", a());
        case 16: return std::format("(~{})", a());
        case 17: return std::format("(!{})", a());
        case 18: return std::format("(({}){})", type(), a());
        case 19: return std::format("((long){} * {})", a(), a());
        case 20: return std::format("((long){} {} {})", a(), pick(2) ? "/" : "%", one_of(kDivisors));
        case 21: return std::format("((unsigned long){} {} (({} & 0x{:X}) + 1))", a(), pick(2) ? "/" : "%", a(), 255 << pick(17));
        case 22: return std::format("((long){} {} {})", a(), pick(2) ? "<<" : ">>", pick(3) ? std::to_string(pick(31)) : std::format("({} & 31)", simple()));
        case 23: return std::format("(((unsigned long)(unsigned){} << 16) | (unsigned){})", a(), a());
        default: return test(depth - 1);
        }
    }
    std::string number_or_int(int depth) { return pick(2) ? number() : "(int)" + value(depth - 1); }
    std::string_view relation() {
        static constexpr std::string_view k[] = {"==", "!=", "<", "<=", ">", ">="};
        return one_of(k);
    }
    std::string test(int depth) {
        if (as_decompiled_ && pick(3) == 0) {   // two words, each compared with 0
            const auto word = [&] { return pick(2) ? "(int)" + simple() : std::string(pick(2) ? "g0" : "gs[1].a"); };
            const std::string a = word(), b = word();
            return pick(2) ? std::format("({} == 0 && {} == 0)", a, b) : std::format("({} != 0 || {} != 0)", a, b);
        }
        switch (pick(5)) {
        case 0: return std::format("({} && {})", value(depth), value(depth));
        case 1: return std::format("({} || {})", value(depth), value(depth));
        case 2: return std::format("({} & {})", simple(), 1 << pick(15));
        default: return std::format("({} {} {})", value(depth), relation(), value(depth));
        }
    }
    std::string_view type() {
        static constexpr std::string_view k[] = {"int", "int", "int", "unsigned", "char", "unsigned char", "long", "unsigned long"};
        return one_of(k);
    }
    std::string_view parameter_type() {
        static constexpr std::string_view k[] = {"int *", "char *", "struct S *", "int _far *", "char _far *"};
        return pick(3) ? type() : one_of(k);
    }

    void line(const std::string& s) { program_.source += std::string(static_cast<std::size_t>(indent_) * 4, ' ') + s + "\n"; }
    void block(int depth) {
        ++indent_;
        const int n = 1 + pick(3);
        for (int i = 0; i < n; ++i) statement(depth);
        --indent_;
    }
    std::string counter() { return std::format("n{}", counted_++); }

    // What the decompiler writes for `rep movs` and `rep stos`: words, bytes, or words and the odd byte. The two places may lie over each other, the
    // count may be 0, and what the pointers and the count hold afterwards is asked for.
    void string_loop() {
        const std::string n = counter(), i = counter(), f = counter();
        const bool copies = pick(3) != 0;
        const int kind = pick(4);   // words, bytes, both, both with one counter
        struct Place {
            std::string moves, segment, first, held;
        };
        line("{");
        ++indent_;
        const auto place = [&](int far_by) {
            const std::string at = pick(3) ? std::string("gt") : f;
            const Place p{counter(), counter(), counter(), counter()};
            line(std::format("char _far *{} = (char _far *)({} + {});", p.held, at, far_by));
            line(std::format("unsigned {} = (unsigned)((unsigned long){} >> 16), {} = (unsigned)(unsigned long){}, {} = {};", p.segment, p.held, p.first, p.held, p.moves, p.first));
            return p;
        };
        line(std::format("char {}[16];", f));
        const Place to = place(pick(5)), from = place(pick(5));
        line(std::format("unsigned {} = {}, {};", n, pick(3) ? std::format("{} & {}", simple(), kind == 0 ? 5 : 11) : std::to_string(pick(6)), i));
        line(std::format("for ({0} = 0; {0} < 16; {0}++) {1}[{0}] = {0} * 7;", i, f));
        const int filler = pick(3) ? pick(256) : 0;
        const auto loop = [&](const std::string& count, int size) {
            const auto step = [&](const Place& p) {
                line(std::format("{} = (char _far *)(((unsigned long)(unsigned){} << 16) | (unsigned){});", p.held, p.segment, p.moves));
                line(std::format("{0} = {0} + {1};", p.moves, size));
            };
            const std::string_view of = size == 2 ? "*(unsigned _far *)" : "*";
            line(std::format("for (; {0} != 0; {0} = {0} - 1) {{", count));
            ++indent_;
            step(to);
            if (copies) step(from);
            line(std::format("{}{} = {};", of, to.held, copies ? std::format("{}{}", of, from.held) : std::to_string(size == 2 ? filler * 0x101 : filler) + "U"));
            --indent_;
            line("}");
        };
        if (kind == 1) line(std::format("{} = {};", i, n));
        else line(std::format("{} = {};", i, kind == 0 ? n : n + " >> 1"));
        loop(i, kind == 1 ? 1 : 2);
        if (kind >= 2) {
            const std::string& odd = kind == 2 ? i : n;
            line(std::format("{} = (unsigned)(({} & 1) != 0);", odd, n));
            loop(odd, 1);
        }
        if (pick(2)) line(std::format("g1 += {} - {};", to.moves, to.first));
        if (pick(2)) line(std::format("g0 += {} - {};", from.moves, from.first));
        if (pick(3) == 0) line(std::format("g1 ^= {} + {};", i, n));
        if (pick(2)) {   // ... and for `repne scasb`, of what was written there (a count that is not enough ends it, too)
            const std::string most = pick(3) ? "0xFFFF" : std::to_string(pick(6)), text = pick(2) ? to.held : from.held;
            line(std::format("{}[15] = 0; gt[15] = 0;", f));
            line(std::format("{} = {};", i, most));
            line(std::format("do {{ if ({0} == 0) break; {0} = {0} - 1; {1} = (char _far *)(((unsigned long)(unsigned){2} << 16) | (unsigned){3}); {3} = {3} + 1; }} while (*{1} != '\\0');", i, text,
                             text == to.held ? to.segment : from.segment, text == to.held ? to.first : from.first));
            line(std::format("g1 += {}{};", pick(2) ? "~" : "", i));
            if (pick(3) == 0) line(std::format("{} += {} - {};", local_, text == to.held ? to.first : from.first, text == to.held ? to.moves : from.moves));
        }
        line(std::format("{} += {}[{} & 15];", local_, f, simple()));
        --indent_;
        line("}");
    }

    // A loop over arrays, the counter in their index.
    void array_loop() {
        struct Array {
            std::string name;
            int size;   // how many may be reached
        };
        std::vector<Array> all{{"ga", 16}, {"ga", 16}, {"gt", 15}, {"fp", 16}, {"ft", 15}, {"gs[@].a", 4}, {"gs[@].d", 4}, {"gs[@].b", 4}};
        for (int again = 0; again < 3; ++again)
            for (const Variable& v : variables_) {
                if (is_pointer(v.type) && v.type != "struct S *") all.push_back({v.name, 4});   // (it may be one of a function's own arrays)
            }
        for (const std::string_view a : arrays_) all.push_back({std::string(a), 4});
        const Array to = all[static_cast<std::size_t>(pick(static_cast<int>(all.size())))], from = pick(3) ? all[static_cast<std::size_t>(pick(static_cast<int>(all.size())))] : to;
        const int room = std::min(to.size, from.size);
        const std::string n = counter(), limit = counter(), other = counter();
        const int step = room > 2 && pick(4) == 0 ? 2 : 1, first = pick(3) ? 0 : 1, most = std::max(first, room - 2 + pick(3));
        const bool down = pick(5) == 0;
        const std::string_view of = pick(4) ? "int" : "unsigned";
        const auto element = [&](const Array& a, bool further) {
            std::string index = n;
            if (further && pick(3) == 0) index = pick(2) ? std::format("({} + 1) % {}", n, room) : std::format("{} - {}", n, n);
            if (further && pick(4) == 0 && first == 1 && !down) index = n + " - 1";
            const std::size_t at = a.name.find('@');
            return at == std::string::npos ? std::format("{}[{}]", a.name, index) : a.name.substr(0, at) + index + a.name.substr(at + 1);
        };
        line("{");
        ++indent_;
        line(std::format("{} {}, {} = {};", of, n, limit, pick(3) == 0 ? std::format("({} & 15) % {} - {}", simple(), most + 1, of == "int" ? pick(2) : 0) : std::format("({} & 15) % {}", simple(), most + 1)));
        line(std::format("int {} = {};", other, pick(3) ? "0" : simple()));
        const std::string end = pick(3) ? limit : std::to_string(most);
        const std::string change = step == 1 ? n + "++" : n + " += 2";
        bool in_body = false;
        if (down) line(of == "int" && pick(2) ? std::format("for ({0} = {1}; --{0} >= 0;) {{", n, end) : std::format("for ({0} = {1}; {0}-- > 0;) {{", n, of == "unsigned" && end == limit ? limit : std::to_string(most)));
        else if (pick(4) == 0) {
            line(std::format("{0} = {1}; while ({0} {2} {3}) {{", n, first, "<", end));
            in_body = true;
        } else line(std::format("for ({0} = {1}; {0} < {2}; {3}) {{", n, first, end, change));
        ++indent_;
        for (int i = 1 + pick(3); i > 0; --i) {
            static constexpr std::string_view kChanges[] = {"+=", "-=", "&=", "|=", "^="};
            switch (pick(13)) {
            case 0: case 1: line(std::format("{} {} {};", pick(2) ? other : local_, one_of(kChanges), element(from, true))); break;
            case 2: case 3: line(std::format("{} = {};", element(to, false), number())); break;
            case 4: case 5: line(std::format("{} = {};", element(to, false), element(from, true))); break;
            case 6: line(std::format("{} {} {};", element(to, false), one_of(kChanges), pick(2) ? element(from, true) : simple())); break;
            case 7: line(std::format("{} = {};", element(to, false), n)); break;
            case 8: line(std::format("{}{};", element(to, false), pick(2) ? "++" : "--")); break;
            case 9: line(std::format("if ({} {} {}) {}++;", element(from, true), relation(), simple(), other)); break;
            case 10: line(std::format("if ({} {} {}) break;", element(from, true), relation(), number())); break;
            case 11: line(std::format("{} = {} * {};", pick(2) ? "g0" : local_, element(from, true), simple())); break;
            default: line(std::format("{} += (int)({}) + {};", other, element(from, false), pick(2) ? element(to, true) : n)); break;
            }
        }
        if (in_body) line(change + ";");
        --indent_;
        line("}");
        line(std::format("{} += {}{};", pick(2) ? "g1" : local_, other, pick(3) ? "" : " + " + n));
        --indent_;
        line("}");
    }

    // What the decompiler writes ahead of everything else: a far pointer's halves, and copies of parameters. One of the copied may change later.
    void copies() {
        const std::vector<Variable> parameters = variables_;
        const auto halve = [&](const std::string& pointer, std::string_view of) {
            const Halves h{counter(), counter(), of, of == "int" ? 2 : 1};
            line(std::format("unsigned {} = (unsigned)({}), {} = (unsigned)((unsigned long)({}) >> 16);", h.offset, pointer, h.segment, pointer));
            halves_.push_back(h);
        };
        for (const Variable& v : parameters) {
            if (v.type == "int _far *") halve(v.name, "int");
            else if (v.type == "char _far *") halve(v.name, "char");
            else if (!is_pointer(v.type) && pick(2)) {
                const std::string n = counter();
                line(std::format("{} {} = {};", v.type, n, v.name));
                if (pick(2) && !is_long(v.type)) counters_.push_back(n);   // (only read)
                else variables_.push_back({n, v.type});
            }
        }
        if (pick(3) == 0) halve("(int _far *)ga", "int");
        if (pick(3) == 0) halve("fp", "int");
    }
    void another_pointer() {
        for (const Variable& v : variables_)
            if ((v.type == "int _far *" || v.type == "char _far *") && pick(2)) line(std::format("{} = {} + {};", v.name, v.type == "int _far *" ? "(int _far *)ga" : "(char _far *)gt", pick(8)));
    }

    // Records and pointers to functions in the frame, and far pointers to both.
    void far_locals(const std::vector<Variable>& given) {
        line("struct R r0, r1; struct O o0; struct O _far *t0 = &go; struct R _far *q0; FN w0;");
        line(std::format("r0.a = {}; r0.d = {}; r0.f = {};", simple(), number(), pick(2) ? "h0" : "h1"));
        for (int i = 0; i < 5; ++i) line(std::format("r0.b[{}] = {};", i, number()));
        line(std::format("r1 = {}; o0 = {}; w0 = h0;", pick(2) ? "r0" : "gr", pick(2) ? "go" : "*t0"));
        records_ = {"r0.", "r1.", "gr.", "q0->"};
        copied_ = {"r0", "r1", "gr", "*q0"};
        called_ = {"w0", "r0.f", "r1.f", "q0->f", "gf", "h1"};
        std::vector<std::string> pointers{"(struct R _far *)&r0", "(struct R _far *)&r1", "(struct R _far *)&gr"};
        for (const Variable& v : given) {
            if (v.type == "FN") {
                called_.push_back(v.name);
                called_.push_back(v.name);
            } else {
                records_.push_back(v.name + "->");
                copied_.push_back("*" + v.name);
                called_.push_back(v.name + "->f");
                pointers.push_back(v.name);
            }
        }
        line(std::format("q0 = {};", drawn(pointers)));
        if (pick(2)) line("t0 = (struct O _far *)&o0;");
    }
    const std::string& drawn(const std::vector<std::string>& from) { return from[static_cast<std::size_t>(pick(static_cast<int>(from.size())))]; }
    void far_statement() {
        switch (pick(9)) {
        case 0: case 1: line(std::format("{} = {};", drawn(copied_), drawn(copied_))); break;
        case 2: line(std::format("{} = {};", pick(2) ? "o0" : pick(2) ? "go" : "*t0", pick(2) ? "*t0" : pick(2) ? "o0" : "go")); break;
        case 3: line(std::format("{}t[{}] = {};", pick(2) ? "o0." : "t0->", pick(7), value(1))); break;
        case 4: case 5: line(std::format("{} = {}({});", pick(2) ? "g0" : local_, drawn(called_), simple())); break;
        case 6: line(std::format("{} = {};", pick(2) ? "w0" : "r1.f", pick(2) ? "h1" : pick(2) ? "r0.f" : "gf")); break;
        case 7: line(std::format("{} = h2({}, {});", pick(2) ? "g0" : local_, drawn(copied_), simple())); break;
        default: {   // a far pointer that walks over an array of the frame
            const std::string n = counter(), p = counter();
            line(std::format("{{ int {} = {} & 3; int _far *{} = (int _far *){}.b; while ({}-- > 0) {{ {} += *{}; *{}++ ^= {}; }} }}", n, simple(), p, pick(2) ? "r0" : "gr", n, pick(2) ? "g0" : "l0", p, p, simple()));
            break;
        }
        }
    }

    // Three of the function's strings that do not overlap. `near`: all of them can be reached by a near pointer.
    struct Strings {
        std::string to, from, other;
    };
    Strings strings(bool is_near) {
        const int all = is_near && own_stack_ ? 3 : 4, a = pick(all), b = (a + 1 + pick(all - 1)) % all;
        int c = 0;
        while (c == a || c == b) ++c;
        const auto name = [&](int which) {
            static constexpr std::string_view kNames[] = {"st0", "st1", "st2", "sx"};
            if (which == pointed_ && pick(2)) return std::string(is_near ? "sp" : "sf");
            return std::string(kNames[which]);
        };
        return {name(a), name(b), name(c)};
    }
    void string_statement() {
        const bool is_near = pick(2) != 0;
        const std::string_view f = is_near ? "" : "_f";
        const auto [to, from, other] = strings(is_near);
        const std::string into = pick(2) ? "g0" : local_, count = pick(3) ? std::format("({} & 31)", simple()) : std::to_string(pick(20));
        static constexpr std::string_view kTexts[] = {"\"\"", "\"x\"", "\"four\"", "\"some more text\""};
        switch (pick(16)) {
        case 0: case 1: line(std::format("{}strcpy({}, {});", f, to, from)); break;
        case 2: line(std::format("{}strcpy({}, {});", f, to, one_of(kTexts))); break;
        case 3: case 4: line(std::format("if ({0}strlen({1}) + {0}strlen({2}) < 60) {0}strcat({1}, {2});", f, to, from)); break;
        case 5: line(std::format("if ({0}strlen({1}) < 40) {0}strcat({1}, {2});", f, to, one_of(kTexts))); break;
        case 6: line(std::format("{} = {}strlen({});", into, f, from)); break;
        case 7: line(std::format("{0} += {1}strlen({2} + ({1}strlen({2}) >> 1));", into, f, from)); break;
        case 8: line(std::format("{} {} {}strcmp({}, {});", into, pick(2) ? "=" : "^=", f, to, from)); break;
        case 9: line(std::format("if ({}strcmp({}, {}) {} 0) {} = {};", f, from, pick(2) ? to : std::string(one_of(kTexts)), relation(), place(), value(1))); break;
        case 10: line(std::format("{}memcpy({}, {}, {});", f, to, from, count)); break;
        case 11: line(std::format("{}memset({}{}, {}, {});", f, to, pick(2) ? " + 3" : "", pick(2) ? value(1) : pick(2) ? "0" : "'z'", count)); break;
        case 12: line(std::format("{} = {}memcmp({}, {}, {});", into, f, to, from, count)); break;
        case 13: line(std::format("if ({0}strlen({2}) + {0}strlen({3}) < 60) {0}strcat({0}strcpy({1}, {2}), {3});", f, to, from, other)); break;
        case 14: line(std::format("{0} = {1}strlen({1}strcpy({2}, {3}));", into, f, to, from)); break;
        default: line(std::format("{0} = {1}strcpy({2}, {3} + {1}strlen({3}) - ({1}strlen({3}) & {4}))[{5}];", into, f, to, from, pick(2) ? "3" : "1", pick(2))); break;
        }
    }

    // A long given as its two halves, or something close to it.
    void halves_statement() {
        const std::string x = pick(2) ? "l0" : simple();
        static constexpr int kBy[] = {1, 1, 1, 2, 9, 300, 0x7FFF, 0x8000, 0xFFFF};
        const int by = one_of(kBy), least = 0xFFFF - by + (pick(5) ? 0 : pick(3) - 1);
        std::string low = std::format("(int)({})", x), high = std::format("((int)({}) >> 15)", x);
        if (pick(3) == 0) {
            low = std::format("(int)({}) + {}", x, by);
            high = std::format("((int)({}) + {}) >> 15", x, by);
        } else if (pick(4) != 0) {
            low = std::format("(int)({}) + {}", x, by);
            const std::string carry = pick(2) ? std::format("({}U < (unsigned)({}))", least & 0xFFFF, x) : std::format("((unsigned)({}) > {}U)", x, least & 0xFFFF);
            high = pick(2) ? std::format("{} + (unsigned){}", high, carry) : std::format("(unsigned){} + {}", carry, high);
        }
        line(std::format("g0 {} {};", pick(2) ? "=" : "^=", pick(3) ? std::format("halves({}, {})", low, high) : std::format("turned({}, {})", high, low)));
    }

    // A comparison without sign that is added, taken off or kept: the carry of a sum, the borrow of a difference.
    void carry_statement() {
        const std::string x = pick(2) ? "l0" : simple(), y = pick(3) ? simple() : pick(2) ? "1" : "g1";
        static constexpr std::string_view kThan[] = {"<", "<", "<", ">", "<=", ">="};
        const std::string carry = pick(2) ? std::format("((unsigned)(({0}) + ({1})) < (unsigned)({0}))", x, y) : std::format("((unsigned)({}) {} (unsigned)({}))", x, one_of(kThan), y);
        const std::string sign = pick(2) ? "+" : "-";
        switch (pick(7)) {
        case 5: case 6: {   // a long difference
            const std::string borrow = pick(6) == 0 ? carry : pick(3) ? std::format("((unsigned)({}) < (unsigned)({}))", x, y) : std::format("((unsigned)({}) > (unsigned)({}))", y, x);
            const std::string high = pick(3) ? simple() : std::format("(int)({}) >> 15", x), less = pick(2) ? simple() : std::format("((int)({}) >> 15)", y);
            line(std::format("{} = ((unsigned long)(unsigned)((({}) - {}) - {}) << 16) | (unsigned)((int)({}) - (int)({}));", pick(2) ? "l0" : "m0", high, less, borrow, x, y));
            break;
        }
        case 0: line(std::format("g0 {}= {};", sign, carry)); break;
        case 1: line(std::format("l0 {}= {};", sign, carry)); break;
        case 2: line(std::format("g0 = {};", carry)); break;
        case 3: line(std::format("g0 = halves(({}) {} ({}), ({}) {} {});", x, sign, y, simple(), sign, carry)); break;
        default: line(std::format("g0 = ({}) {} {} {} ({});", simple(), sign, carry, pick(2) ? "+" : "-", simple())); break;
        }
    }

    // One value compared with one number after the other.
    void chain(int depth) {
        const std::string from = simple();
        std::string x = from, before;
        if (pick(4) != 0) {   // (mostly a value near the numbers)
            const std::string n = counter();
            static constexpr std::string_view kOf[] = {"int", "int", "unsigned", "char", "unsigned char"};
            before = std::format("{} {} = {};", one_of(kOf), n, pick(4) ? std::format("({} & 7) - {}", from, pick(3)) : from);
            x = pick(5) ? n : std::format("(char){}", n);
        }
        line("{");
        ++indent_;
        if (!before.empty()) line(before);
        static constexpr int kSteps[] = {1, 1, 1, 1, 2, 3, 40, 300};
        int value_now = pick(3) ? pick(3) : pick(2) ? -2 : 100;
        const auto next = [&] {
            const std::string text = std::to_string(value_now);
            value_now += pick(9) ? one_of(kSteps) : -one_of(kSteps);
            return text;
        };
        const auto equal = [&] {
            std::string t = std::format("{} == {}", x, next());
            while (pick(5) == 0) t += std::format(" || {} == {}", x, next());
            return t;
        };
        int open = 0;
        for (int n = 2 + pick(6); n > 0; --n) {
            switch (pick(8)) {
            case 0: case 1: case 2: case 3:   // } else { of the one before, or a test of its own after a way out
                line(std::format("if ({}) {{", equal()));
                block(depth - 1);
                if (pick(2)) {
                    line("    " + leave());
                    line("}");
                } else {
                    line("} else {");
                    ++indent_;
                    ++open;
                }
                break;
            case 4: line(std::format("if ({}) {}", equal(), leave())); break;
            case 5:
                line(std::format("if ({} != {}) {{", x, next()));
                ++indent_;
                ++open;
                break;
            case 6:
                line(std::format("if ({0} != {1} && {0} != {2}) {{", x, next(), next()));
                ++indent_;
                ++open;
                break;
            default: line(std::format("if ({}) {{", equal())); block(depth - 1); line("}"); break;   // (what changes the value may stand in it)
            }
        }
        if (pick(3)) block(depth - 1);
        while (open-- > 0) {
            --indent_;
            line("}");
            if (pick(4) == 0) statement(0);
        }
        --indent_;
        line("}");
    }

    // A way out of what stands around: of a loop, a switch or the function.
    std::string leave() {
        const int n = pick(6);
        if (n < 3 && breakable_ > 0) return "break;";
        if (n < 5 && loops_ > 0) return "continue;";
        return result_ == "void" ? "return;" : std::format("return {};", value(1));
    }
    void inner(int depth, bool loop) {
        loops_ += loop ? 1 : 0;
        ++breakable_;
        ++indent_;
        for (int n = pick(3); n >= 0; --n) statement(depth);
        --indent_;
        --breakable_;
        loops_ -= loop ? 1 : 0;
    }
    void meeting(int depth) {
        switch (depth > 0 ? pick(9) : 8) {
        case 0: case 1: case 2: {   // a loop, which ends whatever is in it
            const std::string n = counter();
            const int times = 1 + pick(4);
            line(std::format("{{ int {} = {};", n, pick(3) ? std::to_string(times) : std::format("({} & 3)", simple())));
            const int kind = pick(5);
            line(kind == 0 ? std::format("while ({}-- > 0) {{", n) : kind == 1 ? "do {" : kind == 2 ? std::format("for (; {0} > 0; {0}--) {{", n)
                 : kind == 3 ? std::format("for (;;) {{ if (--{} < 0) break;", n) : std::format("while ({} && {}-- > 0) {{", test(0), n));
            counters_.push_back(n);
            inner(depth - 1, true);
            counters_.pop_back();
            line(kind == 1 ? std::format("}} while (--{} > 0); }}", n) : "} }");
            break;
        }
        case 3: case 4: case 5: {   // a switch, whose cases end in all ways
            line(std::format("switch ({}) {{", pick(4) ? std::format("({} & 7)", simple()) : simple()));
            const int cases = 1 + pick(6), where = pick(cases + 3), step = 1 + pick(3), first = pick(8);
            for (int i = 0; i < cases; ++i) {
                if (i == where) line("default:");
                line(std::format("case {}:", (first + i * step * 3) % 23 - (step == 3 ? 4 : 0)));
                if (pick(6) == 0) continue;
                inner(depth - 1, false);
                if (pick(3)) line("    " + (pick(3) ? std::string("break;") : leave()));
            }
            line("    ;");
            line("}");
            break;
        }
        case 6: case 7:
            line(std::format("if ({}) {{", test(1)));
            block(depth - 1);
            if (pick(2)) line("    " + leave());
            if (pick(2)) {
                line("} else {");
                block(depth - 1);
                if (pick(3) == 0) line("    " + leave());
            }
            line("}");
            break;
        default: line(std::format("if ({}) {}", test(0), leave())); break;
        }
    }

    void statement(int depth) {
        if (with_string_loops_ && pick(4) == 0) {
            string_loop();
            return;
        }
        if (with_array_loops_ && pick(3) == 0) {
            array_loop();
            return;
        }
        if (with_meetings_ && pick(depth > 0 ? 3 : 6) != 0 && (depth > 0 || loops_ > 0)) {
            meeting(depth);
            return;
        }
        if (with_chains_ && pick(8) == 0) {
            if (pick(2)) halves_statement();
            else carry_statement();
            return;
        }
        if (with_chains_ && !in_chain_ && depth > 0 && pick(4) == 0) {
            in_chain_ = true;
            chain(1);
            in_chain_ = false;
            return;
        }
        if (with_strings_ && pick(3) == 0) {
            string_statement();
            return;
        }
        if (own_stack_ && pick(3) == 0) {
            far_statement();
            return;
        }
        static constexpr std::string_view kChanges[] = {"+=", "-=", "&=", "|=", "^="};
        switch (depth > 0 ? pick(18) - 1 : pick(10) - 1) {
        case -1: {
            static constexpr std::string_view kOperators[] = {"*=", "/=", "%=", "<<=", ">>="};
            const std::string_view op = one_of(kOperators);
            const std::string to = pick(2) ? std::string(pick(2) ? "l0" : "m0") : place();
            line(std::format("{} {} {};", to, op, op == "*=" ? value(1) : op.size() == 3 ? std::format("({} & 7)", simple()) : std::string(one_of(kDivisors))));
            break;
        }
        case 0: case 1: case 2: line(std::format("{} = {};", place(), value(2))); break;
        case 3: line(std::format("{} {} {};", place(), one_of(kChanges), value(1))); break;
        case 4: line(std::format("({}){};", place(), pick(2) ? "++" : "--")); break;
        case 5: line(std::format("{} {} {};", place(), pick(2) ? "<<=" : ">>=", 1 + pick(5))); break;
        case 6: line(std::format("{0} = {0} {1} {2};", place(), pick(2) ? "+" : "-", value(1))); break;
        case 7: case 8: call(); break;
        case 9: case 10: case 11:
            line(std::format("if ({}) {{", test(1)));
            block(depth - 1);
            if (pick(2)) {
                line("} else {");
                block(depth - 1);
            }
            line("}");
            break;
        case 12: {   // a loop that counts up
            const std::string n = counter();
            line("{");
            ++indent_;
            if (pick(2)) {   // where nothing but the test asks for the count
                static constexpr std::string_view kOf[] = {"int", "int", "int", "unsigned", "char", "long"};
                static constexpr int kSteps[] = {1, 1, 1, 2, 3, 4, 8};
                const std::string_view of = one_of(kOf);
                const std::string limit = counter();
                const int start = pick(2) ? 0 : pick(4), step = one_of(kSteps);
                const bool until = step == 1 && pick(5) == 0;
                line(std::format("{} {}; {} {} = {};", of, n, of == "char" ? "int" : of, limit,
                                 of == "unsigned" || until ? std::format("({} & 7) + {}", simple(), start) : std::format("({} & 15) - 4", simple())));
                const std::string to = pick(3) ? limit : std::to_string(start + pick(9));
                const std::string change = step == 1 ? n + "++" : std::format("{} += {}", n, step);
                const std::string goes_on = std::format("{} {} {}", n, until ? "!=" : pick(4) ? "<" : "<=", to);
                const bool in_front = pick(4) == 0;
                line(in_front ? std::format("{} = {}; while ({}) {{", n, start, goes_on) : std::format("for ({} = {}; {}; {}) {{", n, start, goes_on, change));
                if (in_front) line("    " + change + ";");
                block(depth - 1);
                if (pick(3) == 0) line(std::format("    if ({}) {};", test(1), pick(3) ? "continue" : "break"));
                line("}");
                --indent_;
                line("}");
                break;
            }
            line(std::format("int {};", n));
            line(std::format("for ({0} = 0; {0} < {1}; {0}++) {{", n, pick(2) ? std::to_string(1 + pick(9)) : std::format("({} & 7)", simple())));
            counters_.push_back(n);
            block(depth - 1);
            if (pick(3) == 0) line(std::format("    if ({}) {};", test(1), pick(2) ? "break" : "continue"));
            counters_.pop_back();
            line("}");
            --indent_;
            line("}");
            break;
        }
        case 13: {   // one that counts down, its test changing the count
            const std::string n = counter();
            line("{");
            ++indent_;
            line(std::format("int {} = {} & 7;", n, simple()));
            const bool first = pick(2) != 0;
            line(first ? std::format("while ({}--) {{", n) : "do {");
            counters_.push_back(n);
            block(depth - 1);
            counters_.pop_back();
            line(first ? "}" : std::format("}} while (--{} > 0);", n));
            --indent_;
            line("}");
            break;
        }
        case 14: {   // a pointer that walks
            const std::string n = counter(), p = counter();
            const std::string_view kind = pick(2) ? "" : "_far ", of = pick(2) ? "int" : "char";
            line("{");
            ++indent_;
            line(std::format("int {} = {} & 7; {} {}*{} = {};", n, simple(), of, kind, p, of == "int" ? "ga" : "gt"));
            line(std::format("while ({}-- > 0) {{", n));
            if (pick(2)) line(std::format("    *{}++ {} {};", p, pick(2) ? "=" : "+=", value(1)));
            else line(std::format("    {} += *{}++;", pick(2) ? "g0" : "l0", p));
            line("}");
            --indent_;
            line("}");
            break;
        }
        case 15: {
            // values side by side, further and further apart, with one step and some beside, in heaps, and far apart
            static constexpr int kSteps[] = {2, 2, 3, 4, 5, 8, 10, 16, 300};
            const int kind = pick(6), step = one_of(kSteps), from = pick(3) ? pick(20) - 6 : 0, most = 2 + pick(12);
            std::set<int> values;
            for (int i = 0; i < most; ++i)
                values.insert(kind == 0 ? i : kind == 1 ? i * i * 5 - 3 : kind == 2 ? from + i * step : kind == 3 ? from + i + (i > most / 2 ? 40 : 0) : kind == 4 ? number_in(200) - 50 : number_in(65535) - 32767);
            if (kind == 2)
                for (int i = pick(4); i > 0; --i) values.insert(from + number_in(step * most));
            const std::string of = simple();
            const std::string_view as = pick(4) ? "" : "(unsigned)";
            switch (pick(4)) {
            case 0: line(std::format("switch ({}{}) {{", as, of)); break;
            case 1: line(std::format("switch ({}({} & 7)) {{", as, of)); break;
            case 2: line(std::format("switch ({}(({} & 15) * {} + {})) {{", as, of, kind == 2 ? step : 1, from)); break;
            default: line(std::format("switch ({}(({} & 63) + {})) {{", as, of, *values.begin() + (pick(2) ? 0 : 40))); break;
            }
            int before_default = pick(2) ? pick(static_cast<int>(values.size())) : -1;
            for (auto v = values.begin(); v != values.end();) {
                if (before_default-- == 0) {
                    line("default:");
                    block(0);
                    if (pick(4)) line("    break;");
                }
                for (int same = pick(3) ? 1 : 1 + pick(4); same > 0 && v != values.end(); --same) line(std::format("case {}:", *v++));
                block(0);
                if (pick(4)) line(pick(6) || result_ != "void" ? "    break;" : "    return;");
            }
            line("}");
            break;
        }
        default:
            line(std::format("if ({}) return {};", test(1), result_ == "void" ? "" : value(1)));
            break;
        }
    }
    // Arrays and a record of the function's own.
    void records() {
        static constexpr std::pair<std::string_view, std::string_view> kArrays[] = {{"int", "ai"}, {"char", "ac"}, {"long", "al"}};
        arrays_.clear();
        for (const auto& [of, name] : kArrays)
            if (pick(3) == 0) arrays_.push_back(name);
        has_record_ = pick(3) == 0;
        for (const auto& [of, name] : kArrays)
            if (std::find(arrays_.begin(), arrays_.end(), name) != arrays_.end()) line(std::format("{} {}[4];", of, name));
        if (has_record_) line("struct S s0;");
        for (const std::string_view name : arrays_)
            for (int i = 0; i < 4; ++i) line(std::format("{}[{}] = {};", name, i, number()));
        if (has_record_) line(std::format("s0.a = {}; s0.b = 3; s0.c = 200; s0.d = {}; s0.next = &gs[1];", number(), simple()));
    }

    // One of them given to a function that takes such an address; "": there is none.
    std::string address_of_own(std::string_view type) {
        const auto has = [&](std::string_view name) { return std::find(arrays_.begin(), arrays_.end(), name) != arrays_.end(); };
        if (own_stack_ && (type == "int *" || type == "char *" || type == "struct S *")) return "";   // (a near pointer to it would be one in DS)
        if (own_stack_ && type == "struct R _far *") return pick(2) ? "(struct R _far *)&r0" : "q0";
        if (own_stack_ && type == "FN") return pick(2) ? "w0" : "r0.f";
        if (type == "int *" && has("ai")) return "ai";
        if (type == "int _far *" && has("ai")) return "(int _far *)ai";
        if (type == "char *" && has("ac")) return "ac";
        if (type == "char _far *" && has("ac")) return "(char _far *)ac";
        return type == "struct S *" && has_record_ ? "&s0" : "";
    }

    void call() {
        if (made_.empty()) {
            line(std::format("{} = {};", place(), value(2)));
            return;
        }
        const Made& f = made_[static_cast<std::size_t>(pick(static_cast<int>(made_.size())))];
        std::string arguments;
        for (const std::string_view t : f.parameters) {
            std::string a;
            for (const Variable& v : variables_)
                if (v.type == t && pick(2)) a = v.name;
            if (a.empty() && pick(2)) a = address_of_own(t);
            if (a.empty()) a = is_pointer(t) || t == "FN" ? argument(t) : value(1);
            arguments += (arguments.empty() ? "" : ", ") + a;
        }
        if (depth_calls_ >= 2) {   // (a function calls few others: the work would double with each)
            line(std::format("{} = {};", place(), value(1)));
            return;
        }
        ++depth_calls_;
        // (into a variable of its own: where a value goes may be worked out before the call or after it)
        line(std::format("{} = {}({});", pick(2) ? "g0" : local_, f.name, arguments));
    }

    void function(int which) {
        static constexpr std::string_view kKinds[] = {"", "", "_pascal ", "_near ", "_far _pascal "};
        Made f{std::format("f{}", which), type(), {}};
        result_ = f.result;
        variables_.clear();
        counters_.clear();
        halves_.clear();
        depth_calls_ = 0;
        std::string parameters;
        std::vector<Variable> far_ones;
        records_.clear();
        for (int i = pick(5); i > 0; --i) {
            const std::string_view t = own_stack_ && pick(3) == 0 ? (pick(2) ? "FN" : "struct R _far *") : parameter_type();
            const std::string n = std::format("p{}", variables_.size() + far_ones.size());
            f.parameters.push_back(t);
            (t == "FN" || t == "struct R _far *" ? far_ones : variables_).push_back({n, t});
            parameters += std::format("{}{} {}", parameters.empty() ? "" : ", ", t, n);
        }
        const std::string_view storage = pick(4) ? "" : "static ", drawn = one_of(kKinds);
        const std::string_view kind = with_fastcall_ && drawn == "_near " ? "_near _fastcall " : with_fastcall_ && drawn.empty() ? "_fastcall " : with_stdcall_ && drawn.empty() ? "_stdcall " : with_stdcall_ && drawn == "_near " ? "_near _stdcall " : drawn;
        if (with_pragma_ && (kind.empty() || kind == "_near " || kind == "_stdcall ") && pick(3)) {
            static constexpr std::string_view kRegisters[] = {"[ax]", "[dx]", "[bx]", "[ax] [dx]", "[ax] [bx]", "[dx] [bx]", "[ax] [dx] [bx]"};
            program_.source += std::format("#pragma aux {} \"_*\" parm routine {} modify [ax bx cx dx es];\n", f.name, one_of(kRegisters));
        }
        program_.source += std::format("{}{} {}{}({}) {{\n", storage, f.result, kind, f.name, parameters.empty() ? "void" : parameters);
        indent_ = 1;
        const int locals = 1 + pick(4);
        for (int i = 0; i < locals; ++i) {
            const std::string_view t = i == 0 ? "int" : type();
            const std::string n = std::format("v{}", i);
            line(std::format("{} {} = {};", t, n, pick(3) ? number() : simple()));
            variables_.push_back({n, t});
        }
        local_ = "v0";
        if (as_decompiled_) copies();
        records();
        if (own_stack_) {
            line("{");
            ++indent_;
            far_locals(far_ones);
        }
        if (with_strings_) {
            pointed_ = pick(3);
            line(std::format("{{ char sx[64]; char *sp = st{0}; char _far *sf = st{0};", pointed_));
            line(std::format("_fmemset(sx, 0, 64); _fstrcpy(sx, st{});", pick(3)));
        }
        const int statements = 2 + pick(5);
        for (int i = 0; i < statements; ++i) {
            if (as_decompiled_ && pick(6) == 0) another_pointer();
            statement(with_meetings_ ? 3 : 2);
        }
        line(std::format("return {};", value(2)));
        if (with_strings_) line("}");
        if (own_stack_) {
            --indent_;
            line("}");
        }
        program_.source += "}\n";
        made_.push_back(std::move(f));
    }

    std::mt19937 random_;
    bool own_stack_;
    static constexpr std::uint32_t kFirstWithStdcall = 2'000'000;   // (the programs of lower seeds stay what they were)
    static constexpr std::uint32_t kFirstWithPragma = 3'000'000;
    static constexpr std::uint32_t kFirstAsDecompiled = 4'000'000;
    static constexpr std::uint32_t kFirstWithMeetings = 6'000'000;
    static constexpr std::uint32_t kFirstWithArrayLoops = 7'000'000;
    static constexpr std::uint32_t kFirstWithStringLoops = 8'000'000;
    static constexpr std::uint32_t kFirstWithStrings = 9'000'000;
    static constexpr std::uint32_t kFirstWithChains = 10'000'000;
    // (the programs with strings were numbered from 7,000,000 on when they were made: they are the same ones)
    static constexpr std::uint32_t drawn_by(std::uint32_t seed) { return seed >= kFirstWithStrings && seed < kFirstWithChains ? seed - 2'000'000 : seed; }
    bool with_fastcall_;   // some of its functions take their arguments in registers
    bool with_stdcall_;    // some of them take their arguments off the stack themselves, as those of a module the decompiler writes
    bool with_pragma_;     // some of them take arguments in the registers a pragma names, as others of such a module (Microsoft's compiler passes over it)
    bool as_decompiled_;   // the C has far pointers taken apart and copies of parameters, as the decompiler's
    bool with_array_loops_;   // more loops over arrays
    bool with_string_loops_;  // ... and what the decompiler writes for repeated string instructions
    bool with_meetings_;   // loops and switches stand inside each other, and are left from everywhere in them
    bool with_strings_;    // the library's functions that are done in place
    bool with_chains_;     // switches written as a chain of tests, as the decompiler writes them
    bool in_chain_ = false;
    int pointed_ = 0;      // ... the string its two pointers are of
    int loops_ = 0, breakable_ = 0;   // ... how many are around the statement made: loops, and loops and switches
    std::vector<Halves> halves_;
    std::vector<std::string> records_, copied_, called_;   // own_stack_: `r0.` and the like, the whole ones, and what can be called
    RandomProgram program_;
    std::vector<Made> made_;
    std::vector<Variable> variables_;
    std::vector<std::string> counters_;
    std::vector<std::string_view> arrays_;   // of the function made
    bool has_record_ = false;
    std::string local_;
    std::string_view result_;
    int indent_ = 1, counted_ = 0, depth_calls_ = 0;
};

unsigned word_at(ByteView b, std::size_t at) { return at + 2 <= b.size() ? static_cast<unsigned>(b[at] | b[at + 1] << 8) : 0u; }

// "0010:0024" before `name` in the linker's map.
struct Address {
    unsigned segment = 0, offset = 0;
};
std::optional<Address> in_map(std::string_view map, std::string_view name) {
    for (const std::string_view line : text::lines(map)) {
        const std::vector<std::string_view> words = text::split_ws(line);
        for (std::size_t i = 0; i < words.size(); ++i) {
            if (words[i] != name) continue;
            for (const std::string_view w : words) {
                const std::size_t colon = w.find(':');
                if (colon == std::string_view::npos) continue;
                std::string_view low = w.substr(colon + 1);
                while (!low.empty() && (low.back() == '*' || low.back() == '+')) low.remove_suffix(1);
                const auto s = text::parse_int<unsigned>(w.substr(0, colon), 16), o = text::parse_int<unsigned>(low, 16);
                if (s && o) return Address{*s, *o};
            }
        }
    }
    return std::nullopt;
}

// The routines of Microsoft C's library for floating point without an 8087 (/FPa), and those that work on its stack: here the processor's own 8087 does it.
// What a routine works with is at DS:BX ("f") or at ES:BX ("e").
struct FloatRoutine {
    std::string name;   // as the linker sees it
    std::string body;   // what it does, a line each; it may use the word at BP-2
    bool is_far() const { return name[3] == 'F'; }
};
std::vector<FloatRoutine> float_routines(const std::set<std::string>& wanted) {
    static const std::map<std::string_view, std::string_view> kFromMemory = {
        {"lds", "fld dword"}, {"ldd", "fld qword"}, {"ldt", "fld tbyte"}, {"ldw", "fild word"}, {"ldl", "fild dword"}, {"ldq", "fild qword"},
        {"sts", "fst dword"}, {"std", "fst qword"}, {"stsp", "fstp dword"}, {"stdp", "fstp qword"}, {"sttp", "fstp tbyte"},
        {"adds", "fadd dword"}, {"addd", "fadd qword"}, {"muls", "fmul dword"}, {"muld", "fmul qword"}, {"subs", "fsub dword"}, {"subd", "fsub qword"},
        {"subsr", "fsubr dword"}, {"subdr", "fsubr qword"}, {"divs", "fdiv dword"}, {"divd", "fdiv qword"}, {"divsr", "fdivr dword"}, {"divdr", "fdivr qword"}};
    static const std::map<std::string_view, std::string_view> kOnStack = {
        {"fadd", "faddp st(1), st"}, {"fmul", "fmulp st(1), st"}, {"fsub", "fsubp st(1), st"}, {"fsubr", "fsubrp st(1), st"}, {"fdiv", "fdivp st(1), st"}, {"fdivr", "fdivrp st(1), st"},
        {"fchs", "fchs"}, {"fabs", "fabs"}, {"fdup", "fld st(0)"}, {"fstp", "fstp st(0)"}, {"dcvt", "nop"}, {"fld1", "fld1"}, {"fldz", "fldz"}, {"fcompp", "fcompp\n        fstsw [bp-2]\n        fwait\n        mov ax, [bp-2]\n        mov sp, bp\n        sahf"},
        {"CIsqrt", "fsqrt"}, {"CIsin", "fsin"}, {"CIcos", "fcos"}, {"CItan", "fptan\n        fstp st(0)"}, {"CIatan", "fld1\n        fpatan"}, {"CIatan2", "fpatan"},
        {"CIlog", "fldln2\n        fxch st(1)\n        fyl2x"}, {"CIlog10", "fldlg2\n        fxch st(1)\n        fyl2x"},
        {"CIfmod", "fxch st(1)\n    again:\n        fprem\n        fstsw [bp-2]\n        fwait\n        mov ax, [bp-2]\n        sahf\n        jp again\n        fstp st(1)"}};
    std::vector<FloatRoutine> out;
    for (const std::string& name : wanted) {
        if (!name.starts_with("__aN") && !name.starts_with("__aF")) continue;
        const std::string_view what = std::string_view(name).substr(4);
        std::string body;
        if (const auto on = kOnStack.find(what); on != kOnStack.end()) body = on->second;
        else if (const auto from = kFromMemory.find(what.substr(1)); (what[0] == 'f' || what[0] == 'e') && from != kFromMemory.end())
            body = std::format("{} ptr {}[bx]\n        fwait", from->second, what[0] == 'e' ? "es:" : "");
        else continue;
        out.push_back({name, std::move(body)});
    }
    return out;
}

std::string in_c(const std::vector<FloatRoutine>& routines) {
    std::string out;
    for (const FloatRoutine& r : routines)
        out += std::format("void __declspec(naked) {} _cdecl {}(void) {{\n    _asm {{\n        push bp\n        mov bp, sp\n        sub sp, 2\n        {}\n        mov sp, bp\n        pop bp\n        {}\n    }}\n}}\n", r.is_far() ? "_far" : "_near",
                           std::string_view(r.name).substr(1), r.body, r.is_far() ? "retf" : "ret");
    return out;
}

// The same for our assembler, which writes the 8087's registers, 10 bytes, a segment and a label of the routine's own in another way.
std::string in_assembly(const std::vector<FloatRoutine>& routines, std::string_view segment) {
    std::string out = std::format("segment {} align=2 class=CODE use16\n", segment);
    for (const FloatRoutine& r : routines) {
        std::string body = r.body;
        for (const auto& [from, to] : {std::pair{"st(1), st", "st1, st0"}, {"st(1)", "st1"}, {"st(0)", "st0"}, {" ptr es:[bx]", " [es:bx]"}, {" ptr [bx]", " [bx]"}, {"tbyte", "tword"}, {"again", ".again"}})
            body = text::replace_all(body, from, to);
        out += std::format("global {0}\n{0}:\n        push bp\n        mov bp, sp\n        sub sp, 2\n        {1}\n        mov sp, bp\n        pop bp\n        {2}\n", r.name, body, r.is_far() ? "retf" : "ret");
    }
    return out;
}

Bytes assembled(std::string_view what, const std::string& source) {
    x86asm::Request request;
    request.cwd = "C:/library";
    request.args = {"-f", "obj", "-w-all", "-o", "made.obj", "made.asm"};
    request.files["C:/library/made.asm"] = Bytes(source.begin(), source.end());
    x86asm::Result made = x86asm::assemble(request);
    if (made.exit != 0 || made.files.size() != 1) throw Error(std::format("{}: {}", what, made.messages));
    return std::move(made.files.begin()->second);
}

// _fmemcpy and _fmemset of its library: without optimization Microsoft C calls them for a record that is copied or cleared.
std::string memory_routines(const std::set<std::string>& wanted) {
    std::string out;
    if (wanted.contains("__fmemcpy")) out += "void _far * _far _cdecl _fmemcpy(void _far *d, const void _far *s, unsigned n) { char _far *t = d; const char _far *f = s; while (n--) *t++ = *f++; return d; }\n";
    if (wanted.contains("__fmemset")) out += "void _far * _far _cdecl _fmemset(void _far *d, int c, unsigned n) { char _far *t = d; while (n--) *t++ = (char)c; return d; }\n";
    // (and of near data, as the model has them)
    if (wanted.contains("_memcpy")) out += "void * _cdecl memcpy(void *d, const void *s, unsigned n) { char *t = d; const char *f = s; while (n--) *t++ = *f++; return d; }\n";
    if (wanted.contains("_memset")) out += "void * _cdecl memset(void *d, int c, unsigned n) { char *t = d; while (n--) *t++ = (char)c; return d; }\n";
    if (wanted.contains("_strcpy")) out += "char * _cdecl strcpy(char *d, const char *s) { char *t = d; while ((*t++ = *s++) != 0) ; return d; }\n";
    return out;
}

// How our own front end compiles these: in the program's memory model and not optimized.
std::vector<std::string> own_arguments_for_memory_routines(std::string_view switches, const std::string& source, const std::string& object) {
    std::vector<std::string> out{"/c", "/Zl", "/Fo" + object, source};
    for (const std::string_view word : text::split_ws(switches))
        if (!word.starts_with("/O") && !word.starts_with("/G")) out.emplace_back(word);
    out.insert(out.end(), {"/Od", "/Gs"});
    return out;
}

// An object with the names of Microsoft C's library that are numbers: what asks for its start and its floating point, how far apart the segments of 64 KB of a huge object are, and what is added to a
// floating instruction for an emulator (nothing: the processor runs it).
Bytes numbers_of_the_library() {
    constexpr std::pair<std::string_view, unsigned> kNumbers[] = {{"__AHSHIFT", 12}, {"__AHINCR", 0x1000}, {"__fltused", 0x9876}, {"__ldused", 0x9876}, {"__acrtused", 0x9876}, {"FIARQQ", 0}, {"FICRQQ", 0}, {"FIDRQQ", 0},
                                                                  {"FIERQQ", 0}, {"FISRQQ", 0}, {"FIWRQQ", 0}, {"FJARQQ", 0}, {"FJCRQQ", 0}, {"FJSRQQ", 0}};
    Bytes out;
    const auto record = [&](std::uint8_t kind, const Bytes& body) {
        const std::size_t start = out.size(), length = body.size() + 1;
        out.insert(out.end(), {kind, static_cast<std::uint8_t>(length), static_cast<std::uint8_t>(length >> 8)});
        out.insert(out.end(), body.begin(), body.end());
        unsigned sum = 0;
        for (std::size_t i = start; i < out.size(); ++i) sum += out[i];
        out.push_back(static_cast<std::uint8_t>(0u - sum));
    };
    const auto text = [](Bytes& to, std::string_view s) {
        to.push_back(static_cast<std::uint8_t>(s.size()));
        to.insert(to.end(), s.begin(), s.end());
    };
    Bytes name;
    text(name, "numbers");
    record(0x80, name);
    Bytes publics = {0, 0, 0, 0};   // (of no group and no segment, in the frame 0)
    for (const auto& [n, value] : kNumbers) {
        text(publics, n);
        publics.insert(publics.end(), {static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8), 0});
    }
    record(0x90, publics);
    // The huge arrays of random programs (random_kinds.cpp), each at the start of a segment, far above all else.
    constexpr std::pair<std::string_view, int> kHuge[] = {{"_hb", 0xA0}, {"_hl", 0xC0}};
    for (const auto& [n, segment] : kHuge) {
        Bytes one = {0, 0, 0, static_cast<std::uint8_t>(segment)};
        text(one, n);
        one.insert(one.end(), {0, 0, 0});
        record(0x90, one);
    }
    record(0x8A, {0});
    return out;
}

// _alloca, which 16-bit code calls as any function: room on the stack under what the caller keeps there, which is put below it once more, for it is taken off from there.
Bytes room_from_the_stack(bool far_code) {
    std::string source = "segment A_TEXT align=2 class=CODE use16\nglobal __alloca\n__alloca:\n    pop cx\n";
    if (far_code) source += "    pop dx\n";
    source += "    pop ax\n    inc ax\n    and al, 0FEh\n    mov bx, sp\n    sub bx, ax\n    xchg bx, sp\n    mov ax, sp\n";
    for (int i = 14; i >= 0; i -= 2) source += std::format("    push word [ss:bx+{}]\n", i);
    source += far_code ? "    mov bx, dx\n    mov dx, ss\n    push ax\n    push bx\n    push cx\n    retf\n" : "    mov dx, ss\n    push ax\n    push cx\n    ret\n";
    return assembled("the routine for room from the stack", source);
}

// Microsoft's library for the memory model of the switches.
std::filesystem::path library_of(const std::filesystem::path& microsoft, std::string_view switches) {
    const std::size_t at = switches.find("/A");
    const char model = at == std::string_view::npos || at + 2 >= switches.size() ? 'S' : switches[at + 2];
    return microsoft / "LIB" / (std::string(1, model == 'T' ? 'S' : model == 'H' ? 'L' : model) + "LIBCE.LIB");
}

}  // namespace

RandomProgram random_program(std::uint32_t seed, bool own_stack) { return Maker(seed, own_stack).run(); }

RunResult run_program(const RandomProgram& program, std::string_view switches, MadeBy maker, const std::filesystem::path& folder, const std::filesystem::path& microsoft, std::size_t most) {
    // (Microsoft's 16-bit compiler has no _stdcall: what the program does is the same without)
    const std::string source_name = program.is_cpp ? "r.cpp" : "r.c";
    if (program.is_cpp && maker != MadeBy::Microsoft && maker != MadeBy::OwnFront) return {{}, "not compiled: it is C++"};
    fs::write_text(folder / source_name, (maker == MadeBy::Microsoft ? "#define _stdcall _cdecl\n" : maker == MadeBy::OpenWatcom && program.source.find("strlen(") != std::string::npos ? string_functions() : "") + program.source);
    std::vector<std::string> args = toolchain::compiler_arguments(switches);
    if (maker == MadeBy::OpenWatcom) {   // (not optimized: its optimizer takes the sign of a char into the high half of an unsigned long, among other things)
        std::erase_if(args, [](const std::string& a) { return a == "-zmsc" || a.starts_with("-o"); });
        args.emplace_back("-od");
        args.emplace_back("-s");   // (no stack checks, whose routine is not here, when the switches leave /Gs out)
    }
    args.emplace_back("-fo=r.obj");
    args.emplace_back(source_name);
    if (maker == MadeBy::Microsoft) {
        if (const std::string why = microsoft_object(microsoft, folder, source_name, switches); !why.empty()) return {{}, "not compiled: " + why};
        std::filesystem::rename(folder / "O.OBJ", folder / "r.obj");
    } else if (maker == MadeBy::OwnFront) {
        std::vector<std::string> own{"/c", "/Zl", "/For.obj", source_name};
        for (const std::string_view word : text::split_ws(switches)) own.emplace_back(word);
        const tools::Run compiled = tools::compile_c(tools::Bits::Sixteen, own, folder);
        if (compiled.exit_code != 0) return {{}, "not compiled: " + compiled.out};
    } else {
        tools::Environment environment;
        if (program.ours_alone) environment["CB_OWN_CODE_ALONE"] = "1";
        if (program.in_small_steps) environment["CB_OWN_CODE_SMALL_STEPS"] = "1";
        const tools::Run compiled = tools::compile(tools::Compiler::I86, args, folder, maker == MadeBy::Own ? environment : tools::Environment{});
        if (compiled.exit_code != 0) return {{}, "not compiled: " + compiled.out + compiled.err};
    }
    std::vector<std::string> link = {"format", "dos", "name", "r.exe", "file", "r.obj", "option", "quiet,nodefaultlibs,start=_start,map=r.map"};
    const Bytes object = fs::read_file(folder / "r.obj");
    std::set<std::string> missing = long_routines_missing({&object, 1});
    const auto outside = formats::omf::names_of(object).second;
    const std::vector<FloatRoutine> floats = float_routines(outside);
    const std::string memory = memory_routines(outside);
    const bool far_code = std::ranges::any_of(std::array{"/AM", "/AL", "/AH"}, [&](const char* model) { return switches.find(model) != std::string_view::npos; });
    if (maker == MadeBy::OwnFront && !missing.empty()) {   // (as module builds do with it: by our assembler)
        fs::write_file(folder / "assembled.obj", long_routines_object(missing, far_code, far_code ? "longs_TEXT" : "_TEXT", "CODE"));
        link.insert(link.end(), {"file", "assembled.obj"});
        missing.clear();
    }
    if (maker == MadeBy::OwnFront) {
        if (!floats.empty()) {
            fs::write_file(folder / "floats.obj", assembled("the routines for floating point", in_assembly(floats, far_code ? "floats_TEXT" : "_TEXT")));
            link.insert(link.end(), {"file", "floats.obj"});
        }
        if (!memory.empty()) {
            fs::write_text(folder / "memory.c", memory);
            const tools::Run made = tools::compile_c(tools::Bits::Sixteen, own_arguments_for_memory_routines(switches, "memory.c", "memory.obj"), folder);
            if (made.exit_code != 0) return {{}, "its routines are not compiled: " + made.out + made.err};
            link.insert(link.end(), {"file", "memory.obj"});
        }
    } else if (!missing.empty() || !floats.empty() || !memory.empty()) {
        fs::write_text(folder / "longs.c", long_routines_source(missing, far_code) + in_c(floats) + memory);
        args.back() = "longs.c";
        std::ranges::replace(args, std::string("-fpc"), std::string("-fpi87"));   // (they are the 8087's own instructions, and some are the 80387's)
        std::erase_if(args, [](const std::string& a) { return a.starts_with("-o"); });   // (each of its lines does one thing only)
        args.insert(args.end() - 2, "-fp3");
        args[args.size() - 2] = "-fo=longs.obj";
        const tools::Run made = tools::compile(tools::Compiler::I86, args, folder);
        if (made.exit_code != 0) return {{}, "its routines are not compiled: " + made.out + made.err};
        link.insert(link.end(), {"file", "longs.obj"});
    }
    if (const std::filesystem::path library = library_of(microsoft, switches); program.is_cpp && maker == MadeBy::Microsoft && std::filesystem::is_regular_file(library))
        link.insert(link.end(), {"library", fs::to_text(library)});
    if (outside.contains("__alloca")) {
        fs::write_file(folder / "room.obj", room_from_the_stack(far_code));
        link.insert(link.end(), {"file", "room.obj"});
    }
    fs::write_file(folder / "numbers.obj", numbers_of_the_library());
    link.insert(link.end(), {"file", "numbers.obj"});
    const tools::Run linked = tools::link(link, folder);
    if ((linked.out + linked.err).find("undefined") != std::string::npos) return {{}, "not linked: " + linked.out + linked.err};
    if (linked.exit_code != 0) return {{}, "not linked: " + linked.out + linked.err};
    const Bytes exe = fs::read_file(folder / "r.exe");
    const std::string map = fs::read_text(folder / "r.map");
    const auto group = in_map(map, "DGROUP"), results = in_map(map, "_results");
    if (!group || !results) return {{}, "no DGROUP or results in the map"};

    namespace unicorn = emu::unicorn;
    const auto& uc = unicorn::api();
    const unicorn::Handle handle(UC_ARCH_X86, UC_MODE_16);
    uc_engine* engine = handle.get();
    constexpr unsigned kLoad = 0x1000;
    constexpr std::uint64_t kEnd = 0xF0000;
    unicorn::check(uc.uc_mem_map(engine, 0, 0x100000, UC_PROT_ALL), "uc_mem_map");
    Bytes image(exe.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(word_at(exe, 8) * 16u, exe.size())), exe.end());
    for (unsigned i = 0; i < word_at(exe, 6); ++i) {
        const std::size_t entry = word_at(exe, 24) + i * 4u, at = word_at(exe, entry + 2) * 16u + word_at(exe, entry);
        if (at + 2 > image.size()) return {{}, "a relocation outside the program"};
        const unsigned v = word_at(image, at) + kLoad;
        image[at] = static_cast<std::uint8_t>(v);
        image[at + 1] = static_cast<std::uint8_t>(v >> 8);
    }
    unicorn::check(uc.uc_mem_write(engine, kLoad * 16u, image.data(), image.size()), "uc_mem_write");

    const std::uint64_t data = kLoad + group->segment;
    // (DGROUP is the stack's segment too, as in the small and medium models, but for /AMw; it returns to F000:0000)
    const bool own_stack = toolchain::has_own_stack_segment(switches);
    const std::uint64_t stack = own_stack ? 0x8000 : data;
    const std::uint64_t ds = toolchain::loads_data_segment(switches) ? 0x7000 : data;     // (/A?u: the caller has another one, and gets it back)
    const std::uint8_t back[4] = {0, 0, 0, 0xF0};
    const std::uint64_t sp = 0xFF00, cs = kLoad + word_at(exe, 22), ip = word_at(exe, 20);
    if (own_stack) {   // what is reached in the wrong one of the two is something else for certain
        constexpr std::uint64_t kDeepest = 0x8000;
        if (kLoad * 16u + image.size() > data * 16 + kDeepest) return {{}, "the program's data reach the frame's offsets"};
        unicorn::check(uc.uc_mem_write(engine, data * 16 + kDeepest, Bytes(0x10000 - kDeepest, 0xA5).data(), 0x10000 - kDeepest), "uc_mem_write");
        unicorn::check(uc.uc_mem_write(engine, stack * 16, Bytes(0x10000, 0x5A).data(), 0x10000), "uc_mem_write");
        if (ds != data) unicorn::check(uc.uc_mem_write(engine, ds * 16, Bytes(0x10000, 0xC3).data(), 0x10000), "uc_mem_write");
    }
    unicorn::check(uc.uc_mem_write(engine, stack * 16 + sp, back, sizeof back), "uc_mem_write");
    // SI, DI and BP are the caller's: they must come back as they were
    const std::uint64_t si = 0x1357, di = 0x2468, bp = 0x369A;
    for (const auto& [reg, v] : {std::pair{UC_X86_REG_DS, ds}, {UC_X86_REG_SS, stack}, {UC_X86_REG_ES, std::uint64_t{0x7000}}, {UC_X86_REG_SP, sp}, {UC_X86_REG_CS, cs},
                                 {UC_X86_REG_SI, si}, {UC_X86_REG_DI, di}, {UC_X86_REG_BP, bp}})
        unicorn::check(uc.uc_reg_write(engine, reg, &v), "uc_reg_write");
    const auto reg = [&](int id) {
        std::uint64_t v = 0;
        unicorn::check(uc.uc_reg_read(engine, id, &v), "uc_reg_read");
        return v & 0xFFFF;
    };
    const uc_err e = uc.uc_emu_start(engine, cs * 16 + ip, kEnd, 0, most);
    const std::string where = std::format("at {:04x}:{:04x}", reg(UC_X86_REG_CS) - kLoad, reg(UC_X86_REG_IP));
    if (e != UC_ERR_OK) return {{}, std::format("it crashed: error {} {}", static_cast<int>(e), where)};
    if (reg(UC_X86_REG_CS) != 0xF000) return {{}, std::string(kNoEnd) + where};
    if (reg(UC_X86_REG_SP) != sp + 4 || reg(UC_X86_REG_SI) != si || reg(UC_X86_REG_DI) != di || reg(UC_X86_REG_BP) != bp || reg(UC_X86_REG_DS) != ds)
        return {{}, std::format("its caller's registers are not kept: SP {} SI {:04x} DI {:04x} BP {:04x} DS {:04x} for {:04x} {:04x} {:04x} {:04x}", static_cast<int>(reg(UC_X86_REG_SP)) - static_cast<int>(sp) - 4,
                                reg(UC_X86_REG_SI), reg(UC_X86_REG_DI), reg(UC_X86_REG_BP), reg(UC_X86_REG_DS), si, di, bp, ds)};
    Bytes kept(program.calls.size() * 2);
    unicorn::check(uc.uc_mem_read(engine, (kLoad + results->segment) * std::uint64_t{16} + results->offset, kept.data(), kept.size()), "uc_mem_read");
    RunResult out;
    for (std::size_t i = 0; i < program.calls.size(); ++i) out.results.push_back(static_cast<std::uint16_t>(word_at(kept, i * 2)));
    return out;
}

namespace {

constexpr std::string_view kNotCompiled = "not compiled: ";

// The same switches with /Od in the place of /Ox and the like. (/Oi: the functions of the mathematics are the 8087's instructions there too)
std::string not_optimized(const std::string& switches) {
    std::string out;
    for (std::size_t at = 0; at < switches.size();) {
        const std::size_t end = std::min(switches.find(' ', at), switches.size());
        const std::string word = switches.substr(at, end - at);
        if (!word.empty()) out += (out.empty() ? "" : " ") + (word.starts_with("/O") ? std::string("/Od /Oi") : word);
        at = end + 1;
    }
    return out;
}

Verdict compared(const RandomProgram& program, const RunResult& ours, const std::vector<std::uint32_t>& right) {
    if (!ours.failed.empty()) return {"our own: " + ours.failed + "\n", {}};
    std::string out;
    for (std::size_t i = 0; i < program.calls.size(); ++i)
        if (right[i] != ours.results[i]) out += std::format("{}: {} is {:04x}, not {:04x}\n", i, program.calls[i], ours.results[i], right[i]);
    return {std::move(out), {}};
}

}  // namespace

Verdict difference(const RandomProgram& program, std::string_view switches, const std::filesystem::path& keep, const std::filesystem::path& microsoft, MadeBy made_by) {
    const auto run = [&](MadeBy maker, std::size_t most = kMostInstructions) {
        if (keep.empty()) return run_program(program, switches, maker, fs::ScopedTempDir("cbrun").path(), microsoft, most);
        const std::filesystem::path folder = keep / (maker == made_by ? "own" : maker == MadeBy::OpenWatcom ? "watcom" : "microsoft");
        std::filesystem::create_directories(folder);
        return run_program(program, switches, maker, folder, microsoft, most);
    };
    RunResult theirs = run(MadeBy::OpenWatcom);
    RunResult ours = run(made_by);
    if (!microsoft.empty() && (!theirs.failed.empty() || !ours.failed.empty() || theirs.results != ours.results)) {
        theirs = run(MadeBy::Microsoft);
        if (!theirs.failed.empty()) return {{}, "Microsoft's: " + theirs.failed + "\n"};
    }
    // (the other one ended, so ours may only be longer)
    if (theirs.failed.empty() && ours.failed.starts_with(kNoEnd)) ours = run(made_by, 10 * kMostInstructions);
    if (!theirs.failed.empty()) return {{}, "Open Watcom's: " + theirs.failed + "\n"};
    return compared(program, ours, {theirs.results.begin(), theirs.results.end()});
}

Verdict difference_alone(const RandomProgram& program, std::string_view switches, const std::filesystem::path& keep, MadeBy made_by) {
    const auto run = [&](const char* name, std::string_view with, std::size_t most) {
        if (keep.empty()) return run_program(program, with, made_by, fs::ScopedTempDir("cbrun").path(), {}, most);
        std::filesystem::create_directories(keep / name);
        return run_program(program, with, made_by, keep / name, {}, most);
    };
    // (one that does not come to its end in so many instructions says nothing)
    const RunResult plain = run("unoptimized", not_optimized(std::string(switches)), 10 * kMostInstructions);
    if (!plain.failed.empty()) return plain.failed.starts_with(kNoEnd) ? Verdict{{}, "without optimization: " + plain.failed + "\n"} : Verdict{"without optimization: " + plain.failed + "\n", {}};
    return compared(program, run("own", switches, 10 * kMostInstructions), {plain.results.begin(), plain.results.end()});
}

std::optional<std::filesystem::path> recording_with(std::size_t which) {
    const auto given = env::get("CB_RECORD_RESULTS");
    if (!given || given->empty()) return std::nullopt;
    const auto folders = text::split(*given, ";");
    if (folders.size() != 2) throw Error("CB_RECORD_RESULTS is two folders with ; between: Visual C++ 1.52c's and 2.0's");
    return fs::from_text(folders.at(which));
}

bool is_refused_c(std::string_view said) {
    static const Regex number(R"(error C(\d+))");
    const auto m = number.search(said);
    if (!m) throw Error("Microsoft's compiler does not run: " + std::string(said));
    return m->group(1) != "1001";   // (its own fault)
}

namespace {

// The switches without /Gw (/G2sw and the like): the entries for Windows, with which Microsoft's compiler refuses _fastcall in a program with far code.
std::string without_entries_for_windows(std::string_view switches) {
    std::string out;
    for (const std::string_view word : text::split_ws(switches)) {
        out += out.empty() ? "" : " ";
        for (const char c : word)
            if (c != 'w' || !word.starts_with("/G")) out += c;
    }
    return out;
}

// Its results into the record, when Open Watcom's compiler and Microsoft's agree. (Microsoft's optimizer has faults: then its code without one. It does not
// take what C does not have, such as #pragma aux: then our own code without optimization has to agree.)
// Gives why there is no record, or nothing.
std::string record(const std::string& text, const RandomProgram& program, std::string_view switches, const std::filesystem::path& microsoft, RecordedResults& right) {
    const auto run = [&](MadeBy maker, std::string_view with) { return run_program(program, with, maker, fs::ScopedTempDir("cbrun").path(), microsoft); };
    const RunResult watcom = run(MadeBy::OpenWatcom, switches);
    if (!watcom.failed.empty()) return "Open Watcom's: " + watcom.failed;
    // (it passes over #pragma aux: a function whose instructions stand in one is missing then)
    const auto takes = [](const RunResult& r) { return r.failed.starts_with(kNotCompiled) ? !is_refused_c(r.failed) : r.failed.find("undefined symbol") == std::string::npos; };
    std::string asked(switches);
    RunResult theirs = run(MadeBy::Microsoft, asked);
    if (const std::string other = without_entries_for_windows(switches); !takes(theirs) && other != asked) {   // (what the program does is the same)
        asked = other;
        theirs = run(MadeBy::Microsoft, asked);
    }
    const bool is_taken = takes(theirs);
    if (is_taken && (!theirs.failed.empty() || theirs.results != watcom.results)) theirs = run(MadeBy::Microsoft, not_optimized(asked));
    if (!is_taken) theirs = run(MadeBy::OwnFront, not_optimized(std::string(switches)));
    const std::string other = is_taken ? "Microsoft's" : "our own without optimization";
    if (!theirs.failed.empty()) return other + ": " + theirs.failed;
    if (theirs.results != watcom.results) return "Open Watcom's gives other numbers than " + other;
    right.add(text, is_taken ? RecordedResults::From::Both : RecordedResults::From::OpenWatcom, std::vector<std::uint32_t>(watcom.results.begin(), watcom.results.end()));
    return {};
}

}  // namespace

Verdict difference_recorded(const RandomProgram& program, std::string_view switches, RecordedResults& right, MadeBy made_by) {
    std::string text = program.source;
    for (const std::string& call : program.calls) text += "\n" + call;
    std::string why;
    if (const auto microsoft = recording_with(0); microsoft && !right.of(text)) why = record(text, program, switches, *microsoft, right);
    const auto recorded = right.of(text);
    if (!recorded || recorded->size() != program.calls.size()) return {{}, "its results are not recorded" + (why.empty() ? why : ": " + why) + "\n"};
    const auto run = [&](std::size_t most) { return run_program(program, switches, made_by, fs::ScopedTempDir("cbrun").path(), {}, most); };
    RunResult ours = run(kMostInstructions);
    if (ours.failed.starts_with(kNoEnd)) ours = run(10 * kMostInstructions);
    return compared(program, ours, *recorded);
}

namespace {

// "# /AM /G2s /Ox" and a line of numbers for each set of switches.
std::string results_text(const std::vector<std::pair<std::string, RunResult>>& of) {
    std::string out;
    for (const auto& [switches, run] : of) {
        out += "# " + switches + "\n";
        for (std::size_t i = 0; i < run.results.size(); ++i) out += std::format("{}{:04x}", i == 0 ? "" : " ", run.results[i]);
        out += "\n";
    }
    return out;
}
std::optional<std::vector<std::uint16_t>> results_in(std::string_view record, std::string_view switches) {
    bool here = false;
    for (const std::string_view line : text::lines(record)) {
        if (line.starts_with("# ")) {
            here = line.substr(2) == switches;
            continue;
        }
        if (!here) continue;
        std::vector<std::uint16_t> out;
        for (const std::string_view word : text::split_ws(line)) out.push_back(text::parse_int<std::uint16_t>(word, 16).value_or(0));
        return out;
    }
    return std::nullopt;
}

}  // namespace

ProgramsRun run_folder(const std::filesystem::path& folder, const std::filesystem::path& microsoft, std::size_t jobs, MadeBy maker) {
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(folder))
        if (entry.path().extension() == ".c" || entry.path().extension() == ".cpp") files.push_back(entry.path());
    std::ranges::sort(files);
    std::vector<std::vector<std::string>> said(files.size());
    std::vector<std::size_t> programs(files.size());
    parallel::ThreadPool pool(jobs);
    parallel::parallel_for(pool, files.size(), [&](std::size_t n) {
        const std::string name = fs::to_text(files[n].filename());
        RandomProgram program;
        program.source = fs::read_text(files[n]);
        program.ours_alone = true;
        program.is_cpp = files[n].extension() == ".cpp";
        constexpr std::string_view kResults = " results[";      // (`unsigned results[40];`, or of int)
        const std::size_t at = program.source.find(kResults);
        const std::string_view rest = at == std::string::npos ? std::string_view{} : std::string_view(program.source).substr(at + kResults.size());
        const std::size_t count = text::parse_int<unsigned>(rest.substr(0, rest.find(']')), 10).value_or(0);
        for (std::size_t i = 0; i < count; ++i) program.calls.push_back(std::format("results[{}]", i));
        if (count == 0) {
            said[n].push_back(name + ": it has no results[...]");
            return;
        }
        const std::vector<std::string> all = switches_of(program.source, "/AM /G2s /Ox");
        const std::filesystem::path record = std::filesystem::path(files[n]).replace_extension(".results");
        const auto run = [&](const std::string& switches, MadeBy by, bool in_small_steps = false) {
            program.in_small_steps = in_small_steps;
            try {
                return run_program(program, switches, by, fs::ScopedTempDir("cbprog").path(), microsoft);
            } catch (const std::exception& e) {
                return RunResult{{}, e.what()};
            }
        };
        if (!microsoft.empty()) {
            std::vector<std::pair<std::string, RunResult>> made;
            const std::string before = std::filesystem::exists(record) ? fs::read_text(record) : std::string();
            for (const std::string& switches : all) {
                made.emplace_back(switches, run(switches, MadeBy::Microsoft));
                RunResult& judged = made.back().second;
                if (judged.failed.empty()) continue;
                // (a judge that cannot make the program, for want of a library, says nothing about what is recorded)
                std::optional<std::vector<std::uint16_t>> kept = results_in(before, switches);
                const bool is_kept = kept && !kept->empty();
                said[n].push_back(std::format("{} {}: Microsoft's: {}{}", name, switches, judged.failed, is_kept ? "; its record is kept as it was" : ""));
                if (is_kept) judged.results = std::move(*kept);
            }
            fs::write_text(record, results_text(made));
        }
        const std::string recorded = std::filesystem::exists(record) ? fs::read_text(record) : std::string();
        enum class Way { Usual, InSmallSteps, NotOptimized };
        const MadeBy made_by = program.is_cpp ? MadeBy::OwnFront : maker;
        for (const std::string& switches : all)
            for (const Way way : {Way::Usual, Way::InSmallSteps, Way::NotOptimized}) {
                if (made_by == MadeBy::OwnFront && way == Way::InSmallSteps) continue;
                ++programs[n];
                const std::string which = name + " " + switches + (way == Way::InSmallSteps ? " in small steps: " : way == Way::NotOptimized ? " without optimization: " : ": ");
                const RunResult ours = run(way == Way::NotOptimized ? not_optimized(switches) : switches, made_by, way == Way::InSmallSteps);
                if (!ours.failed.empty()) {
                    said[n].push_back(which + ours.failed);
                    continue;
                }
                const auto expected = results_in(recorded, switches);
                if (!expected || expected->size() != ours.results.size()) {
                    said[n].push_back(which + "there is no record of it");
                    continue;
                }
                for (std::size_t i = 0; i < ours.results.size(); ++i)
                    if (ours.results[i] != (*expected)[i]) said[n].push_back(std::format("{}results[{}] is {:04x}, not {:04x}", which, i, ours.results[i], (*expected)[i]));
            }
    });
    ProgramsRun out;
    for (std::size_t n = 0; n < files.size(); ++n) {
        out.programs += programs[n];
        out.wrong.insert(out.wrong.end(), said[n].begin(), said[n].end());
    }
    return out;
}

}  // namespace cb::build::compare
