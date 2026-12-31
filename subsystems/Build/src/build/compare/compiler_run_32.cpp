// cb-unity: alone
#include "build/compare/compiler_run_32.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <exception>
#include <format>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <utility>

#include "build/compare/compiler_compare.hpp"
#include "build/library_routines32.hpp"
#include "build/own_compiler.hpp"
#include "build/tools.hpp"
#include "core/bytes.hpp"
#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "core/unicorn_api.hpp"
#include "symbols/libraries/coff.hpp"
#include "toolchain/microsoft_switches.hpp"
#include "toolchain/x86asm/x86asm.hpp"

namespace cb::build::compare {

namespace {

namespace coff = symbols::libraries::coff;

// The memory both sides have at the same addresses: the variables the C names `extern`, with room between them.
struct Shared {
    std::string_view name, declared;
    std::uint32_t at = 0;
};
constexpr std::uint32_t kSharedAt = 0x20000, kSharedSize = 0x1000;
constexpr std::uint32_t kRecordSize = 16;
constexpr std::array<Shared, 20> kShared{{
    {"g0", "int g0", 0x20010}, {"g1", "int g1", 0x20020}, {"u0", "unsigned u0", 0x20030}, {"s0", "short s0", 0x20040}, {"w0", "unsigned short w0", 0x20050},
    {"c0", "char c0", 0x20060}, {"b0", "unsigned char b0", 0x20070}, {"hash", "int hash", 0x20080}, {"ga", "int ga[16]", 0x20100}, {"gs", "short gs[16]", 0x20180},
    {"gt", "char gt[16]", 0x201C0}, {"gr", "struct S gr[4]", 0x20200}, {"gp", "int *gp", 0x20090}, {"gu", "unsigned gu[16]", 0x20280},
    {"va", "volatile int va", 0x202D0}, {"vb", "volatile unsigned char vb", 0x202E0}, {"vs", "volatile short vs", 0x202F0},
    {"gq", "struct Q gq", 0x20240}, {"go", "struct O go", 0x20250}, {"gx", "struct X gx[3]", 0x20260},
}};
std::uint32_t shared(std::string_view name) {
    return std::ranges::find(kShared, name, &Shared::name)->at;
}

// Functions outside: each mixes its arguments into `hash` and leaves other values in ECX and EDX.
struct Outside {
    std::string_view name, declared, linked;
    RandomFunctions::Convention convention;
    int parameters;
};
constexpr std::array<Outside, 6> kOutside{{
    {"one_std", "int __stdcall one_std(int)", "_one_std@4", RandomFunctions::Convention::Standard, 1},
    {"two_std", "int __stdcall two_std(int, int)", "_two_std@8", RandomFunctions::Convention::Standard, 2},
    {"none_c", "int __cdecl none_c(void)", "_none_c", RandomFunctions::Convention::C, 0},
    {"two_c", "int __cdecl two_c(int, int)", "_two_c", RandomFunctions::Convention::C, 2},
    {"three_c", "int __cdecl three_c(int, int, int)", "_three_c", RandomFunctions::Convention::C, 3},
    {"three_fast", "int __fastcall three_fast(int, int, int)", "@three_fast@12", RandomFunctions::Convention::Fast, 3},
}};

constexpr int kTimes = 5;

class Maker {
public:
    Maker(std::uint32_t seed, Level level) : random_(seed), level_(level) {}

    RandomFunctions run() {
        program_.source = "struct S { int a; char b; unsigned char c; short d; unsigned e; struct S *next; };\nstruct Q { int x, y; };\nstruct O { char t[7]; };\nstruct X { short x, y; };\n";
        for (const Shared& s : kShared) program_.source += std::format("extern {};\n", s.declared);
        if (has(Level::Calls))
            for (const Outside& o : kOutside) program_.source += std::format("extern {};\n", o.declared);
        const int functions = 4 + pick(6);
        for (int i = 0; i < functions; ++i) function(i);
        for (int t = 0; t < kTimes; ++t)
            for (std::size_t i = 0; i < made_.size(); ++i) {
                RandomFunctions::Call c{static_cast<int>(i), {}};
                for (const std::string_view type : made_[i].parameters) arguments(type, c.arguments);
                program_.calls.push_back(std::move(c));
            }
        return std::move(program_);
    }

private:
    struct Variable {
        std::string name;
        std::string_view type;
    };
    struct Made {
        std::string name;
        std::vector<std::string_view> parameters;
        std::string_view result;
    };

    bool has(Level l) const { return level_ >= l; }
    int pick(int n) { return static_cast<int>(random_() % static_cast<std::uint32_t>(n)); }
    template <class T, std::size_t N>
    const T& one_of(const T (&a)[N]) {
        return a[pick(static_cast<int>(N))];
    }
    static bool is_pointer(std::string_view type) { return type.ends_with("*"); }

    static constexpr std::int32_t kNumbers[] = {0, 1, 2, 3, 4, 5, 7, 8, 10, 12, 15, 16, 48, 64, 100, 127, 128, 255, 256, 1000, 4096, 32767, 65535, 65536, 100000, -1, -2, -5, -100, -128, -129, 0x7FFFFFFF, -0x7FFFFFFF};
    std::string number() {
        const std::int32_t v = one_of(kNumbers);
        return pick(6) == 0 ? std::format("{}U", static_cast<std::uint32_t>(v)) : v < 0 ? std::format("({})", v) : std::to_string(v);
    }
    std::uint32_t argument(std::string_view type) {
        const auto element = [&](std::string_view array, int size) { return shared(array) + static_cast<std::uint32_t>(pick(8) * size); };
        if (type == "int *") return element("ga", 4);
        if (type == "short *") return element("gs", 2);
        if (type == "char *") return element("gt", 1);
        if (type == "struct S *") return shared("gr") + static_cast<std::uint32_t>(pick(4)) * kRecordSize;
        return pick(3) == 0 ? static_cast<std::uint32_t>(random_()) : static_cast<std::uint32_t>(one_of(kNumbers));
    }

    // (a record is given as the words it is made of; what it points to must be one of the records)
    void arguments(std::string_view type, std::vector<std::uint32_t>& to) {
        if (!is_record(type)) {
            to.push_back(argument(type));
            return;
        }
        for (int i = words_of(type); i > 0; --i) to.push_back(type == "struct S" && i == 1 ? argument("struct S *") : argument("int"));
    }
    static bool is_record(std::string_view type) { return type.starts_with("struct ") && !is_pointer(type); }
    static int words_of(std::string_view type) { return type == "struct S" ? 4 : type == "struct X" ? 1 : is_record(type) ? 2 : 1; }

