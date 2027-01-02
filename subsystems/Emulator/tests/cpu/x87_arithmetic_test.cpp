// The arithmetic of the x87 (emulate/cpu/x87_arithmetic.hpp) against what a processor gave (an AMD Ryzen; recorded by a program that ran both on millions of numbers), and the
// status word of CodeBreaker's own 32-bit machine after the instructions.
#include <charconv>
#include <cstring>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "core/testing.hpp"
#include "emulate/cpu/own_x86.hpp"
#include "emulate/cpu/x87_arithmetic.hpp"

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <unicorn/x86.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

using namespace cb;
namespace fp = cb::emulate::x87_arithmetic;

namespace {

struct Row {
    const char* operation;
    std::uint16_t control;
    const char *a, *b, *result;
    std::uint16_t status;
};
const Row kRows[] = {
    {"add", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "00000000000000000000", 0x0000},
    {"sub", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "c036ac4dfb0000000000", 0x0000},
    {"mul", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "c06be7f1c211e8320000", 0x0000},
    {"div", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "bfff8000000000000000", 0x0000},
    {"sqrt", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "ffffc000000000000000", 0x0001},
    {"rndint", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "c035ac4dfb0000000000", 0x0000},
    {"fst32", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "daac4dfb", 0x0000},
    {"fst64", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "c35589bf60000000", 0x0000},
    {"fist16", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "8000", 0x0001},
    {"fist32", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "80000000", 0x0001},
    {"fist64", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "ffa9d90280000000", 0x0000},
    {"fbstp", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "80024249718213181440", 0x0000},
    {"fxtract", 0xA7F, "c035ac4dfb0000000000", "4035ac4dfb0000000000", "bfffac4dfb0000000000", 0x0000},
    {"add", 0x77F, "bff10000000000000000", "ffffa539670000000200", "ffffc000000000000000", 0x0001},
    {"sub", 0x77F, "bff10000000000000000", "ffffa539670000000200", "ffffc000000000000000", 0x0001},
    {"mul", 0x77F, "bff10000000000000000", "ffffa539670000000200", "ffffc000000000000000", 0x0001},
    {"div", 0x77F, "bff10000000000000000", "ffffa539670000000200", "ffffc000000000000000", 0x0001},
    {"sqrt", 0x77F, "bff10000000000000000", "ffffa539670000000200", "ffffc000000000000000", 0x0001},
    {"rndint", 0x77F, "bff10000000000000000", "ffffa539670000000200", "ffffc000000000000000", 0x0001},
    {"fst32", 0x77F, "bff10000000000000000", "ffffa539670000000200", "ffc00000", 0x0001},
    {"fst64", 0x77F, "bff10000000000000000", "ffffa539670000000200", "fff8000000000000", 0x0001},
    {"fist16", 0x77F, "bff10000000000000000", "ffffa539670000000200", "8000", 0x0001},
    {"fist32", 0x77F, "bff10000000000000000", "ffffa539670000000200", "80000000", 0x0001},
    {"fist64", 0x77F, "bff10000000000000000", "ffffa539670000000200", "8000000000000000", 0x0001},
    {"fbstp", 0x77F, "bff10000000000000000", "ffffa539670000000200", "ffffc000000000000000", 0x0001},
    {"fxtract", 0x77F, "bff10000000000000000", "ffffa539670000000200", "ffffc000000000000000", 0x0001},
    {"sub", 0xC7F, "3bfb953f7852d75d215a", "bbfb953f7852d75d215b", "3bfc953f780000000000", 0x0020},
    {"mul", 0xC7F, "3bfb953f7852d75d215a", "bbfb953f7852d75d215b", "b7f7ae05e30000000000", 0x0020},
    {"div", 0xC7F, "3bfb953f7852d75d215a", "bbfb953f7852d75d215b", "bffeffffff0000000000", 0x0020},
    {"sqrt", 0xC7F, "3bfb953f7852d75d215a", "bbfb953f7852d75d215b", "3dfd8a375c0000000000", 0x0020},
    {"rndint", 0xC7F, "3bfb953f7852d75d215a", "bbfb953f7852d75d215b", "00000000000000000000", 0x0020},
    {"fst32", 0xC7F, "3bfb953f7852d75d215a", "bbfb953f7852d75d215b", "00000000", 0x0030},
    {"fst64", 0xC7F, "3bfb953f7852d75d215a", "bbfb953f7852d75d215b", "00004a9fbc296bae", 0x0030},
    {"fist16", 0xC7F, "3bfb953f7852d75d215a", "bbfb953f7852d75d215b", "0000", 0x0020},
    {"fist32", 0xC7F, "3bfb953f7852d75d215a", "bbfb953f7852d75d215b", "00000000", 0x0020},
    {"fist64", 0xC7F, "3bfb953f7852d75d215a", "bbfb953f7852d75d215b", "0000000000000000", 0x0020},
    {"fbstp", 0xC7F, "3bfb953f7852d75d215a", "bbfb953f7852d75d215b", "00000000000000000000", 0x0020},
    {"add", 0x67F, "3f89aeba410000000800", "4028d88fac8000000000", "4028d88fac8000000000", 0x0020},
    {"sub", 0x67F, "3f89aeba410000000800", "4028d88fac8000000000", "c028d88fac8000000000", 0x0220},
    {"fst32", 0x67F, "3f89aeba410000000800", "4028d88fac8000000000", "04aeba41", 0x0020},
    {"mul", 0x27F, "bffad22686f054cd53fe", "3ffad22686f054cd53fd", "bff6ac833b2ea19a8800", 0x0220},
    {"fst32", 0x27F, "bffad22686f054cd53fe", "3ffad22686f054cd53fd", "bd522687", 0x0220},
    {"fst64", 0x27F, "bffad22686f054cd53fe", "3ffad22686f054cd53fd", "bfaa44d0de0a99aa", 0x0020},
    {"add", 0xC7F, "402c0000000000000000", "402c0000000000000003", "ffffc000000000000000", 0x0001},
    {"sub", 0xC7F, "402c0000000000000000", "402c0000000000000003", "ffffc000000000000000", 0x0001},
    {"mul", 0xC7F, "402c0000000000000000", "402c0000000000000003", "ffffc000000000000000", 0x0001},
    {"div", 0xC7F, "402c0000000000000000", "402c0000000000000003", "ffffc000000000000000", 0x0001},
    {"rndint", 0xC7F, "402c0000000000000000", "402c0000000000000003", "ffffc000000000000000", 0x0001},
    {"fst32", 0xC7F, "402c0000000000000000", "402c0000000000000003", "ffc00000", 0x0001},
    {"fst64", 0xC7F, "402c0000000000000000", "402c0000000000000003", "fff8000000000000", 0x0001},
    {"fist64", 0xC7F, "402c0000000000000000", "402c0000000000000003", "8000000000000000", 0x0001},
    {"fbstp", 0xC7F, "402c0000000000000000", "402c0000000000000003", "ffffc000000000000000", 0x0001},
    {"fxtract", 0xC7F, "402c0000000000000000", "402c0000000000000003", "ffffc000000000000000", 0x0001},
    {"mul", 0xE7F, "3f6c8000000000000001", "004184c992757db7a52f", "00000000000000000000", 0x0030},
    {"div", 0x27F, "80368000000000000000", "bc068979f15fcca54804", "042eee5a8ee045c97800", 0x0220},
    {"fst32", 0x37F, "418e87d1680004000000", "418f87d1680004000003", "7f800000", 0x0228},
    {"add", 0xA7F, "4025fe89ffd996bf7c90", "80229b6a313ea57a618a", "4025fe89ffd996bf8000", 0x0220},
    {"div", 0xA7F, "4025fe89ffd996bf7c90", "80229b6a313ea57a618a", "fffefffffffffffff800", 0x0028},
    {"sqrt", 0xA7F, "4025fe89ffd996bf7c90", "80229b6a313ea57a618a", "4012b4808819e45af000", 0x0220},
    {"rndint", 0xA7F, "4025fe89ffd996bf7c90", "80229b6a313ea57a618a", "4025fe89ffd998000000", 0x0220},
    {"fst64", 0xA7F, "4025fe89ffd996bf7c90", "80229b6a313ea57a618a", "425fd13ffb32d7f0", 0x0220},
    {"fist64", 0xA7F, "4025fe89ffd996bf7c90", "80229b6a313ea57a618a", "0000007f44ffeccc", 0x0220},
    {"fbstp", 0xA7F, "4025fe89ffd996bf7c90", "80229b6a313ea57a618a", "00000000546618469580", 0x0220},
    {"add", 0xE7F, "80000000000000000000", "80000000000000000003", "80000000000000000000", 0x0032},
    {"sub", 0xE7F, "80000000000000000000", "80000000000000000003", "00000000000000000000", 0x0032},
    {"mul", 0xE7F, "80000000000000000000", "80000000000000000003", "00000000000000000000", 0x0002},
    {"div", 0xE7F, "80000000000000000000", "80000000000000000003", "00000000000000000000", 0x0002},
    {"sqrt", 0xE7F, "80000000000000000000", "80000000000000000003", "80000000000000000000", 0x0000},
    {"fist16", 0xE7F, "80000000000000000000", "80000000000000000003", "0000", 0x0000},
    {"fist32", 0xE7F, "80000000000000000000", "80000000000000000003", "00000000", 0x0000},
    {"fxtract", 0xE7F, "80000000000000000000", "80000000000000000003", "80000000000000000000", 0x0004},
    {"rndint", 0x37F, "8000a59e1fb7d5dca378", "7fffbdb5c73da0000000", "80000000000000000000", 0x0022},
    {"fst32", 0x37F, "8000a59e1fb7d5dca378", "7fffbdb5c73da0000000", "80000000", 0x0030},
    {"fst64", 0x37F, "8000a59e1fb7d5dca378", "7fffbdb5c73da0000000", "8000000000000000", 0x0030},
    {"fist16", 0x37F, "8000a59e1fb7d5dca378", "7fffbdb5c73da0000000", "0000", 0x0020},
    {"fist32", 0x37F, "8000a59e1fb7d5dca378", "7fffbdb5c73da0000000", "00000000", 0x0020},
    {"fist64", 0x37F, "8000a59e1fb7d5dca378", "7fffbdb5c73da0000000", "0000000000000000", 0x0020},
    {"fbstp", 0x37F, "8000a59e1fb7d5dca378", "7fffbdb5c73da0000000", "80000000000000000000", 0x0020},
    {"fxtract", 0x37F, "8000a59e1fb7d5dca378", "7fffbdb5c73da0000000", "bfffa59e1fb7d5dca378", 0x0002},
    {"fst64", 0x27F, "6e87f3d8c50000000010", "3bebcc43ede604ffe03b", "7ff0000000000000", 0x0228},
    {"fst32", 0x87F, "001e8269848f43dfb48f", "801e8269848f43dfb48f", "00000001", 0x0230},
    {"fst64", 0x87F, "001e8269848f43dfb48f", "801e8269848f43dfb48f", "0000000000000001", 0x0230},
    {"fist16", 0x87F, "001e8269848f43dfb48f", "801e8269848f43dfb48f", "0001", 0x0220},
    {"fist32", 0x87F, "001e8269848f43dfb48f", "801e8269848f43dfb48f", "00000001", 0x0220},
    {"add", 0x27F, "0000c524f2c0677196d6", "b866dbde220cb5506b25", "b866dbde220cb5506800", 0x0022},
    {"sub", 0x27F, "0000c524f2c0677196d6", "b866dbde220cb5506b25", "3866dbde220cb5506800", 0x0022},
    {"mul", 0x27F, "0000c524f2c0677196d6", "b866dbde220cb5506b25", "80000000000000000000", 0x0032},
    {"div", 0x27F, "0000c524f2c0677196d6", "b866dbde220cb5506b25", "8799e58ad6e0b5237000", 0x0022},
    {"sqrt", 0x27F, "0000c524f2c0677196d6", "b866dbde220cb5506b25", "20009eda87284a533000", 0x0022},
    {"rndint", 0x27F, "0000c524f2c0677196d6", "b866dbde220cb5506b25", "00000000000000000000", 0x0022},
    {"fxtract", 0x27F, "0000c524f2c0677196d6", "b866dbde220cb5506b25", "3fffc524f2c0677196d6", 0x0002},
    {"add", 0x7F, "ffffffffffffffffffff", "fffffffffffffffffffc", "ffffffffffffffffffff", 0x0000},
    {"sub", 0x7F, "ffffffffffffffffffff", "fffffffffffffffffffc", "ffffffffffffffffffff", 0x0000},
    {"mul", 0x7F, "ffffffffffffffffffff", "fffffffffffffffffffc", "ffffffffffffffffffff", 0x0000},
    {"div", 0x7F, "ffffffffffffffffffff", "fffffffffffffffffffc", "ffffffffffffffffffff", 0x0000},
    {"sqrt", 0x7F, "ffffffffffffffffffff", "fffffffffffffffffffc", "ffffffffffffffffffff", 0x0000},
    {"rndint", 0x7F, "ffffffffffffffffffff", "fffffffffffffffffffc", "ffffffffffffffffffff", 0x0000},
    {"fist16", 0x7F, "ffffffffffffffffffff", "fffffffffffffffffffc", "8000", 0x0001},
    {"fist32", 0x7F, "ffffffffffffffffffff", "fffffffffffffffffffc", "80000000", 0x0001},
    {"fist64", 0x7F, "ffffffffffffffffffff", "fffffffffffffffffffc", "8000000000000000", 0x0001},
    {"fbstp", 0x7F, "ffffffffffffffffffff", "fffffffffffffffffffc", "ffffc000000000000000", 0x0001},
    {"fxtract", 0x7F, "ffffffffffffffffffff", "fffffffffffffffffffc", "ffffffffffffffffffff", 0x0000},
    {"add", 0xF7F, "ffbcc340612429000000", "bfbbb55f423a80000000", "ffbcc340612429000000", 0x0020},
    {"sub", 0xF7F, "ffbcc340612429000000", "bfbbb55f423a80000000", "ffbcc340612428ffffff", 0x0020},
    {"sqrt", 0xF7F, "ffbcc340612429000000", "bfbbb55f423a80000000", "ffffc000000000000000", 0x0001},
    {"rndint", 0xF7F, "ffbcc340612429000000", "bfbbb55f423a80000000", "ffbcc340612429000000", 0x0000},
    {"fist16", 0xF7F, "ffbcc340612429000000", "bfbbb55f423a80000000", "8000", 0x0001},
    {"fist32", 0xF7F, "ffbcc340612429000000", "bfbbb55f423a80000000", "80000000", 0x0001},
    {"fist64", 0xF7F, "ffbcc340612429000000", "bfbbb55f423a80000000", "8000000000000000", 0x0001},
    {"fbstp", 0xF7F, "ffbcc340612429000000", "bfbbb55f423a80000000", "ffffc000000000000000", 0x0001},
    {"fxtract", 0xF7F, "ffbcc340612429000000", "bfbbb55f423a80000000", "bfffc340612429000000", 0x0000},
    {"sqrt", 0x87F, "ffffd63abf0000008000", "bbd591d9c1a4933bee95", "ffffd63abf0000008000", 0x0000},
    {"fxtract", 0xB7F, "df08b6a894aab8aa1925", "7fffe53eabe42e2d67eb", "bfffb6a894aab8aa1925", 0x0000},
    {"fist16", 0xA7F, "3f6bcfe1cd0000100000", "7fff8000000000400000", "0001", 0x0220},
    {"fist32", 0xA7F, "3f6bcfe1cd0000100000", "7fff8000000000400000", "00000001", 0x0220},
    {"fist64", 0xA7F, "3f6bcfe1cd0000100000", "7fff8000000000400000", "0000000000000001", 0x0220},
    {"fbstp", 0xA7F, "3f6bcfe1cd0000100000", "7fff8000000000400000", "00000000000000000001", 0x0220},
};

fp::Extended number(std::string_view text) {
    fp::Extended x{};
    for (std::size_t i = 0; i < x.size(); ++i) std::from_chars(text.data() + 18 - 2 * i, text.data() + 20 - 2 * i, x[i], 16);
    return x;
}
std::string text_of(const fp::Extended& x) {
    std::string s;
    for (std::size_t i = x.size(); i-- > 0;) s += std::format("{:02x}", x[i]);
    return s;
}
std::string told(const fp::Result& r) { return std::format("{} {:04x}", text_of(r.value), r.status); }
std::string told(const fp::Stored& s, int digits) { return std::format("{:0{}x} {:04x}", s.bits, digits, s.status); }

std::string computed(const Row& row) {
    const std::string_view op = row.operation;
    const fp::Extended a = number(row.a), b = number(row.b);
    if (op == "add") return told(fp::add(a, b, row.control));
    if (op == "sub") return told(fp::subtract(a, b, row.control));
    if (op == "mul") return told(fp::multiply(a, b, row.control));
    if (op == "div") return told(fp::divide(a, b, row.control));
    if (op == "sqrt") return told(fp::square_root(a, row.control));
    if (op == "rndint") return told(fp::round_to_whole(a, row.control));
    if (op == "fbstp") return told(fp::to_decimal(a, row.control));
    if (op == "fst32") return told(fp::to_single(a, row.control), 8);
    if (op == "fst64") return told(fp::to_double(a, row.control), 16);
    if (op == "fist16") return told(fp::to_whole(a, 2, row.control), 4);
    if (op == "fist32") return told(fp::to_whole(a, 4, row.control), 8);
    if (op == "fist64") return told(fp::to_whole(a, 8, row.control), 16);
    const fp::Parts parts = fp::parts_of(a);
    return told(fp::Result{parts.significand, parts.status});
}

// Runs the instructions with these bytes at 2000h, and gives the machine's status word and the 16 bytes at 2010h.
struct Ran {
    std::uint16_t status = 0;
    std::uint64_t first = 0, second = 0;
};
Ran run(const std::vector<std::uint8_t>& code, const void* in, std::size_t size) {
    const auto& uc = emulate::own_x86::table();
    uc_engine* engine = nullptr;
    CB_CHECK(uc.uc_open(UC_ARCH_X86, UC_MODE_32, &engine) == UC_ERR_OK);
    CB_CHECK(uc.uc_mem_map(engine, 0x1000, 0x2000, UC_PROT_ALL) == UC_ERR_OK);
    uc.uc_mem_write(engine, 0x1000, code.data(), code.size());
    uc.uc_mem_write(engine, 0x2000, in, size);
    CB_CHECK_EQ(static_cast<int>(uc.uc_emu_start(engine, 0x1000, 0x1000 + code.size(), 0, 0)), static_cast<int>(UC_ERR_OK));
    Ran r;
    uc.uc_reg_read(engine, UC_X86_REG_FPSW, &r.status);
    uc.uc_mem_read(engine, 0x2010, &r.first, 8);
    uc.uc_mem_read(engine, 0x2018, &r.second, 8);
    uc.uc_close(engine);
    return r;
}

constexpr int kTopOf = 0x3800;

}  // namespace

