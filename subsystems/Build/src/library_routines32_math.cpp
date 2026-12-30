// The mathematics of the C library for 32-bit code: exp, pow, sin and the others, with their numbers on the coprocessor's stack (_CIpow, for /Oi) or in
// double parameters (pow). With the inputs of the test and thousands of random ones they give the same bits as the library of Visual C++ 2.0, but for numbers
// that are infinite, -0 or none.
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "core/text.hpp"
#include "library_routines32_parts.hpp"

namespace cb::build::library_routines32 {

namespace {

constexpr std::string_view kPower = "codebreaker_power_of_two";

// `a; b; c` a line each.
std::string lines(std::string_view code) {
    std::string out;
    for (const std::string_view line : text::split(code, ';')) out += std::format("    {}\n", text::trim(line));
    return text::replace_all(out, "    .", ".");   // (a label)
}

// Between these a routine counts with all 64 bits of a number, to the nearest. [esp+4] is its own to use.
constexpr std::string_view kExactly = "sub esp, 8; fstcw [esp]; mov ax, [esp]; or ax, 0300h; and ax, 0F3FFh; mov [esp+4], ax; fldcw [esp+4];";
constexpr std::string_view kDone = "; fldcw [esp]; add esp, 8; ret";
constexpr std::string_view kHalf = "push 3F000000h; fmul dword [esp]; pop eax";
constexpr std::string_view kNumberOfNone = "; .none:; fstp st0; fldz; fdiv st0, st0; ret";   // (sin and cos do not take a number of 2 to the 63 or more)

std::string exactly(std::string_view code) { return lines(std::string(kExactly) + std::string(code) + std::string(kDone)); }

}  // namespace

std::vector<Routine> math_routines() {
    std::vector<Routine> out;
    const auto add = [&](std::string_view name, std::string code, std::vector<std::string_view> calls = {}) { out.push_back({name, std::move(calls), std::move(code), false}); };
    // ST0 = 2 to the ST0: the whole part of the exponent and the rest apart. One that is too large for that has no rest that counts.
    add(kPower, lines("fld st0; fabs; push 47000000h; fcomp dword [esp]; pop eax; fstsw ax; sahf; jae .far;"
                      "fld st0; frndint; fsub st1, st0; fxch st1; f2xm1; fld1; faddp st1, st0; fscale; fstp st1; ret;"
                      ".far:; fld1; fscale; fstp st1; ret"));
    add("__CIexp", exactly("fldl2e; fmulp st1, st0; call codebreaker_power_of_two"), {kPower});
    // ST1 to the ST0. A number below 0 has a power only when the exponent is whole; when it is odd too, the power is below 0.
    add("__CIpow", exactly("ftst; fstsw ax; sahf; jp .number; jne .number; fstp st0; fstp st0; fld1; jmp .done;"
                           ".number:; fxch st1; mov dword [esp+4], 0; ftst; fstsw ax; sahf; jae .above;"
                           "fld st1; frndint; fcomp st2; fstsw ax; sahf; jne .above;"
                           "fabs; fld st1;" + std::string(kHalf) + "; fld st0; frndint; fcompp; fstsw ax; sahf; je .above; inc dword [esp+4];"
                           ".above:; fyl2x; call codebreaker_power_of_two; cmp dword [esp+4], 0; je .done; fchs; .done:"), {kPower});
    add("__CIfmod", exactly("fxch st1; .next:; fprem; fstsw ax; sahf; jp .next; fstp st1"));
    constexpr std::string_view kOther = "fld st0; fld1; fadd st0, st1; fld1; fsub st0, st2; fmulp st1, st0; fsqrt";   // (the other side of the triangle)
    add("__CIacos", exactly(std::string(kOther) + "; fxch st1; fpatan; fstp st1"));
    add("__CIasin", exactly(std::string(kOther) + "; fstp st1; fpatan"));
    add("__CIcosh", exactly("fabs; fldl2e; fmulp st1, st0; call codebreaker_power_of_two; fld1; fdiv st0, st1; faddp st1, st0;" + std::string(kHalf)), {kPower});
    // (near 0 from e to the x less 1, which has all its digits there; so tanh)
    constexpr std::string_view kIsLarge = "fldl2e; fmulp st1, st0; fld1; fld st1; fabs; fcompp; fstsw ax; sahf; jae .large; f2xm1;";
    add("__CIsinh", exactly(std::string(kIsLarge) + "fld1; fadd st0, st1; fdivr st0, st1; faddp st1, st0; jmp .half;"
                            ".large:; call codebreaker_power_of_two; fld1; fdiv st0, st1; fsubp st1, st0; .half:;" + std::string(kHalf)), {kPower});
    add("__CItanh", exactly("fadd st0, st0;" + std::string(kIsLarge) + "push 40000000h; fld dword [esp]; pop eax; fadd st0, st1; fdivp st1, st0; jmp .done;"
                            ".large:; ftst; fstsw ax; push eax; fabs; fchs; call codebreaker_power_of_two;"
                            "fld1; fadd st0, st1; fld1; fsubrp st2, st0; fdivp st1, st0; pop eax; sahf; jae .done; fchs; .done:"), {kPower});
    // the same from parameters
    constexpr std::string_view kOne = "fld qword [esp+4];", kTwo = "fld qword [esp+4]; fld qword [esp+12];";
    const auto from_one = [&](std::string_view name, std::string_view code) { add(name, lines(std::string(kOne) + std::string(code))); };
    add("_exp", lines(std::string(kOne) + "jmp __CIexp"), {"__CIexp"});
    add("_acos", lines(std::string(kOne) + "jmp __CIacos"), {"__CIacos"});
    add("_asin", lines(std::string(kOne) + "jmp __CIasin"), {"__CIasin"});
    add("_cosh", lines(std::string(kOne) + "jmp __CIcosh"), {"__CIcosh"});
    add("_sinh", lines(std::string(kOne) + "jmp __CIsinh"), {"__CIsinh"});
    add("_tanh", lines(std::string(kOne) + "jmp __CItanh"), {"__CItanh"});
    add("_pow", lines(std::string(kTwo) + "jmp __CIpow"), {"__CIpow"});
    add("_fmod", lines(std::string(kTwo) + "jmp __CIfmod"), {"__CIfmod"});
    add("_atan2", lines(std::string(kTwo) + "fpatan; ret"));
    from_one("_atan", "fld1; fpatan; ret");
    from_one("_log", "fldln2; fxch st1; fyl2x; ret");
    from_one("_log10", "fldlg2; fxch st1; fyl2x; ret");
    from_one("_sqrt", "fsqrt; ret");
    from_one("_fabs", "fabs; ret");
    from_one("_sin", "fsin; fstsw ax; sahf; jp .none; ret" + std::string(kNumberOfNone));
    from_one("_cos", "fcos; fstsw ax; sahf; jp .none; ret" + std::string(kNumberOfNone));
    from_one("_tan", "fptan; fstsw ax; sahf; jp .none; fstp st0; ret" + std::string(kNumberOfNone));
    const auto to_whole = [&](std::string_view name, std::string_view direction) {
        from_one(name, std::format("sub esp, 8; fstcw [esp]; mov ax, [esp]; and ax, 0F3FFh; or ax, {}; mov [esp+4], ax; fldcw [esp+4]; frndint; fldcw [esp]; add esp, 8; ret", direction));
    };
    to_whole("_floor", "0400h");
    to_whole("_ceil", "0800h");
    return out;
}

}  // namespace cb::build::library_routines32