    // Something a value can be stored in, of a type that is no pointer.
    std::string place() {
        std::vector<std::string> all{"g0", "g1", "u0"};
        if (has(Level::Narrow)) all.insert(all.end(), {"s0", "w0", "c0", "b0"});
        for (int again = 0; again < 3; ++again)
            for (const Variable& v : variables_) {
                if (is_record(v.type)) all.push_back(v.name + member(v.type));
                else if (!is_pointer(v.type)) all.push_back(v.name);
                else if (v.type == "struct S *")
                    for (const std::string_view m : {"a", "b", "c", "d", "e", "next->a"}) all.push_back(v.name + "->" + std::string(m));
                else {
                    all.push_back("*" + v.name);
                    all.push_back(std::format("{}[{}]", v.name, pick(4)));
                    all.push_back(std::format("{}[{} & 7]", v.name, simple()));
                }
            }
        if (has(Level::Pointers)) {
            all.push_back(std::format("ga[({}) & 15]", simple()));
            all.push_back(std::format("ga[{}]", pick(16)));
            all.push_back(std::format("gu[({}) & 7]", simple()));
            all.push_back(std::format("gs[({}) & 15]", simple()));
            all.push_back(std::format("gt[({}) & 15]", simple()));
            all.push_back(std::format("gr[({}) & 3].{}", simple(), pick(2) ? "a" : "d"));
            all.push_back(std::format("gr[{}].{}", pick(4), pick(2) ? "e" : "b"));
            all.push_back(std::format("gp[{}]", pick(4)));
        }
        if (has(Level::Volatile)) all.insert(all.end(), {"va", "vb", "vs", "va"});
        if (has(Level::Records)) all.insert(all.end(), {"gq" + member("struct Q"), "go" + member("struct O"), std::format("gx[{}]", pick(3)) + member("struct X"), std::format("gx[({}) & 1]", simple()) + member("struct X")});
        return all[static_cast<std::size_t>(pick(static_cast<int>(all.size())))];
    }
    std::string member(std::string_view type) {
        static constexpr std::string_view kOfS[] = {".a", ".b", ".c", ".d", ".e", ".next->a"}, kOfTwo[] = {".x", ".y"};
        return type == "struct S" ? std::string(one_of(kOfS)) : type == "struct O" ? std::format(".t[{}]", pick(7)) : std::string(one_of(kOfTwo));
    }
    std::string simple() {
        std::vector<std::string> all{number()};
        for (int again = 0; again < 2; ++again)
            for (const Variable& v : variables_)
                if (!is_pointer(v.type) && !is_record(v.type)) all.push_back(v.name);
        for (const std::string& c : counters_) all.push_back(c);
        return all[static_cast<std::size_t>(pick(static_cast<int>(all.size())))];
    }
    std::string value(int depth) {
        if (depth <= 0 || pick(5) == 0) return pick(4) == 0 ? number() : pick(2) == 0 ? simple() : place();
        const auto a = [&] { return value(depth - 1); };
        const auto count = [&] { return pick(3) ? std::to_string(pick(32)) : std::format("({} & 31)", simple()); };
        switch (pick(has(Level::Branches) ? 24 : has(Level::Calls) ? 20 : has(Level::Narrow) ? 19 : 17)) {
        case 0: case 1: case 2: return std::format("({} + {})", a(), a());
        case 3: case 4: return std::format("({} - {})", a(), a());
        case 5: return std::format("({} * {})", a(), a());
        case 6: return std::format("({} & {})", a(), a());
        case 7: return std::format("({} | {})", a(), a());
        case 8: return std::format("({} ^ {})", a(), a());
        case 9: return std::format("({} << {})", a(), count());
        case 10: return std::format("({} >> {})", a(), count());
        case 11: {
            static constexpr std::string_view kDivisors[] = {"2", "3", "4", "7", "8", "10", "16U", "100", "4096", "60000U", "-3", "-8", "5U"};
            return std::format("({} {} {})", a(), pick(2) ? "/" : "%", one_of(kDivisors));
        }
        case 12: return std::format("({} {} (({} & 15) + 1))", a(), pick(2) ? "/" : "%", simple());
        case 13: return std::format("(- {})", a());
        case 14: return std::format("(~{})", a());
        case 15: return std::format("({} * {})", a(), number());
        case 16: return std::format("(({}){})", pick(2) ? "unsigned" : "int", a());
        case 17: case 18: return std::format("(({}){})", type(), a());
        case 19: return call_outside(depth);
        case 20: return std::format("(!{})", a());
        case 21: return std::format("({} ? {} : {})", test(depth - 1), a(), a());
        case 22: return std::format("({} {} {})", a(), relation(), a());
        default: return test(depth - 1);
        }
    }
    // (one in a statement: `hash` asks for their order)
    std::string call_outside(int depth) {
        if (std::exchange(called_, true)) return place();
        const Outside& o = kOutside[static_cast<std::size_t>(pick(static_cast<int>(kOutside.size())))];
        std::string arguments;
        for (int i = 0; i < o.parameters; ++i) arguments += (arguments.empty() ? "" : ", ") + value(depth - 1);
        return std::format("{}({})", o.name, arguments);
    }
    std::string_view relation() {
        static constexpr std::string_view k[] = {"==", "!=", "<", "<=", ">", ">="};
        return one_of(k);
    }
    std::string test(int depth) {
        // (a call in the second half of && is made or not: the same with both)
        switch (pick(6)) {
        case 0: return std::format("({} && {})", value(depth), value(depth));
        case 1: return std::format("({} || {})", value(depth), value(depth));
        case 2: return std::format("({} & {})", simple(), 1 << pick(15));
        case 3: return simple();
        default: return std::format("({} {} {})", value(depth), relation(), value(depth));
        }
    }
    std::string_view type() {
        static constexpr std::string_view k[] = {"int", "int", "int", "unsigned", "char", "unsigned char", "short", "unsigned short"};
        return has(Level::Narrow) ? one_of(k) : pick(3) ? "int" : "unsigned";
    }
    std::string_view parameter_type() {
        static constexpr std::string_view k[] = {"int *", "char *", "struct S *", "short *"};
        if (has(Level::Records) && pick(6) == 0) return record_type();
        return !has(Level::Pointers) || pick(3) ? type() : one_of(k);
    }
    std::string_view record_type() {
        static constexpr std::string_view k[] = {"struct S", "struct S", "struct Q", "struct O", "struct X"};
        return one_of(k);
    }

    void line(const std::string& s) { program_.source += std::string(static_cast<std::size_t>(indent_) * 4, ' ') + s + "\n"; }
    void block(int depth) {
        ++indent_;
        const int n = 1 + pick(3);
        for (int i = 0; i < n; ++i) statement(depth);
        --indent_;
    }

    std::string counter() { return std::format("n{}", counted_++); }
    // Where an array of the type begins, or a little further on: eight more can be reached from there.
    std::string into_array(std::string_view type) {
        if (type == "struct S *") return std::format("&gr[{} & 3]", simple());
        const std::string_view array = type == "int *" ? "ga" : type == "short *" ? "gs" : "gt";
        return pick(3) == 0 ? std::string(array) : pick(2) ? std::format("{} + {}", array, pick(8)) : std::format("&{}[{} & 7]", array, simple());
    }
    std::string pointer(std::string_view type) {
        std::vector<std::string> all{into_array(type)};
        for (const Variable& v : variables_)
            if (v.type == type) all.push_back(v.name);
        if (type == "struct S *" && all.size() > 1) all.push_back(all.back() + "->next");
        return all[static_cast<std::size_t>(pick(static_cast<int>(all.size())))];
    }
    // A record of the type: a variable, one of an array, or what a pointer points to.
    std::string record(std::string_view type) {
        std::vector<std::string> all;
        if (type == "struct S") all = {std::format("gr[{}]", pick(4)), std::format("gr[{} & 3]", simple()), "*(" + pointer("struct S *") + ")"};
        else if (type == "struct X") all = {std::format("gx[{}]", pick(3)), std::format("gx[{} & 1]", simple())};
        else all = {type == "struct Q" ? "gq" : "go"};
        for (int again = 0; again < 2; ++again)
            for (const Variable& v : variables_)
                if (v.type == type) all.push_back(v.name);
        return all[static_cast<std::size_t>(pick(static_cast<int>(all.size())))];
    }
    std::string of_type(std::string_view type) { return is_record(type) ? record(type) : is_pointer(type) ? pointer(type) : value(1); }