CB_TEST("emulate.x87_arithmetic.the_results_and_exceptions_of_a_processor", [] {
    for (const Row& row : kRows) {
        const std::string got = computed(row), wanted = std::format("{} {:04x}", row.result, row.status);
        testing::count_check();
        if (got != wanted) testing::record_failure(__FILE__, __LINE__, std::format("{} control {:04x} of {} and {}: {} and not {}", row.operation, row.control, row.a, row.b, got, wanted));
    }
});

CB_TEST("emulate.x87_arithmetic.comparisons_and_numbers_of_memory", [] {
    const fp::Extended one = fp::of_whole(1), two = fp::of_whole(2), minus = fp::of_whole(-2);
    CB_CHECK_EQ(int{fp::compare(one, two, false)}, int{fp::kC0});
    CB_CHECK_EQ(int{fp::compare(two, one, false)}, 0);
    CB_CHECK_EQ(int{fp::compare(minus, one, false)}, int{fp::kC0});
    CB_CHECK_EQ(int{fp::compare(two, two, false)}, int{fp::kC3});
    CB_CHECK_EQ(int{fp::compare(fp::kNoNumber, two, false)}, fp::kC0 | fp::kC2 | fp::kC3 | fp::kInvalid);
    CB_CHECK_EQ(int{fp::compare(fp::kNoNumber, two, true)}, fp::kC0 | fp::kC2 | fp::kC3);
    CB_CHECK_EQ(int{fp::examine(minus)}, fp::kC2 | fp::kC1);
    CB_CHECK_EQ(int{fp::examine(fp::kNoNumber)}, fp::kC0 | fp::kC1);
    CB_CHECK(fp::operand_of_double(0x4000000000000000).value == two && fp::operand_of_single(0xC0000000).value == minus);
    CB_CHECK_EQ(int{fp::operand_of_single(1).status}, int{fp::kDenormal});
    CB_CHECK_EQ(told(fp::loaded(fp::operand_of_single(0x7F800001))), std::string("7fffc000010000000000 0001"));   // (one that signals)
    CB_CHECK_EQ(text_of(fp::constant(fp::Constant::Pi, 0x37F)), std::string("4000c90fdaa22168c235"));
    CB_CHECK_EQ(text_of(fp::constant(fp::Constant::Pi, 0xF7F)), std::string("4000c90fdaa22168c234"));
});

