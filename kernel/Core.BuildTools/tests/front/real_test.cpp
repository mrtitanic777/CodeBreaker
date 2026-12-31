// The floating numbers the compiler works with (build/front/real.hpp), and what constants of a source become: the bytes Visual C++ 1.52c and 2.0 write.
#include <bit>
#include <cmath>
#include <compare>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

#include "build/front/known_value.hpp"
#include "build/front/parser.hpp"
#include "build/front/preprocessor.hpp"
#include "build/front/real.hpp"
#include "build/front/tree_text.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

using enum Real::Digits;

std::string hex(const Real& v) {
    std::string out;
    const auto bytes = v.to_extended();
    for (std::size_t i = bytes.size(); i-- > 0;) out += std::format("{:02x}", bytes[i]);
    return out;
}
bool are_same(double a, double b) { return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b) || (std::isnan(a) && std::isnan(b)); }

struct RealSource {
    Unit unit;
    RealSource(const std::string& text, Machine machine, std::string_view switches = "") : unit(Target::of_switches(switches, machine)) {
        Preprocessor p(unit, [](const std::string&) { return std::nullopt; });
        Parser(unit, p.run(text, "a.c")).parse_unit();
    }
    std::optional<KnownValue> first(const char* name) {
        const auto* const v = as<VariableDeclaration>(unit.file_scope->find(unit.arena.name(name)));
        return v == nullptr || v->initializer == nullptr ? std::nullopt : known_value(unit, v->initializer->value);
    }
};
std::string ten_bytes(const std::string& value) {
    RealSource s("long double v = " + value + ";\n", Machine::Bits16);
    const auto v = s.first("v");
    return v && v->of == KnownValue::Of::Real && s.unit.diagnostics.errors() == 0 ? hex(v->real) : "none";
}
std::int64_t whole(const std::string& value, Machine machine) {
    const auto v = RealSource("int v = " + value + ";\n", machine).first("v");
    return v ? v->number : -1;
}

}  // namespace

CB_TEST("front_real.a_double_and_back", [] {
    const double some[] = {0.0, -0.0, 1.0, -2.5, 0.1, 1e308, -1e-308, 4.9406564584124654e-324, 2.2250738585072009e-308, std::numeric_limits<double>::max(), std::numeric_limits<double>::infinity()};
    for (const double v : some) CB_CHECK(are_same(Real(v).to_double(), v));
    for (const float v : {0.1F, 1.4e-45F, 1.17549421e-38F, std::numeric_limits<float>::max()}) CB_CHECK(Real(static_cast<double>(v)).to_float() == v);
    CB_CHECK(std::isinf(Real(1e39).to_float()));
    CB_CHECK(Real::read("1e-400").to_double() == 0.0);
    CB_CHECK(Real::read("1e5000").is_infinite());
});

