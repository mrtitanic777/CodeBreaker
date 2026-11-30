// engine/ucrt_pow_test.cpp -- the Universal CRT's x87 `pow` that msvc2017_mixed.exe carries (its libucrt is of an SDK older than the two the signatures learned), named by running it.
//
// sub_01057D of msvc2017_mixed.exe is code of the C library, not of the program: it is told to be `pow` by what it computes, not by a name the file holds. The function takes the
// exponent's high word in EAX, both doubles on the stack (cdecl: x then y), and leaves the result in ST0. This runs it on Unicorn (the 32-bit program's sections mapped as the
// loader maps them, the x87 control word as the C runtime sets it) on many inputs and compares the result with the C library's `pow` of the machine, to the bit for the
// results both give exactly and within 2 units in the last place otherwise; the classes the function treats apart (zeros, infinities, NaNs, negative bases with
// integer exponents) are in the inputs.
#include <cmath>
#include <filesystem>
#include <format>
#include <iostream>
#include <cstring>
#include <random>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/unicorn_api.hpp"
#include "formats/pe.hpp"

#pragma warning(push, 0)
#include <unicorn/x86.h>
#pragma warning(pop)

using namespace cb;

namespace {

constexpr std::uint64_t kFunction = 0x41057D;   // msvc2017_mixed.exe: image base 0x400000, RVA 0x1057D
constexpr std::uint64_t kReturn = 0x7F000000;
constexpr std::uint64_t kStackTop = 0x7E010000;

struct PowMachine {
    uc_engine* engine = nullptr;
    explicit PowMachine(const formats::pe::Image& image) {
        const auto& uc = emu::unicorn::api();
        emu::unicorn::check(uc.uc_open(UC_ARCH_X86, UC_MODE_32, &engine), "uc_open");
        const std::uint64_t base = image.optional_header().image_base;
        std::uint64_t top = 0;
        for (const formats::pe::Section& s : image.sections()) top = std::max<std::uint64_t>(top, s.virtual_address + std::max(s.virtual_size, s.raw_size));
        const std::uint64_t size = (top + 0xFFF) & ~0xFFFull;
        emu::unicorn::check(uc.uc_mem_map(engine, base, size, UC_PROT_ALL), "uc_mem_map image");
        for (const formats::pe::Section& s : image.sections()) {
            const ByteView data = image.section_data(s);
            if (!data.empty()) emu::unicorn::check(uc.uc_mem_write(engine, base + s.virtual_address, data.data(), data.size()), "uc_mem_write section");
        }
        emu::unicorn::check(uc.uc_mem_map(engine, kStackTop - 0x10000, 0x10000, UC_PROT_ALL), "uc_mem_map stack");
        emu::unicorn::check(uc.uc_mem_map(engine, kReturn, 0x1000, UC_PROT_ALL), "uc_mem_map return");
    }
    ~PowMachine() { emu::unicorn::api().uc_close(engine); }
    // pow(x, y) as the function computes it: EAX = the high word of y, [esp] = the return address, [esp+4] x, [esp+12] y; the result is ST0.
    bool run(double x, double y, double& result) {
        const auto& uc = emu::unicorn::api();
        std::uint32_t frame[5];
        frame[0] = static_cast<std::uint32_t>(kReturn + 0x200);   // (the landing that stores ST0)
        std::memcpy(&frame[1], &x, 8);
        std::memcpy(&frame[3], &y, 8);
        std::uint32_t esp = static_cast<std::uint32_t>(kStackTop - 0x1000);
        uc.uc_mem_write(engine, esp, frame, sizeof frame);
        uc.uc_reg_write(engine, UC_X86_REG_ESP, &esp);
        // the way _CIpow calls it: x then y loaded on the x87 stack (y in ST0, x in ST1), EAX the high word of y, the doubles on the stack as well
        const std::uint64_t stub = kReturn + 0x100;
        std::uint8_t code[16] = {0xDD, 0x44, 0x24, 0x04,   // fld qword ptr [esp+4]     (x)
                                 0xDD, 0x44, 0x24, 0x0C,   // fld qword ptr [esp+0xC]   (y: ST0)
                                 0x8B, 0x44, 0x24, 0x10,   // mov eax, [esp+0x10]       (the high word of y)
                                 0xE9, 0, 0, 0};           // jmp function
        const std::int32_t rel = static_cast<std::int32_t>(kFunction - (stub + 17));
        std::uint8_t tail[4];
        std::memcpy(tail, &rel, 4);
        std::uint8_t full[17];
        std::memcpy(full, code, 13);
        std::memcpy(full + 13, tail, 4);
        uc.uc_mem_write(engine, stub, full, sizeof full);
        std::uint16_t control = 0x27f;   // 53-bit precision, round to nearest, every exception masked: how the C runtime starts a program
        uc.uc_reg_write(engine, UC_X86_REG_FPCW, &control);
        std::uint16_t status = 0, tag = 0xFFFF;   // the x87 stack empty
        uc.uc_reg_write(engine, UC_X86_REG_FPSW, &status);
        uc.uc_reg_write(engine, UC_X86_REG_FPTAG, &tag);
        const std::uint8_t landing[4] = {0xDD, 0x5C, 0x24, 0x3C};   // fstp qword ptr [esp+0x3C]: the result, to the stack's memory
        uc.uc_mem_write(engine, kReturn + 0x200, landing, sizeof landing);
        const uc_err e = uc.uc_emu_start(engine, stub, kReturn + 0x204, 0, 200000);
        if (e != UC_ERR_OK) return false;
        std::uint64_t eip = 0;
        uc.uc_reg_read(engine, UC_X86_REG_EIP, &eip);
        if (eip != kReturn + 0x204) return false;
        uc.uc_mem_read(engine, esp + 4 + 0x3C, &result, 8);
        return true;
    }
};

// What the library gives, within the 1e-12 the x87 routine keeps (it works in 53 bits: 27.00000000000001 for 3^3); the exact answers (zeros, infinities, NaN) to the bit.
bool close_enough(double got, double want) {
    if (std::isnan(want)) return std::isnan(got);
    if (std::isinf(want) || want == 0.0) return got == want && std::signbit(got) == std::signbit(want);
    return std::fabs(got - want) <= 1e-12 * std::fabs(want);
}

// The inputs for which the C library signals an error (a pole, a domain error, an overflow or underflow): the routine calls the C runtime's error handler there, which
// reads and writes the runtime's own state (errno, the user's _matherr), and the run stops at its first access to it.
bool signals_error(double x, double y, double want) {
    if (std::isnan(want) && !std::isnan(x) && !std::isnan(y)) return true;      // a domain error
    if (x == 0.0 && y < 0.0) return true;                                         // a pole
    if (std::isinf(want) && std::isfinite(x) && std::isfinite(y)) return true;    // an overflow
    if (want == 0.0 && x != 0.0 && std::isfinite(x) && std::isfinite(y)) return true;   // an underflow
    return false;
}

}  // namespace