    // A way out of what stands around: of a loop, a switch or the function.
    std::string leave() {
        const int n = pick(6);
        if (n < 3 && breakable_ > 0) return "break;";
        if (n < 5 && loops_ > 0) return "continue;";
        return result_ == "void" ? "return;" : std::format("return {};", of_type(result_));
    }
    void inner(int depth, bool loop) {
        loops_ += loop ? 1 : 0;
        ++breakable_;
        ++indent_;
        const std::size_t before = variables_.size();
        if (pick(3) == 0) {   // a variable of its own
            line("{");
            const std::string_view t = pick(4) ? type() : "int *";
            const std::string n = std::format("l{}", counted_++);
            line(std::format("{} {} = {};", t, n, of_type(t)));
            variables_.push_back({n, t});
        }
        const bool own = variables_.size() != before;
        for (int n = pick(3); n >= 0; --n) statement(depth);
        if (own) line("}");
        variables_.resize(before);
        --indent_;
        --breakable_;
        loops_ -= loop ? 1 : 0;
    }
    // A loop, which ends whatever is in it.
    void counted_loop(int depth) {
        const std::string n = counter();
        const int times = 1 + pick(5), kind = pick(6);
        const bool up = pick(3) == 0;
        line("{");
        line(std::format("int {} = {};", n, up ? "0" : pick(3) ? std::to_string(times) : std::format("({} & 3)", simple())));
        if (up) line(kind < 4 ? std::format("for (; {0} < {1}; {0}++) {{", n, pick(3) ? std::to_string(times) : std::format("({} & 3)", simple())) : std::format("while ({}++ < {}) {{", n, times));
        else
            line(kind == 0 ? std::format("while ({}-- > 0) {{", n) : kind == 1 ? "do {" : kind == 2 ? std::format("for (; {0} > 0; {0}--) {{", n)
                 : kind == 3 ? std::format("for (;;) {{ if (--{} < 0) break;", n) : kind == 4 ? std::format("while ({} && {}-- > 0) {{", test(0), n) : std::format("for (; {0}; --{0}) {{", n));
        counters_.push_back(n);
        inner(depth - 1, true);
        counters_.pop_back();
        line(!up && kind == 1 ? std::format("}} while (--{} > 0);", n) : "}");
        line("}");
    }
    // A pointer that goes along an array.
    void walking_loop(int depth) {
        static constexpr std::string_view k[] = {"int *", "char *", "struct S *", "short *"};
        const std::string_view t = one_of(k), array = t == "int *" ? "ga" : t == "short *" ? "gs" : t == "char *" ? "gt" : "gr";
        const std::string n = counter();
        const int times = t == "struct S *" ? 3 : 1 + pick(8);
        line("{");
        line(std::format("{}{};", t, n));
        line(pick(2) ? std::format("for ({0} = {1}; {0} < {1} + {2}; {0}++) {{", n, array, times) : std::format("for ({0} = {1} + {2}; {0}-- > {1};) {{", n, array, times));
        variables_.push_back({n, t});
        inner(depth - 1, true);
        variables_.pop_back();
        line("}");
        line("}");
    }
    void any_switch(int depth) {
        static constexpr int kSteps[] = {1, 2, 3, 4, 5, 8, 10, 16, 300};
        const int kind = pick(6), step = one_of(kSteps), from = pick(3) ? pick(20) - 6 : 0, most = 1 + pick(12);
        std::set<int> values;
        for (int i = 0; i < most; ++i)
            values.insert(kind < 2 ? i : kind == 2 ? from + i * step : kind == 3 ? from + i + (i > most / 2 ? 40 : 0) : kind == 4 ? pick(200) - 50 : static_cast<int>(random_()));
        const std::string of = simple();
        const std::string_view as = pick(4) ? "" : pick(2) ? "(unsigned)" : "(char)";
        switch (pick(4)) {
        case 0: line(std::format("switch ({}{}) {{", as, of)); break;
        case 1: line(std::format("switch ({}({} & 7)) {{", as, of)); break;
        case 2: line(std::format("switch ({}(({} & 15) * {} + {})) {{", as, of, kind == 2 ? step : 1, from)); break;
        default: line(std::format("switch ({}(({} & 63) + {})) {{", as, of, kind == 5 ? 0 : *values.begin())); break;
        }
        int before_default = pick(3) ? pick(static_cast<int>(values.size()) + 1) : -1;
        for (auto v = values.begin();;) {
            if (before_default-- == 0) {
                line("default:");
                if (pick(4)) inner(depth - 1, false);
                line(pick(4) ? "    break;" : "    ;");
            }
            if (v == values.end()) break;
            for (int same = pick(3) ? 1 : 1 + pick(4); same > 0 && v != values.end(); --same) line(std::format("case {}:", *v++));
            if (pick(6) == 0) continue;
            inner(depth - 1, false);
            if (pick(4)) line("    " + (pick(3) ? std::string("break;") : leave()));
        }
        line("    ;");
        line("}");
    }
    void any_if(int depth) {
        line(std::format("if ({}) {{", test(1)));
        block(depth - 1);
        if (pick(2)) line("    " + leave());
        if (pick(2)) {
            line("} else {");
            block(depth - 1);
            if (pick(3) == 0) line("    " + leave());
        }
        line("}");
    }
    // One of the functions made before this one. (Alone: what it changes is not used beside it.)
    void own_call() {
        const Made& f = made_[static_cast<std::size_t>(pick(static_cast<int>(made_.size())))];
        std::string given;
        for (const std::string_view t : f.parameters) given += (given.empty() ? "" : ", ") + of_type(t);
        const std::string call = std::format("{}({})", f.name, given);
        if (f.result == "void" || pick(6) == 0) line(call + ";");
        else if (is_record(f.result) && pick(3) == 0) line(std::format("g0 = {}{};", call, f.result == "struct S" ? ".d" : f.result == "struct O" ? ".t[2]" : ".y"));
        else line(std::format("{} = {};", is_record(f.result) ? record(f.result) : place(), call));
    }
    void other_pointer() {
        std::vector<Variable> all;
        for (const Variable& v : variables_)
            if (is_pointer(v.type) && !v.name.starts_with("n")) all.push_back(v);
        if (all.empty()) return;
        const Variable& v = all[static_cast<std::size_t>(pick(static_cast<int>(all.size())))];
        line(std::format("{} = {};", v.name, pointer(v.type)));
    }
    void meeting(int depth) {
        called_ = false;
        if (depth <= 0) {
            if (breakable_ > 0 && pick(3) == 0) line(std::format("if ({}) {}", test(0), leave()));
            else other_pointer();
            return;
        }
        switch (pick(12)) {
        case 0: case 1: case 2: counted_loop(depth); break;
        case 3: walking_loop(depth); break;
        case 4: case 5: case 6: any_switch(depth); break;
        case 7: case 8: any_if(depth); break;
        case 9: line(std::format("if ({}) {}", test(1), leave())); break;
        case 10: other_pointer(); break;
        default:
            if (loops_ == 0 && !made_.empty()) own_call();
            else other_pointer();
        }
    }