// With a double's digits it is what the processor gives for doubles, wherever that is no number out of the ordinary.
CB_TEST("front_real.operations_are_those_of_the_processor", [] {
    std::uint64_t seed = 88172645463325252ull;
    const auto next = [&] {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        return seed;
    };
    for (int i = 0; i < 20000; ++i) {
        // (the exponents near each other, so that sums meet; now and then the same number)
        const auto number = [&] { return std::bit_cast<double>((next() & 0x800F'FFFF'FFFF'FFFFull) | (1023 - 30 + next() % 60) << 52); };
        const double a = number(), b = i % 50 == 0 ? a : i % 51 == 0 ? -a : number();
        const Real x(a), y(b);
        CB_CHECK(are_same(Real::sum(x, y, OfDouble).to_double(), a + b));
        CB_CHECK(are_same(Real::product(x, y, OfDouble).to_double(), a * b));
        CB_CHECK(are_same(Real::quotient(x, y, OfDouble).to_double(), a / b));
        CB_CHECK((x <=> y) == (a <=> b));
        CB_CHECK(x.to_whole() == static_cast<std::uint64_t>(static_cast<std::int64_t>(a)));
    }
});

CB_TEST("front_real.long_double_constants_in_16_bits", [] {
    CB_CHECK_EQ(ten_bytes("0.1L"), "3ffbcccccccccccccccd");
    CB_CHECK_EQ(ten_bytes("0.1"), "3ffbccccccccccccd000");
    CB_CHECK_EQ(ten_bytes("0.1f"), "3ffbcccccd0000000000");
    CB_CHECK_EQ(ten_bytes("1e400L"), "452fda763fc8cb9ff9e6");
    CB_CHECK_EQ(ten_bytes("1.18973149535723176502e4932L"), "7ffeffffffffffffffff");
    CB_CHECK_EQ(ten_bytes("1e-4940L"), "00000000000663278e62");
    CB_CHECK_EQ(ten_bytes("0.1L + 0.2L"), "3ffd999999999999999a");
    CB_CHECK_EQ(ten_bytes("0.1 + 0.2"), "3ffd9999999999999c00");
    CB_CHECK_EQ(ten_bytes("1 / 3.0L"), "3ffdaaaaaaaaaaaaaaab");
    CB_CHECK_EQ(ten_bytes("1.0 / 3.0"), "3ffdaaaaaaaaaaaaaaab");
    CB_CHECK_EQ(ten_bytes("0.1L - 0.1"), "bfc5ccc0000000000000");
    CB_CHECK_EQ(ten_bytes("1e4000L * 1e-4000L"), "3fff8000000000000000");
    CB_CHECK_EQ(ten_bytes("(float)0.1L"), "3ffbcccccccccccccccd");      // (a cast does not round a constant)
    CB_CHECK_EQ(ten_bytes("12345678901234567890.0L"), "403eab54a98ceb1f0ad2");
    CB_CHECK_EQ(ten_bytes("1e5000L"), "none");
    CB_CHECK_EQ(ten_bytes("1.0 / 0.0"), "none");
});

// Given away, a float constant is rounded; an operator, a cast and a static variable take all its digits.
CB_TEST("front_real.a_float_constant_that_becomes_a_double", [] {
    const auto body = [](const std::string& statement, Machine machine, std::string_view switches) {
        RealSource s("double x; void a(double); int v(int, ...); void t(void) { " + statement + " }\n", machine, switches);
        return text_of(as<FunctionDeclaration>(s.unit.file_scope->find(s.unit.arena.name("t")))->body);
    };
    const auto is_kept = [&](const std::string& statement, Machine machine = Machine::Bits16, std::string_view switches = "") { return body(statement, machine, switches).find("(as 'double' ") != std::string::npos; };
    for (const char* const one : {"x = 0.1f * 3;", "a(0.1f);", "v(1, 0.1f);", "x += 0.1f;", "{ double y = 0.1f; a(y); }"}) CB_CHECK(is_kept(one));
    for (const char* const one : {"x = (double)0.1f;", "x = 0.1f * 1.0;", "x = 0.1;"}) CB_CHECK(!is_kept(one));
    // += is an operator, too, but for the quick generator of 1.52c, which is behind the first of these
    CB_CHECK(is_kept("x += 0.1f * 3;"));
    CB_CHECK(!is_kept("x += 0.1f * 3;", Machine::Bits16, "/Ox"));
    for (const char* const switches : {"", "/Ox"}) CB_CHECK(!is_kept("x += 0.1f * 3;", Machine::Bits32, switches) && is_kept("x = 0.1f * 3;", Machine::Bits32, switches));
});

// Measured: 1.52c works with 64 digits and 2.0 with 53, and neither rounds to a float between.
CB_TEST("front_real.constants_are_worked_out_with_all_digits", [] {
    CB_CHECK_EQ(whole("(int)(0.7 * 10)", Machine::Bits16), 6);
    CB_CHECK_EQ(whole("(int)(0.7 * 10)", Machine::Bits32), 7);
    for (const Machine m : {Machine::Bits16, Machine::Bits32}) {
        CB_CHECK_EQ(whole("0.1f == 0.1", m), 0);
        CB_CHECK_EQ(whole("(float)0.1 == 0.1", m), 1);
        CB_CHECK_EQ(whole("0.1f * 3 == 0.3f", m), 0);
        CB_CHECK_EQ(whole("(int)(1e308 * 10 / 1e308)", m), 10);
        const auto v = RealSource("double v = 0.1f * 3;\n", m).first("v");
        CB_CHECK(v && std::bit_cast<std::uint64_t>(v->real.to_double()) == 0x3fd3333338000000);
    }
});
