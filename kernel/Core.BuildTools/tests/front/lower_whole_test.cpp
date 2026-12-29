// 32-bit code of every kind of C, from the source to the object file (build/front/lower_whole.hpp).
#include <string>
#include <vector>

#include "build/codegen32/codegen32.hpp"
#include "build/front/compile.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

struct Made {
    std::string said;
    std::vector<std::uint8_t> object;
    bool has(const std::string& text) const { return std::string(object.begin(), object.end()).find(text) != std::string::npos; }
};

Made made_of(const std::string& source, const std::vector<std::string>& switches) {
    Made made;
    Host host;
    host.read = [&](const std::string& path) { return path == "a.c" ? std::optional(source) : std::nullopt; };
    host.write = [&](const std::string&, const std::vector<std::uint8_t>& bytes) {
        made.object = bytes;
        return true;
    };
    host.generators_32 = {[](cb::build::codegen16::Function& f) { return cb::build::codegen32::generate(f); }, [](cb::build::codegen32::whole::Function& f) { return cb::build::codegen32::whole::generate(f); }};
    std::vector<std::string> arguments = switches;
    arguments.insert(arguments.end(), {"/c", "/Zl", "a.c"});
    made.said = compile(CommandLine::parse(arguments, Machine::Bits32, host.read), host).out;
    return made;
}

}  // namespace

CB_TEST("front_lower_whole.every_kind_of_c_is_taken", [] {
    for (const char* source : {
             "double f(double a, float b) { return a * b + 1.5; }",
             "__int64 f(__int64 a, unsigned __int64 b) { return a / 3 + (__int64)(b >> 5) - (a < 0); }",
             "struct s { int v[5]; } g; struct s f(struct s a, int n) { struct s b; b = n ? a : g; b.v[n]++; return b; } int h(void) { return f(g, 1).v[2]; }",
             "struct b { unsigned a : 3, b : 7; int c : 5; }; int f(struct b *p, int v) { struct b x = { 1, 2, v }; return (p->b = v) + p->c++ + x.c; }",
             "int f(float a) { switch ((__int64)a) { case 0x100000000i64: return 1; default: return 2; } }",
             "__declspec(thread) int t = 3; int f(void) { return t++; }",
             "void *_alloca(unsigned); double sqrt(double); int f(int n) { char *p = _alloca(n); int z[40] = { 1 }; p[0] = 0; return p[n - 1] + z[n] + (int)sqrt(n); }",
             "volatile int v; void f(void) { v; }",
             "int f(a, b) float a; char b; { return (int)(a + b); }",
         })
        for (const char* how : {"/O2", "/O1", "/Od"}) {
            const Made m = made_of(source, {how});
            CB_CHECK_EQ(m.said, std::string("a.c\n"));
            CB_CHECK(m.has("_f"));
        }
});

CB_TEST("front_lower_whole.try_has_its_table", [] {
    const Made m = made_of("extern int g(void); int f(int n) { __try { __try { if (n) return 1; g(); } __finally { n = g(); } } __except (g()) { n++; } return n; }", {"/O2"});
    CB_CHECK_EQ(m.said, std::string("a.c\n"));
    CB_CHECK(m.has("__except_handler3") && m.has("__local_unwind2") && m.has(".rdata"));
});

CB_TEST("front_lower_whole.what_is_not_taken_is_an_error", [] {
    CB_CHECK(made_of("int f(int n) { __try { n++; } __finally { return n; } }", {"/O2"}).said.find("error C1001") != std::string::npos);
});
