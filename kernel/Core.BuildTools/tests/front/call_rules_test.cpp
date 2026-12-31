// What `#pragma aux` says of how a function is called (build/front/call_rules.hpp).
#include <optional>
#include <string>
#include <vector>

#include "build/codegen16/codegen16.hpp"
#include "build/front/call_rules.hpp"
#include "build/front/compile.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

RegisterSet set_of(std::initializer_list<const char*> names) {
    RegisterSet s;
    for (const char* n : names) s.add(RegisterSet::named(n, true).value());
    return s;
}

struct Made {
    std::string said;
    std::string object;
    bool has(std::initializer_list<int> bytes) const {
        std::string b;
        for (const int v : bytes) b += static_cast<char>(v);
        return object.find(b) != std::string::npos;
    }
    bool has(const std::string& text) const { return object.find(text) != std::string::npos; }
};
Made made_of(const std::string& source) {
    Made made;
    Host host;
    host.read = [&](const std::string& path) { return path == "a.c" ? std::optional(source) : std::nullopt; };
    host.write = [&](const std::string&, const std::vector<std::uint8_t>& bytes) {
        made.object.assign(bytes.begin(), bytes.end());
        return true;
    };
    host.generators_16.optimizing = [](cb::build::codegen16::Function& f) { return cb::build::codegen16::generate(f); };
    made.said = compile(CommandLine::parse({"/c", "/Zl", "/AS", "/G2s", "/Oxs", "a.c"}, Machine::Bits16, host.read), host).out;
    return made;
}

}  // namespace

CB_TEST("front_call_rules.a_value_finds_its_registers", [] {
    using R = RegisterSet;
    const auto alone = [](RegisterSet set, int size, bool is_pointer = false) {
        RegisterSet used;
        return place_in_registers(set, size, is_pointer, used);
    };
    const auto long_one = alone(set_of({"dx", "ax"}), 4);
    CB_CHECK(long_one && long_one->words == (std::vector<int>{R::kAX, R::kDX}));
    const auto byte = alone(set_of({"al"}), 1);
    CB_CHECK(byte && byte->words == std::vector<int>{R::kAX} && !byte->upper_half);
    CB_CHECK(!alone(set_of({"ax"}), 4));
    CB_CHECK(!alone(set_of({"es", "bx"}), 4));
    const auto pointer = alone(set_of({"es", "bx"}), 4, true);
    CB_CHECK(pointer && pointer->words == (std::vector<int>{R::kBX, R::kES}));
    // One set, given out until nothing is left.
    const RegisterSet four = set_of({"ax", "bx", "cx", "dx"});
    RegisterSet used;
    CB_CHECK(place_in_registers(four, 2, false, used)->words == std::vector<int>{R::kAX});
    CB_CHECK(place_in_registers(four, 4, false, used)->words == (std::vector<int>{R::kBX, R::kCX}));
    CB_CHECK(!place_in_registers(four, 8, false, used));
    CB_CHECK(place_in_registers(four, 1, false, used)->words == std::vector<int>{R::kDX});
    CB_CHECK(place_in_registers(four, 1, false, used)->upper_half);
    CB_CHECK(!place_in_registers(four, 1, false, used));
    CB_CHECK(alone(four, 8)->words == (std::vector<int>{R::kDX, R::kCX, R::kBX, R::kAX}));
    CB_CHECK(!RegisterSet::named("nothing", true));
});

// With 32 bits AX is a half of EAX, and AL and AH are its bytes.
CB_TEST("front_call_rules.a_register_of_32_bits_has_parts", [] {
    using R = RegisterSet;
    const auto named = [](const char* n) { return R::named(n, false); };
    CB_CHECK(named("eax") == R::all_32(R::kAX) && named("__edi") == R::all_32(R::kDI));
    CB_CHECK(named("ax") == R::whole(R::kAX) && named("al") == R::lower_byte(R::kAX) && named("dh") == R::upper_byte(R::kDX));
    CB_CHECK(named("eax")->has(*named("ax")) && named("ax")->has(*named("ah")) && !named("ax")->has(*named("eax")) && !named("si")->has(*named("esi")));
    CB_CHECK(!named("es") && !named("eal") && !named("rax") && !R::named("eax", true));
});

CB_TEST("front_call_rules.code_is_done_in_the_place_of_a_call", [] {
    const Made bytes = made_of("unsigned char in(unsigned); \n#pragma aux in = 0xEC parm [dx] value [al];\nunsigned char f(unsigned p) { return in(p); }\n");
    CB_CHECK_EQ(bytes.said, std::string("a.c\n"));
    CB_CHECK(bytes.has({0xEC}) && !bytes.has("_in"));
    const Made lines = made_of("unsigned g(unsigned);\n#pragma aux g = \"not ax\" \"neg ax\" parm [ax] value [ax] modify exact [ax];\nunsigned f(unsigned p) { return g(p); }\n");
    CB_CHECK_EQ(lines.said, std::string("a.c\n"));
    CB_CHECK(lines.has({0xF7, 0xD0, 0xF7, 0xD8}));
    // (a sum without operands takes one off the stack, as with Open Watcom in 16 and in 32 bits; in _asm it is 1.52c's, which does not)
    const Made sums = made_of("void s(void);\n#pragma aux s = \"fadd\" \"FDIVR\";\nvoid f(void) { s(); }\n");
    CB_CHECK_EQ(sums.said, std::string("a.c\n"));
    CB_CHECK(sums.has({0xDE, 0xC1}) && sums.has({0xDE, 0xF1}));
});

CB_TEST("front_call_rules.a_name_has_its_pattern", [] {
    const Made m = made_of("int _pascal f(int);\n#pragma aux f \"x_*\" parm [ax] value [ax];\nint g(int a) { return f(a); }\n");
    CB_CHECK_EQ(m.said, std::string("a.c\n"));
    CB_CHECK(m.has("x_f"));
});

// (in a file without another function: nothing is left to be written)
CB_TEST("front_call_rules.what_is_not_understood_is_refused", [] {
    for (const char* rule : {"f nonsense [ax]", "f parm [nothing]", "f = \"no_such_instruction ax\"", "f parm [ax", "f value [al]"}) {
        const Made m = made_of("int f(int);\n#pragma aux " + std::string(rule) + ";\nint g(int a) { return f(a); }\n");
        CB_CHECK(m.said.find("error") != std::string::npos);
        CB_CHECK(m.object.empty());
    }
});