    void statement(int depth) {
        static constexpr std::string_view kChanges[] = {"+=", "-=", "&=", "|=", "^="};
        if (has(Level::Records) && pick(5) == 0) {
            const std::string_view t = record_type();
            line(std::format("{} = {};", record(t), record(t)));
            return;
        }
        if (has(Level::Meetings) && (depth > 0 ? pick(3) != 0 : pick(6) == 0)) {
            meeting(depth);
            return;
        }
        called_ = false;
        const bool nests = depth > 0 && has(Level::Branches);
        switch (pick(nests ? has(Level::Switches) ? 16 : has(Level::Loops) ? 15 : 12 : 9)) {
        case 0: case 1: case 2: line(std::format("{} = {};", place(), value(2))); break;
        case 3: line(std::format("{} {} {};", place(), one_of(kChanges), value(1))); break;
        case 4: line(std::format("({}){};", place(), pick(2) ? "++" : "--")); break;
        case 5: line(std::format("{} {} {};", place(), pick(2) ? "<<=" : ">>=", 1 + pick(5))); break;
        case 6: {
            static constexpr std::string_view kOperators[] = {"*=", "/=", "%="};
            const std::string_view op = one_of(kOperators);
            line(std::format("{} {} {};", place(), op, op == "*=" ? value(1) : std::format("(({} & 7) + 1)", simple())));
            break;
        }
        case 7: case 8:
            if (has(Level::Calls) && pick(2)) line(std::format("{};", call_outside(2)));
            else line(std::format("{} = {};", place(), value(1)));
            break;
        case 9: case 10:
            line(std::format("if ({}) {{", test(1)));
            block(depth - 1);
            if (pick(2)) {
                line("} else {");
                block(depth - 1);
            }
            line("}");
            break;
        case 11: line(std::format("if ({}) return {};", test(1), result_ == "void" ? "" : of_type(result_))); break;
        case 12: case 13: {   // a loop that counts up
            const std::string n = std::format("n{}", counted_++);
            line("{");
            ++indent_;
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
        case 14: {   // one that counts down
            const std::string n = std::format("n{}", counted_++);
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
        default: {
            line(std::format("switch ({}) {{", pick(2) ? simple() : std::format("({} & 7)", simple())));
            const bool dense = pick(2) != 0;
            const int cases = 2 + pick(9);
            for (int i = 0; i < cases; ++i) {
                line(std::format("case {}:", dense ? i : i * i * 5 - 3));
                block(0);
                if (pick(4)) line("    break;");
            }
            if (pick(2)) {
                line("default:");
                block(0);
            }
            line("    ;");   // (a label needs a statement, and the last block may have none)
            line("}");
            break;
        }
        }
    }

    // A loop that counts a parameter down, three times at most, and may take a pointer along an array.
    void walk() {
        std::string count, pointer, array;
        for (const Variable& v : variables_) {
            if (is_record(v.type)) continue;
            if (!is_pointer(v.type)) count = v.name;
            else if (v.type != "struct S *") {
                pointer = v.name;
                array = v.type == "int *" ? "ga" : v.type == "short *" ? "gs" : "gt";
            }
        }
        if (count.empty()) return;
        static constexpr std::string_view kSums[] = {"g0", "u0", "g1"};
        const std::string_view sum = one_of(kSums);
        const std::string step = pointer.empty() ? std::format("{} += {};", sum, count)
                                 : pick(2)       ? std::format("{} += *{}++;", sum, pointer)
                                 : pick(2)       ? std::format("*{}++ = {};", pointer, count)
                                                 : std::format("{0} ^= *{1}; {1}++;", sum, pointer);
        switch (pick(4)) {
        case 0: line(std::format("do {{ {} }} while (--{} & 3);", step, count)); break;
        case 1: line(std::format("while ({0} & 3) {{ {1} {0}--; }}", count, step)); break;
        case 2: line(std::format("while ({}-- & 3) {{ {} }}", count, step)); break;
        default: line(std::format("for (; ({0} & 3) != 0; {0}--) {{ if ({0} == 2) continue; {1} }}", count, step)); break;
        }
        if (!pointer.empty()) line(std::format("{} = {};", pointer, array));
    }

    // A variable of one of the types, of the function's outermost block.
    void local(std::string_view a, std::string_view b, std::string_view c, std::string_view d) {
        const std::string_view types[] = {a, b, c, d};
        const std::string_view t = one_of(types);
        const std::string n = std::format("v{}", variables_.size());
        line(std::format("{} {} = {};", t, n, of_type(t)));
        variables_.push_back({n, t});
    }

    void function(int which) {
        static constexpr std::string_view kConventions[] = {"", "__stdcall ", "__stdcall ", "__fastcall "};
        Made f{std::format("f{}", which), {}, {}};
        result_ = pick(6) ? type() : "void";
        if (has(Level::Records) && pick(4) == 0) result_ = record_type();
        f.result = result_;
        variables_.clear();
        counters_.clear();
        std::string parameters;
        for (int i = pick(5); i > 0; --i) {
            const std::string_view t = parameter_type();
            const std::string n = std::format("p{}", variables_.size());
            f.parameters.push_back(t);
            variables_.push_back({n, t});
            parameters += std::format("{}{} {}", parameters.empty() ? "" : ", ", t, n);
        }
        const int convention = pick(4);
        program_.source += std::format("{} {}{}({}) {{\n", result_, kConventions[convention], f.name, parameters.empty() ? "void" : parameters);
        indent_ = 1;
        for (int i = pick(4); i > 0; --i) {
            const std::string_view t = type();
            const std::string n = std::format("v{}", variables_.size());
            line(std::format("{} {} = {};", t, n, pick(2) ? number() : simple()));
            variables_.push_back({n, t});
        }
        if (has(Level::Meetings))
            for (int i = pick(3); i > 0; --i) local("int *", "char *", "short *", "struct S *");
        if (has(Level::Records))
            for (int i = pick(3); i > 0; --i) local("struct S", "struct Q", "struct O", "struct X");
        if (has(Level::Volatile) && pick(3) == 0) {
            const std::string n = std::format("v{}", variables_.size());
            line(std::format("volatile {} {} = {};", type(), n, simple()));
            variables_.push_back({n, "int"});
        }
        if (has(Level::Loops) && pick(3) == 0) walk();
        for (int i = pick(5); i > 0; --i) statement(has(Level::Meetings) ? 3 : 2);
        called_ = false;
        if (result_ != "void") line(std::format("return {};", is_record(result_) ? record(result_) : value(2)));
        program_.source += "}\n";
        RandomFunctions::Function said;
        said.name = f.name;
        said.convention = convention == 0 ? RandomFunctions::Convention::C : convention == 3 ? RandomFunctions::Convention::Fast : RandomFunctions::Convention::Standard;
        said.result = result_ == "void" ? 0 : result_.ends_with("char") ? 1 : result_.ends_with("short") ? 2 : 4;
        said.gives_record = result_ == "struct S" || result_ == "struct O";
        if (result_ == "struct Q") said.result = 8;
        for (const std::string_view t : f.parameters) {
            if (convention == 3 && !is_record(t) && said.in_registers.size() < 2) said.in_registers.push_back(said.parameters);
            said.parameters += words_of(t);
        }
        program_.functions.push_back(said);
        made_.push_back(std::move(f));
    }

    std::mt19937 random_;
    Level level_;
    RandomFunctions program_;
    std::vector<Made> made_;
    std::vector<Variable> variables_;
    std::vector<std::string> counters_;
    std::string_view result_;
    int indent_ = 1, counted_ = 0;
    int loops_ = 0, breakable_ = 0;   // how many are around the statement made: loops, and loops and switches
    bool called_ = false;
};

void put32(Bytes& b, std::size_t at, std::uint32_t v) {
    for (std::size_t i = 0; i < 4; ++i) b[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
}
std::uint32_t get32(ByteView b, std::size_t at) { return b[at] | static_cast<std::uint32_t>(b[at + 1]) << 8 | static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24; }

Bytes code_outside(const Outside& o) {
    Bytes c;
    const auto put = [&](std::initializer_list<int> bytes) { for (const int b : bytes) c.push_back(static_cast<std::uint8_t>(b)); };
    const auto address = [&](std::uint32_t v) { c.resize(c.size() + 4); put32(c, c.size() - 4, v); };
    put({0xA1}); address(shared("hash"));                                   // mov eax,[hash]
    const int in_registers = o.convention == RandomFunctions::Convention::Fast ? std::min(o.parameters, 2) : 0;
    for (int i = 0; i < o.parameters; ++i) {
        put({0x6B, 0xC0, 0x1F});                                            // imul eax,eax,31
        if (i < in_registers) put({0x03, i == 0 ? 0xC1 : 0xC2});            // add eax,ecx / edx
        else put({0x03, 0x44, 0x24, 4 + 4 * (i - in_registers)});           // add eax,[esp+n]
    }
    put({0x40, 0xA3}); address(shared("hash"));                             // inc eax; mov [hash],eax
    put({0xB9}); address(0xC0C0C0C0);                                       // mov ecx,...
    put({0xBA}); address(0xD0D0D0D0);                                       // mov edx,...
    if (o.convention == RandomFunctions::Convention::C) put({0xC3});
    else put({0xC2, 4 * (o.parameters - in_registers), 0});
    return c;
}

// The routines of the C library that code of 32 bits calls, as they are in memory: a jump to each first, in the order of the names.
const std::vector<std::string>& library_names() {
    static const std::vector<std::string> names = {"__allmul", "__alldiv", "__allrem", "__aulldiv", "__aullrem", "__allshl", "__allshr", "__aullshr", "__ftol", "__chkstk", "__alloca_probe", "_memset", "_memcpy", "_strcpy"};
    return names;
}
constexpr std::string_view kStrings =
    "_memset:\n    push edi\n    mov edi, [esp+8]\n    mov eax, [esp+12]\n    mov ecx, [esp+16]\n    rep stosb\n    mov eax, [esp+8]\n    pop edi\n    ret\n"
    "_memcpy:\n    push esi\n    push edi\n    mov edi, [esp+12]\n    mov esi, [esp+16]\n    mov ecx, [esp+20]\n    rep movsb\n    mov eax, [esp+12]\n    pop edi\n    pop esi\n    ret\n"
    "_strcpy:\n    push esi\n    push edi\n    mov edi, [esp+12]\n    mov esi, [esp+16]\n.next:\n    lodsb\n    stosb\n    test al, al\n    jnz .next\n    mov eax, [esp+12]\n    pop edi\n    pop esi\n    ret\n";
constexpr std::uint32_t kLibraryAt = 0x4F0000, kJump = 5;
constexpr std::string_view kAsksFor = "it asks for ";   // (and the symbol's name)
const Bytes& library_code() {
    static const Bytes code = [] {
        std::string jumps;
        std::set<std::string> names = {"codebreaker_divide"};
        for (const std::string& name : library_names()) {
            if (kStrings.find(name + ":") == std::string_view::npos) names.insert(name);
            jumps += "    jmp near " + name + "\n";
        }
        const std::string source = std::format("org {}\n", kLibraryAt) + text::replace_all(library_routines32_source(names), "segment _TEXT use32 class=CODE align=16\n", jumps) + std::string(kStrings);
        x86asm::Request request;
        request.cwd = "C:/t";
        request.args = {"-f", "bin", "-w-all", "-o", "t.bin", "t.asm"};
        request.files["C:/t/t.asm"] = Bytes(source.begin(), source.end());
        const auto made = x86asm::assemble(request);
        if (made.files.empty()) throw Error("the library's routines are not assembled: " + made.messages);
        return made.files.begin()->second;
    }();
    return code;
}

// One side: an object's sections laid out and called into.
class Side {
public:
    explicit Side(ByteView object, std::uint8_t filler) : engine_(UC_ARCH_X86, UC_MODE_32), filler_(filler) {
        const auto& uc = emu::unicorn::api();
        emu::unicorn::check(uc.uc_mem_map(engine_.get(), kSharedAt, kSharedSize, UC_PROT_ALL), "uc_mem_map");
        emu::unicorn::check(uc.uc_mem_map(engine_.get(), kStackAt, kStackSize, UC_PROT_ALL), "uc_mem_map");
        emu::unicorn::check(uc.uc_mem_map(engine_.get(), kImageAt, kImageSize, UC_PROT_ALL), "uc_mem_map");
        // (as Windows begins a program: 53 bits. Unset it is 0, which the first (int)x would put back as 24 bits)
        const std::uint16_t control = 0x27F;
        emu::unicorn::check(uc.uc_reg_write(engine_.get(), UC_X86_REG_FPCW, &control), "uc_reg_write");
        lay_out(object);
        for (const auto& [instruction, done] : {std::pair{UC_X86_INS_IN, reinterpret_cast<void*>(&read_port)}, std::pair{UC_X86_INS_OUT, reinterpret_cast<void*>(&write_port)}}) {
            uc_hook hook = 0;
            emu::unicorn::check(uc.uc_hook_add(engine_.get(), &hook, UC_HOOK_INSN, done, &ports_, 1, 0, instruction), "uc_hook_add");
        }
        Bytes memory(kSharedSize, 0x55);
        std::mt19937 random(12345);
        for (std::size_t i = 0x10; i < 0x300; ++i) memory[i] = static_cast<std::uint8_t>(random() % 7 == 0 ? random() : random() % 5);
        for (std::uint32_t i = 0; i < 4; ++i) put32(memory, shared("gr") - kSharedAt + i * kRecordSize + 12, shared("gr") + ((i + 1) & 3) * kRecordSize);
        put32(memory, shared("gp") - kSharedAt, shared("ga") + 16);
        emu::unicorn::check(uc.uc_mem_write(engine_.get(), kSharedAt, memory.data(), memory.size()), "uc_mem_write");
    }

    struct After {
        std::uint32_t result = 0, upper = 0;   // EAX, and EDX where the result has 8 bytes
        Bytes memory;
        std::string failed;
    };
    // What is at the name.
    std::vector<std::uint32_t> words(const std::string& name, std::size_t many) {
        const auto at = symbols_.find(name);
        if (at == symbols_.end()) throw Error("no " + name);
        Bytes all(4 * many);
        emu::unicorn::check(emu::unicorn::api().uc_mem_read(engine_.get(), at->second, all.data(), all.size()), "uc_mem_read");
        std::vector<std::uint32_t> out;
        for (std::size_t i = 0; i < many; ++i) out.push_back(get32(all, 4 * i));
        return out;
    }
    After call(const RandomFunctions::Function& f, const std::vector<std::uint32_t>& arguments) {
        After out;
        const auto& uc = emu::unicorn::api();
        const std::string name = f.convention == RandomFunctions::Convention::C ? "_" + f.name
                                 : std::format("{}{}@{}", f.convention == RandomFunctions::Convention::Fast ? '@' : '_', f.name, 4 * f.parameters);
        const auto at = symbols_.find(name);
        if (at == symbols_.end()) {
            out.failed = "no " + name;
            return out;
        }
        std::vector<std::uint32_t> given;
        if (f.gives_record) given.push_back(kGivenAt);
        for (std::size_t i = 0; i < arguments.size(); ++i)
            if (std::ranges::find(f.in_registers, static_cast<int>(i)) == f.in_registers.end()) given.push_back(arguments[i]);
        const auto in_register = [&](std::size_t i, std::uint32_t other) { return i < f.in_registers.size() ? arguments[static_cast<std::size_t>(f.in_registers[i])] : other; };
        Bytes stack(kStackSize, filler_);
        const std::uint32_t sp = 0x8000;
        put32(stack, sp, kEnd);
        for (std::size_t i = 0; i < given.size(); ++i) put32(stack, sp + 4 + 4 * i, given[i]);
        emu::unicorn::check(uc.uc_mem_write(engine_.get(), kStackAt, stack.data(), stack.size()), "uc_mem_write");
        const std::uint32_t rubbish = filler_ * 0x01010101u;
        const std::array<std::pair<int, std::uint32_t>, 8> before{{{UC_X86_REG_EAX, rubbish}, {UC_X86_REG_ECX, in_register(0, rubbish + 1)}, {UC_X86_REG_EDX, in_register(1, rubbish + 2)},
                                                                   {UC_X86_REG_EBX, 0x11112222}, {UC_X86_REG_ESI, 0x33334444}, {UC_X86_REG_EDI, 0x55556666}, {UC_X86_REG_EBP, 0x77778888}, {UC_X86_REG_ESP, kStackAt + sp}}};
        for (const auto& [reg, v] : before) {
            const std::uint64_t wide = v;
            emu::unicorn::check(uc.uc_reg_write(engine_.get(), reg, &wide), "uc_reg_write");
        }
        const auto reg = [&](int id) {
            std::uint64_t v = 0;
            emu::unicorn::check(uc.uc_reg_read(engine_.get(), id, &v), "uc_reg_read");
            return static_cast<std::uint32_t>(v);
        };
        constexpr std::size_t kMost = 2'000'000;
        const uc_err e = uc.uc_emu_start(engine_.get(), at->second, kEnd, 0, kMost);
        const std::uint32_t ip = reg(UC_X86_REG_EIP);
        if (e != UC_ERR_OK) out.failed = std::format("it crashed: error {} at {:x}", static_cast<int>(e), ip - at->second);
        else if (ip != kEnd) out.failed = std::format("it did not end: at {:x}", ip - at->second);
        else {
            const std::uint32_t popped = f.convention == RandomFunctions::Convention::C ? 0 : static_cast<std::uint32_t>(4 * given.size());
            if (reg(UC_X86_REG_ESP) != kStackAt + sp + 4 + popped) out.failed = std::format("ESP is off by {}", static_cast<int>(reg(UC_X86_REG_ESP) - (kStackAt + sp + 4 + popped)));
            for (std::size_t i = 3; i < 7; ++i)
                if (reg(before[i].first) != before[i].second) out.failed = "a register of the caller's is not kept";
        }
        out.result = reg(UC_X86_REG_EAX);
        if (f.result == 8) out.upper = reg(UC_X86_REG_EDX);
        if (f.result < 4) out.result &= (1u << (8 * f.result)) - 1;
        out.memory.resize(kSharedSize);
        emu::unicorn::check(uc.uc_mem_read(engine_.get(), kSharedAt, out.memory.data(), out.memory.size()), "uc_mem_read");
        return out;
    }

private:
    static constexpr std::uint32_t kStackAt = 0x30000, kStackSize = 0x10000, kImageAt = 0x400000, kImageSize = 0x100000, kEnd = 0x41F000;
    static constexpr std::uint32_t kGivenAt = kSharedAt + 0x320;   // where a record goes that a function gives

    // A port gives what was written to it last, and before that a number that tells its own.
    using Ports = std::map<std::uint32_t, std::uint32_t>;
    static std::uint32_t port_mask(int size) { return size == 4 ? 0xFFFFFFFFu : (1u << (8 * size)) - 1; }
    static std::uint32_t read_port(uc_engine*, std::uint32_t port, int size, void* ports) {
        return static_cast<Ports*>(ports)->try_emplace(port, kPortsHold + port).first->second & port_mask(size);
    }
    static void write_port(uc_engine*, std::uint32_t port, int size, std::uint32_t value, void* ports) {
        std::uint32_t& held = static_cast<Ports*>(ports)->try_emplace(port, kPortsHold + port).first->second;
        held = (held & ~port_mask(size)) | (value & port_mask(size));
    }

    void lay_out(ByteView data) {
        const coff::Object object = coff::Object::parse(data);
        std::uint32_t next = kImageAt;
        std::vector<std::uint32_t> placed;
        for (const coff::Section& s : object.sections()) {
            const bool is_loaded = (s.chars & 0x00000A00) == 0 && !s.name.starts_with(".debug");   // (not what is for the linker only)
            placed.push_back(is_loaded ? next : 0);
            if (is_loaded) next = (next + std::max<std::uint32_t>(s.size, 1) + 15) & ~15u;
        }
        std::map<std::string, std::uint32_t> others;     // (what the object does not hold)
        for (const Shared& s : kShared) others.emplace("_" + std::string(s.name), s.at);
        const auto& uc = emu::unicorn::api();
        for (const Outside& o : kOutside) {
            const Bytes code = code_outside(o);
            emu::unicorn::check(uc.uc_mem_write(engine_.get(), next, code.data(), code.size()), "uc_mem_write");
            others.emplace(o.linked, next);
            next = (next + static_cast<std::uint32_t>(code.size()) + 15) & ~15u;
        }
        emu::unicorn::check(uc.uc_mem_write(engine_.get(), kLibraryAt, library_code().data(), library_code().size()), "uc_mem_write");
        for (std::size_t i = 0; i < library_names().size(); ++i) others.emplace(library_names()[i], kLibraryAt + kJump * static_cast<std::uint32_t>(i));
        others.emplace("__fltused", kLibraryAt);
        for (const auto& s : object.symbols())
            if (s && s->sec > 0 && s->cls == 2) symbols_[s->name] = placed.at(static_cast<std::size_t>(s->sec) - 1) + s->value;
        for (std::size_t i = 0; i < object.sections().size(); ++i) {
            const coff::Section& s = object.sections()[i];
            if (placed[i] == 0 || s.ptr == 0) continue;
            const ByteView raw = object.raw_data(s);
            Bytes bytes(raw.begin(), raw.end());
            for (const coff::Relocation& r : object.relocations(s)) {
                const auto& symbol = object.symbols().at(r.symbol);
                if (!symbol) throw Error("a relocation without a symbol");
                std::uint32_t to = 0;
                if (symbol->sec > 0) to = placed.at(static_cast<std::size_t>(symbol->sec) - 1) + symbol->value;
                else if (const auto known = others.find(symbol->name); known != others.end()) to = known->second;
                else throw Error(std::string(kAsksFor) + symbol->name);
                constexpr std::uint16_t kDirect = 0x6, kRelative = 0x14;
                if (r.type != kDirect && r.type != kRelative) throw Error("a relocation of another kind");
                put32(bytes, r.offset, get32(bytes, r.offset) + to - (r.type == kRelative ? placed[i] + r.offset + 4 : 0));
            }
            if (!bytes.empty()) emu::unicorn::check(uc.uc_mem_write(engine_.get(), placed[i], bytes.data(), bytes.size()), "uc_mem_write");
        }
    }

    emu::unicorn::Handle engine_;
    std::uint8_t filler_;
    Ports ports_;
    std::map<std::string, std::uint32_t> symbols_;
};

// The object one of them makes of the program; `why`: why there is none.
Bytes compiled(const RandomFunctions& program, std::string_view switches, MadeBy maker, const std::filesystem::path& folder, const std::filesystem::path& microsoft, std::string& why) {
    fs::write_text(folder / "r.c", program.source);
    if (maker == MadeBy::Microsoft) {
        why = microsoft_object(microsoft, folder, "r.c", switches);
        return why.empty() ? fs::read_file(folder / "O.OBJ") : Bytes{};
    }
    if (maker == MadeBy::Pc) {
        // (/arch:IA32: the 8087, as ours; /GS-, /Zl: nothing of its library)
        process::ProcessSpec spec;
        spec.argv = {fs::to_text(microsoft), "/nologo", "/c", "/w", "/Od", "/GS-", "/Zl", "/arch:IA32", "/For.obj", "r.c"};
        spec.cwd = folder;
        spec.err = process::Capture::Merge;
        spec.timeout = std::chrono::minutes(2);
        const process::ProcessResult made = process::run(spec);
        if (made.ok()) return fs::read_file(folder / "r.obj");
        why = text::from_latin1(made.out);
        return {};
    }
    std::map<std::string, std::string> environment;
    if (program.all_to_one_generator && maker != MadeBy::OpenWatcom) environment["CB_OWN_CODE_WHOLE"] = "1";
    if (maker == MadeBy::OwnFront) {
        environment["CB_OWN_CODE_COFF"] = "1";
        std::vector<std::string> own{"/c", "/Zl", "/For.obj", "r.c"};
        for (const std::string_view word : text::split_ws(switches)) own.emplace_back(word);
        const tools::Run made = tools::compile_c(tools::Bits::ThirtyTwo, own, folder, environment);
        if (made.exit_code == 0) return fs::read_file(folder / "r.obj");
        why = made.out;
        return {};
    }
    std::vector<std::string> args = toolchain::compiler_arguments_32(switches);
    if (maker == MadeBy::OpenWatcom) {
        std::erase_if(args, [](const std::string& a) { return a.starts_with("-zms") || a.starts_with("-o"); });
        args.emplace_back("-od");
        args.emplace_back("-s");
    }
    args.emplace_back("-fo=r.obj");
    args.emplace_back("r.c");
    const tools::Run made = tools::compile(tools::Compiler::I386, args, folder, environment);
    if (made.exit_code != 0) {
        why = made.out + made.err;
        return {};
    }
    return fs::read_file(folder / "r.obj");
}

// Every call done by both; where they part.
// `judged_by`: the other one's switches.
Verdict beside(const RandomFunctions& program, std::string_view switches, MadeBy judge, const std::filesystem::path& keep, const std::filesystem::path& microsoft, MadeBy made_by, std::string_view judged_by);

}  // namespace

RandomFunctions random_functions(std::uint32_t seed, Level level) { return Maker(seed, level).run(); }

Verdict difference_32(const RandomFunctions& program, std::string_view switches, MadeBy judge, const std::filesystem::path& keep, const std::filesystem::path& microsoft, MadeBy ours) {
    const Verdict said = beside(program, switches, judge, keep, microsoft, ours, switches);
    if (said.differs.empty() || judge != MadeBy::Microsoft) return said;
    // (Visual C++ 2.0 has faults of its own: it shifts a byte whose upper bits it has not made)
    Verdict third = beside(program, switches, MadeBy::OpenWatcom, keep, microsoft, ours, switches);
    // (Open Watcom's object may be one that is not understood here; or it has faults, too)
    if (!third.differs.empty() || !third.not_judged.empty()) third = beside(program, switches, MadeBy::Microsoft, keep, microsoft, ours, "/Od");
    return third.differs.empty() && third.not_judged.empty() ? Verdict{{}, "Microsoft's is alone: " + said.differs} : said;
}

namespace {

Verdict beside(const RandomFunctions& program, std::string_view switches, MadeBy judge, const std::filesystem::path& keep, const std::filesystem::path& microsoft, MadeBy made_by, std::string_view judged_by) {
    const auto object = [&](MadeBy maker, bool is_judge, std::string& why) {
        const std::string_view with = is_judge ? judged_by : switches;
        if (keep.empty()) return compiled(program, with, maker, fs::ScopedTempDir("cbrun").path(), microsoft, why);
        const std::filesystem::path folder = keep / (!is_judge ? "own" : maker == made_by ? "unoptimized" : maker == MadeBy::OpenWatcom ? "watcom" : maker == MadeBy::Pc ? "pc" : "microsoft");
        std::filesystem::create_directories(folder);
        return compiled(program, with, maker, folder, microsoft, why);
    };
    std::string why;
    const Bytes theirs = object(judge, true, why);
    if (!why.empty()) return {{}, "the other one's is not compiled: " + why + "\n"};
    const Bytes ours = object(made_by, false, why);
    if (!why.empty()) return {"not compiled: " + why + "\n", {}};
    std::optional<Side> a, b;
    try {
        b.emplace(theirs, std::uint8_t{0xA5});
    } catch (const std::exception& e) {
        return {{}, std::string("the other one's: ") + e.what() + "\n"};
    }
    a.emplace(ours, std::uint8_t{0x5A});
    for (std::size_t i = 0; i < program.calls.size(); ++i) {
        const RandomFunctions::Call& c = program.calls[i];
        const RandomFunctions::Function& f = program.functions[static_cast<std::size_t>(c.function)];
        const Side::After right = b->call(f, c.arguments), got = a->call(f, c.arguments);
        if (!right.failed.empty()) return {{}, "the other one's " + f.name + ": " + right.failed + "\n"};
        std::string said;
        if (!got.failed.empty()) said = got.failed;
        else if (got.upper != right.upper) said = std::format("it gives {:x} above, not {:x}", got.upper, right.upper);
        else if (f.result != 0 && got.result != right.result) said = std::format("it gives {:x}, not {:x}", got.result, right.result);
        else if (got.memory != right.memory) {
            const auto at = std::ranges::mismatch(got.memory, right.memory).in1 - got.memory.begin();
            const std::uint32_t address = kSharedAt + static_cast<std::uint32_t>(at);
            const Shared* in = nullptr;
            for (const Shared& s : kShared)
                if (s.at <= address && (in == nullptr || s.at > in->at)) in = &s;
            said = std::format("{}+{} is {:02x}, not {:02x}", in == nullptr ? "?" : in->name, address - (in == nullptr ? kSharedAt : in->at), got.memory[static_cast<std::size_t>(at)], right.memory[static_cast<std::size_t>(at)]);
        }
        if (said.empty()) continue;
        std::string arguments;
        for (const std::uint32_t v : c.arguments) arguments += std::format("{}{:x}", arguments.empty() ? "" : ", ", v);
        return {std::format("call {}, {}({}): {}\n", i, f.name, arguments, said), {}};
    }
    return {};
}

}  // namespace

namespace {

struct Numbers {
    std::vector<std::uint32_t> all;
    std::vector<std::size_t> starts;   // of each call's among them
    std::string failed;                // why there are none
    bool is_compiled = false;
};

// What every call gives: EAX where the function has a result, EDX where it has 8 bytes, and one number for the memory both sides have.
Numbers numbers_of(const RandomFunctions& program, std::string_view switches, MadeBy maker, const std::filesystem::path& microsoft, std::uint8_t filler) {
    Numbers out;
    const Bytes object = compiled(program, switches, maker, fs::ScopedTempDir("cbrun").path(), microsoft, out.failed);
    if (!out.failed.empty()) return out;
    out.is_compiled = true;
    std::optional<Side> side;
    try {
        side.emplace(object, filler);
    } catch (const std::exception& e) {
        out.failed = e.what();
        return out;
    }
    for (std::size_t i = 0; i < program.calls.size(); ++i) {
        const RandomFunctions::Function& f = program.functions[static_cast<std::size_t>(program.calls[i].function)];
        const Side::After after = side->call(f, program.calls[i].arguments);
        if (!after.failed.empty()) {
            out.failed = std::format("call {}, {}: {}", i, f.name, after.failed);
            return out;
        }
        out.starts.push_back(out.all.size());
        if (f.result != 0) out.all.push_back(after.result);
        if (f.result == 8) out.all.push_back(after.upper);
        out.all.push_back(crypto::crc32(after.memory));
    }
    return out;
}

// (as with 16 bits: record in compiler_run.cpp)
std::string record(const std::string& text, const RandomFunctions& program, std::string_view switches, const std::filesystem::path& microsoft, RecordedResults& right) {
    const Numbers watcom = numbers_of(program, switches, MadeBy::OpenWatcom, {}, 0xA5);
    if (!watcom.failed.empty()) return "Open Watcom's: " + watcom.failed;
    Numbers theirs = numbers_of(program, switches, MadeBy::Microsoft, microsoft, 0xA5);
    // (it passes over #pragma aux: a function whose instructions stand in one is missing then)
    const bool is_taken = theirs.is_compiled ? !theirs.failed.starts_with(kAsksFor) : !is_refused_c(theirs.failed);
    if (is_taken && theirs.all != watcom.all) theirs = numbers_of(program, "/Od", MadeBy::Microsoft, microsoft, 0xA5);
    if (!is_taken) theirs = numbers_of(program, "/Od", MadeBy::OwnFront, {}, 0x5A);
    const std::string other = is_taken ? "Microsoft's" : "our own without optimization";
    if (!theirs.failed.empty()) return other + ": " + theirs.failed;
    if (theirs.all != watcom.all) return "Open Watcom's gives other numbers than " + other;
    right.add(text, is_taken ? RecordedResults::From::Both : RecordedResults::From::OpenWatcom, watcom.all);
    return {};
}

}  // namespace

Verdict difference_alone_32(const RandomFunctions& program, std::string_view switches, const std::filesystem::path& pc, const std::filesystem::path& keep, MadeBy ours) {
    Verdict said = beside(program, switches, ours, keep, {}, ours, "/Od");
    if (!said.differs.empty()) return {"beside /Od: " + said.differs, {}};
    if (pc.empty() || !said.not_judged.empty()) return said;
    said = beside(program, switches, MadeBy::Pc, keep, pc, ours, "/Od");
    if (!said.differs.empty()) return {"beside the PC's compiler: " + said.differs, {}};
    return said;
}

Verdict difference_recorded_32(const RandomFunctions& program, std::string_view switches, RecordedResults& right, MadeBy made_by) {
    std::vector<std::string> calls;
    for (const RandomFunctions::Call& c : program.calls) {
        std::string arguments;
        for (const std::uint32_t v : c.arguments) arguments += std::format("{}{:x}", arguments.empty() ? "" : ", ", v);
        calls.push_back(std::format("{}({})", program.functions[static_cast<std::size_t>(c.function)].name, arguments));
    }
    std::string text = program.source;
    for (const std::string& call : calls) text += "\n" + call;
    std::string why;
    if (const auto microsoft = recording_with(1); microsoft && !right.of(text)) why = record(text, program, switches, *microsoft, right);
    const auto recorded = right.of(text);
    if (!recorded) return {{}, "its results are not recorded" + (why.empty() ? why : ": " + why) + "\n"};
    const Numbers ours = numbers_of(program, switches, made_by, {}, 0x5A);
    if (!ours.failed.empty()) return {"our own: " + ours.failed + "\n", {}};
    if (ours.all.size() != recorded->size()) return {{}, "the record has another number of results\n"};
    for (std::size_t i = 0; i < calls.size(); ++i) {
        const std::size_t end = i + 1 < calls.size() ? ours.starts[i + 1] : ours.all.size();
        for (std::size_t at = ours.starts[i]; at < end; ++at)
            if (ours.all[at] != (*recorded)[at])
                return {at + 1 == end ? std::format("call {}, {}: it leaves other things in memory\n", i, calls[i]) : std::format("call {}, {}: it gives {:x}, not {:x}\n", i, calls[i], ours.all[at], (*recorded)[at]), {}};
    }
    return {};
}

RunResult32 run_program_32(const std::string& source, std::size_t results, std::string_view switches, MadeBy maker, const std::filesystem::path& folder, const std::filesystem::path& microsoft, bool all_to_one_generator) {
    RandomFunctions program;
    program.source = source;
    program.all_to_one_generator = all_to_one_generator;
    std::string why;
    const Bytes object = compiled(program, switches, maker, folder, microsoft, why);
    if (!why.empty()) return {{}, "not compiled: " + why};
    try {
        Side side(object, std::uint8_t{0x5A});
        RandomFunctions::Function start;
        start.name = "start";
        start.result = 0;
        const Side::After after = side.call(start, {});
        return {after.failed.empty() ? side.words("_results", results) : std::vector<std::uint32_t>{}, after.failed};
    } catch (const Error& e) {
        return {{}, e.what()};
    }
}

}  // namespace cb::build::compare