CB_TEST("engine.ucrt_pow.the_x87_helper_of_msvc2017_mixed_is_pow", [] {
    CB_WINDOWS_ONLY("it runs a 32-bit program's code on Unicorn");
    const std::filesystem::path exe = testing::data_path("formats/testdata/language/msvc2017_mixed.exe");
    const formats::pe::Image image = formats::pe::Image::open(exe);
    PowMachine m(image);
    std::mt19937_64 rng(2017);
    const auto uniform = [&](double lo, double hi) { return std::uniform_real_distribution<double>(lo, hi)(rng); };
    std::vector<std::pair<double, double>> inputs;
    // the classes the function treats apart
    const double specials[] = {0.0, -0.0, 1.0, -1.0, 2.0, -2.0, 0.5, -0.5, 3.0, 10.0, 1e-300, 1e300, HUGE_VAL, -HUGE_VAL, std::nan("")};
    for (const double x : specials)
        for (const double y : specials) inputs.emplace_back(x, y);
    for (int i = 0; i < 400; ++i) inputs.emplace_back(uniform(1e-3, 1e3), uniform(-20, 20));     // positive bases
    for (int i = 0; i < 100; ++i) inputs.emplace_back(uniform(-1e3, -1e-3), std::floor(uniform(-9, 9)));   // negative bases, integer exponents
    for (int i = 0; i < 100; ++i) inputs.emplace_back(uniform(-1e3, -1e-3), uniform(-9, 9));     // negative bases, any exponent: NaN
    for (int i = 0; i < 100; ++i) inputs.emplace_back(std::exp(uniform(-600, 600)), uniform(-1.2, 1.2));   // wide range of magnitudes, overflow and underflow
    std::size_t ran = 0, same = 0, errors = 0;
    std::string first_difference;
    int shown = 0;
    for (const auto& [x, y] : inputs) {
        const double want = std::pow(x, y);
        double got = 0;
        if (!m.run(x, y, got)) {
            if (signals_error(x, y, want)) ++errors;
            else if (shown++ < 6) first_difference += std::format("pow({}, {}) did not run to its return; ", x, y);
            continue;
        }
        ++ran;
        if (close_enough(got, want)) ++same;
        else if (shown++ < 6) first_difference += std::format("pow({}, {}): the function gives {}, the library {}; ", x, y, got, want);
    }
    std::cout << std::format("ucrt pow: {} inputs, {} run and {} agree with pow of the C library, {} that the library signals an error for\n", inputs.size(), ran, same, errors);
    if (!first_difference.empty()) std::cout << first_difference << "\n";
    CB_CHECK_EQ(ran + errors, inputs.size());
    CB_CHECK_EQ(same, ran);
    CB_CHECK(ran >= 700);
});