CB_TEST("emulate.x87_arithmetic.the_own_machine_tells_what_went_wrong", [] {
    const std::vector<std::uint8_t> load{0xDB, 0xE3, 0xDD, 0x05, 0x00, 0x20, 0x00, 0x00};   // fninit / fld qword
    const auto loaded_then = [&](const std::vector<std::uint8_t>& rest) {
        std::vector<std::uint8_t> code = load;
        code.insert(code.end(), rest.begin(), rest.end());
        return code;
    };
    const double large = 3e9, tenth = 0.1;
    const Ran whole = run(loaded_then({0xDB, 0x1D, 0x10, 0x20, 0x00, 0x00}), &large, sizeof large);   // fistp dword: too large
    CB_CHECK_EQ(whole.first & 0xFFFFFFFF, std::uint64_t{0x80000000});
    CB_CHECK_EQ(int{whole.status}, int{fp::kInvalid});
    const Ran empty = run({0xDB, 0xE3, 0xDF, 0x3D, 0x10, 0x20, 0x00, 0x00}, &large, sizeof large);   // fistp qword of nothing
    CB_CHECK_EQ(empty.first, std::uint64_t{0x8000000000000000});
    CB_CHECK_EQ(empty.status & ~kTopOf, fp::kInvalid | fp::kStackFault);
    const Ran single = run(loaded_then({0xD9, 0x1D, 0x10, 0x20, 0x00, 0x00}), &tenth, sizeof tenth);   // fstp dword: rounded up
    CB_CHECK_EQ(single.first & 0xFFFFFFFF, std::uint64_t{0x3DCCCCCD});
    CB_CHECK_EQ(int{single.status}, fp::kInexact | fp::kC1);
    const std::uint64_t smallest = 1;
    CB_CHECK_EQ(run(load, &smallest, sizeof smallest).status & ~kTopOf, int{fp::kDenormal});
    // A whole number of 64 bits comes and goes as it was; `double` has room for 53 of them.
    const std::uint64_t many = 0x7FFFFFFFFFFFFFFD;
    const Ran copied = run({0xDB, 0xE3, 0xDF, 0x2D, 0x00, 0x20, 0x00, 0x00, 0xDF, 0x3D, 0x10, 0x20, 0x00, 0x00}, &many, sizeof many);
    CB_CHECK(copied.first == many && copied.status == 0);
    // Nine numbers do not fit: the ninth is none.
    std::vector<std::uint8_t> nine{0xDB, 0xE3};
    for (int i = 0; i < 9; ++i) nine.insert(nine.end(), {0xD9, 0xE8});
    nine.insert(nine.end(), {0xDD, 0x15, 0x10, 0x20, 0x00, 0x00});   // fst qword
    const Ran full = run(nine, &large, sizeof large);
    CB_CHECK_EQ(full.first, std::uint64_t{0xFFF8000000000000});
    CB_CHECK_EQ(full.status & 0x7F, fp::kInvalid | fp::kStackFault);
    // FNSTENV: which registers are empty, one holding a zero.
    const Ran state = run({0xDB, 0xE3, 0xD9, 0xEE, 0xD9, 0x35, 0x10, 0x20, 0x00, 0x00}, &large, sizeof large);
    CB_CHECK_EQ(state.second & 0xFFFF, std::uint64_t{0x7FFF});
});
