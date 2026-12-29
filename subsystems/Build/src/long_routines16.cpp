#include "build/long_routines16.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

#include "build/codegen16/long_routines.hpp"
#include "formats/omf.hpp"

namespace cb::build {

namespace {

using codegen16::LongForm;
using codegen16::LongOperator;

// DX:AX by CX:BX, unsigned: the quotient in DX:AX, the rest in CX:BX. A divisor of one word is two divisions of the processor's; for another the quotient is
// one word, worked out a bit at a time.
constexpr std::string_view kDivide =
    "        or cx, cx\n"
    "        jnz bits\n"
    "        mov cx, ax\n"
    "        mov ax, dx\n"
    "        xor dx, dx\n"
    "        div bx\n"
    "        xchg ax, cx\n"
    "        div bx\n"
    "        mov bx, dx\n"
    "        mov dx, cx\n"
    "        xor cx, cx\n"
    "        jmp short divided\n"
    "    bits:\n"
    "        mov si, dx\n"
    "        xor di, di\n"
    "        mov dx, 16\n"
    "    next:\n"
    "        add ax, ax\n"
    "        adc si, si\n"
    "        adc di, di\n"
    "        cmp di, cx\n"
    "        jb less\n"
    "        ja goes\n"
    "        cmp si, bx\n"
    "        jb less\n"
    "    goes:\n"
    "        sub si, bx\n"
    "        sbb di, cx\n"
    "        inc ax\n"
    "    less:\n"
    "        dec dx\n"
    "        jnz next\n"
    "        mov bx, si\n"
    "        mov cx, di\n"
    "    divided:\n";

std::string negated(std::string_view high, std::string_view low) { return std::format("        neg {1}\n        adc {0}, 0\n        neg {0}\n", high, low); }

// The operator, on DX:AX and CX:BX (a shift: CL), its result in DX:AX.
std::string work_of(LongOperator op) {
    switch (op) {
    case LongOperator::Mul:
        return "        mov si, ax\n"
               "        mov di, dx\n"
               "        mul cx\n"
               "        xchg ax, di\n"
               "        mul bx\n"
               "        add di, ax\n"
               "        mov ax, si\n"
               "        mul bx\n"
               "        add dx, di\n";
    case LongOperator::UnsignedDiv: return std::string(kDivide);
    case LongOperator::UnsignedRem: return std::string(kDivide) + "        mov ax, bx\n        mov dx, cx\n";
    case LongOperator::Div:
    case LongOperator::Rem: {   // without their signs; the rest has the dividend's
        const bool rest = op == LongOperator::Rem;
        std::string out = "        push dx\n        or dx, dx\n        jns plus\n" + negated("dx", "ax") + "    plus:\n";
        if (!rest) out += "        pop di\n        xor di, cx\n        push di\n";
        out += "        or cx, cx\n        jns plus_too\n" + negated("cx", "bx") + "    plus_too:\n" + std::string(kDivide);
        if (rest) out += "        mov ax, bx\n        mov dx, cx\n";
        return out + "        pop di\n        or di, di\n        jns signed_so\n" + negated("dx", "ax") + "    signed_so:\n";
    }
    default: {
        const std::string_view step = op == LongOperator::Shl ? "        shl ax, 1\n        rcl dx, 1\n" : op == LongOperator::Shr ? "        sar dx, 1\n        rcr ax, 1\n" : "        shr dx, 1\n        rcr ax, 1\n";
        return std::format("        xor ch, ch\n        jcxz shifted\n    next:\n{}        loop next\n    shifted:\n", step);
    }
    }
}

// The product of two unsigned longs has names of its own in Microsoft's library, for the same work.
constexpr std::array<std::pair<std::string_view, std::string_view>, 6> kOtherNames = {{{"__aNulmul", "__aNlmul"},
                                                                                      {"__aNNaulmul", "__aNNalmul"},
                                                                                      {"__aNFaulmul", "__aNFalmul"},
                                                                                      {"__aFulmul", "__aFlmul"},
                                                                                      {"__aFNaulmul", "__aFNalmul"},
                                                                                      {"__aFFaulmul", "__aFFalmul"}}};

std::string routine(std::size_t index, std::string_view name) {
    const bool far_code = index >= codegen16::kLongRoutines / 2;
    const auto form = static_cast<LongForm>(index / codegen16::kLongOperators % codegen16::kLongForms);
    const auto op = static_cast<LongOperator>(index % codegen16::kLongOperators);
    const bool shifts = op == LongOperator::Shl || op == LongOperator::Shr || op == LongOperator::UnsignedShr;
    const int at = far_code ? 6 : 4;                                        // the arguments, from BP
    const int address = form == LongForm::Near ? 2 : form == LongForm::Far ? 4 : 0;
    std::string body = "        push bp\n        mov bp, sp\n        push si\n        push di\n";
    int bytes = 0;
    if (form == LongForm::Values) {
        if (!shifts) {
            body += std::format("        mov ax, [bp+{}]\n        mov dx, [bp+{}]\n        mov bx, [bp+{}]\n        mov cx, [bp+{}]\n", at, at + 2, at + 4, at + 6);
            bytes = 8;
        }
        body += work_of(op);
    } else {
        const std::string_view in = form == LongForm::Far ? "es:" : "";
        const std::string pointer = std::format("        {} bx, [bp+{}]\n", form == LongForm::Far ? "les" : "mov", at);
        body += pointer + std::format("        mov ax, {0}[bx]\n        mov dx, {0}[bx+2]\n", in);
        body += std::format("        mov {}, [bp+{}]\n", shifts ? "cx" : "bx", at + address);
        if (!shifts) body += std::format("        mov cx, [bp+{}]\n", at + address + 2);
        body += work_of(op) + pointer + std::format("        mov {0}[bx], ax\n        mov {0}[bx+2], dx\n", in);
        bytes = address + (shifts ? 2 : 4);
    }
    body += "        pop di\n        pop si\n        pop bp\n";
    body += std::format("        {}{}\n", far_code ? "retf" : "ret", bytes ? std::format(" {}", bytes) : std::string());
    // (C puts the first of the name's underscores before it)
    return std::format("void __declspec(naked) {} _cdecl {}(void) {{\n    _asm {{\n{}    }}\n}}\n", far_code ? "_far" : "_near", name.substr(1), body);
}

// Open Watcom's own: DX:AX by CX:BX, the result in DX:AX, a division's rest in CX:BX.
constexpr std::string_view kWatcomRoutines[] = {"__U4M", "__I4M", "__U4D", "__I4D"};

std::string watcom_routine(std::string_view name, bool far_code) {
    std::string body = "        push si\n        push di\n";
    if (name.ends_with('M')) body += work_of(LongOperator::Mul);
    else if (name == "__U4D") body += kDivide;
    else
        body += "        push dx\n        mov di, dx\n        xor di, cx\n        push di\n        or dx, dx\n        jns plus\n" + negated("dx", "ax") +
                "    plus:\n        or cx, cx\n        jns plus_too\n" + negated("cx", "bx") + "    plus_too:\n" + std::string(kDivide) +
                "        pop di\n        or di, di\n        jns quotient_so\n" + negated("dx", "ax") + "    quotient_so:\n" +
                "        pop di\n        or di, di\n        jns rest_so\n" + negated("cx", "bx") + "    rest_so:\n";
    body += "        pop di\n        pop si\n";
    return std::format("void __declspec(naked) {} _cdecl {}(void) {{\n    _asm {{\n{}        {}\n    }}\n}}\n", far_code ? "_far" : "_near", name.substr(1), body, far_code ? "retf" : "ret");
}

// What a function without /Gs calls first: the size of its variables is in AX (in CX for a _fastcall function, which has its arguments in the other
// registers), and SP is that much lower afterwards. Microsoft's own also stop the program when the stack is full; where it ends only their library knows.
constexpr std::string_view kStackChecks[] = {"__aNchkstk", "__aFchkstk", "__aNrchkstk", "__aFrchkstk"};

std::string stack_check(std::string_view name) {
    const bool far_code = name[3] == 'F';
    std::string body;
    if (name[4] == 'c') {
        body = far_code ? "        pop cx\n        pop dx\n        sub sp, ax\n        push dx\n        push cx\n        retf\n" : "        pop cx\n        sub sp, ax\n        jmp cx\n";
    } else {   // what is on the stack goes down with it: SI, BP and the place to return to
        body = "        push si\n        push bp\n        mov bp, sp\n        mov si, bp\n        sub si, cx\n        mov sp, si\n";
        for (int at = 0; at < (far_code ? 8 : 6); at += 2) body += std::format("        mov cx, [bp+{0}]\n        mov ss:[si+{0}], cx\n", at);
        body += std::format("        pop bp\n        pop si\n        {}\n", far_code ? "retf" : "ret");
    }
    return std::format("void __declspec(naked) {} _cdecl {}(void) {{\n    _asm {{\n{}    }}\n}}\n", far_code ? "_far" : "_near", name.substr(1), body);
}

// The distance of two huge pointers, in bytes: the segments' distance is one of 64 KB for each 1 shifted left by __AHSHIFT.
constexpr std::string_view kHugeDistances[] = {"__aNahdiff", "__aFahdiff"};

std::string huge_distance(std::string_view name) {
    const bool far_code = name[3] == 'F';
    const int at = far_code ? 6 : 4;
    return std::format("extern int _cdecl _near _AHSHIFT;\nvoid __declspec(naked) {} _cdecl {}(void) {{\n    _asm {{\n        push bp\n        mov bp, sp\n        mov dx, [bp+{}]\n        sub dx, [bp+{}]\n        sbb bx, bx\n"
                       "        mov cx, offset _AHSHIFT\n        jcxz shifted\n    next:\n        sar bx, 1\n        rcr dx, 1\n        loop next\n    shifted:\n"
                       "        mov ax, [bp+{}]\n        sub ax, [bp+{}]\n        sbb dx, 0\n        pop bp\n        {} 8\n    }}\n}}\n",
                       far_code ? "_far" : "_near", name.substr(1), at + 2, at + 6, at, at + 4, far_code ? "retf" : "ret");
}

// A floating value made a whole number of 4 bytes, towards 0: from the 8087's stack to DX:AX.
constexpr std::string_view kFloatToLong[] = {"__aNftol", "__aFftol"};

std::string float_to_long(std::string_view name) {
    const bool far_code = name[3] == 'F';
    return std::format("void __declspec(naked) {} _cdecl {}(void) {{\n    _asm {{\n        push bp\n        mov bp, sp\n        sub sp, 12\n        fstcw [bp-2]\n        fwait\n        mov ax, [bp-2]\n        or ah, 0Ch\n"
                       "        mov [bp-4], ax\n        fldcw [bp-4]\n        fistp qword ptr [bp-12]\n        fldcw [bp-2]\n        fwait\n        mov ax, [bp-12]\n        mov dx, [bp-10]\n        mov sp, bp\n        pop bp\n"
                       "        {}\n    }}\n}}\n",
                       far_code ? "_far" : "_near", name.substr(1), far_code ? "retf" : "ret");
}

// 4 bytes in DX:AX rotated by CL places, to the left or to the right.
constexpr std::string_view kRotations[] = {"__aNllrot", "__aFllrot", "__aNlrrot", "__aFlrrot"};

std::string rotation(std::string_view name) {
    const bool far_code = name[3] == 'F', left = name[5] == 'l';
    return std::format("void __declspec(naked) {} _cdecl {}(void) {{\n    _asm {{\n        xor ch, ch\n        jcxz rotated\n    next:\n{}        loop next\n    rotated:\n        {}\n    }}\n}}\n",
                       far_code ? "_far" : "_near", name.substr(1),
                       left ? "        shl ax, 1\n        rcl dx, 1\n        adc ax, 0\n" : "        shr dx, 1\n        rcr ax, 1\n        jnc none\n        or dh, 80h\n    none:\n", far_code ? "retf" : "ret");
}

// Where a function leaves a float or a double that it gives back.
constexpr std::string_view kFloatResult = "__fac";

}  // namespace

std::set<std::string> long_routines_missing(std::span<const Bytes> objects) {
    std::set<std::string> called, held;
    for (const Bytes& object : objects) {
        const auto [publics, externals] = formats::omf::names_of(object);
        held.insert(publics.begin(), publics.end());
        for (const std::string_view name : codegen16::kLongRoutineNames)
            if (externals.contains(std::string(name))) called.emplace(name);
        for (const std::string_view name : kStackChecks)
            if (externals.contains(std::string(name))) called.emplace(name);
        for (const std::string_view name : kWatcomRoutines)
            if (externals.contains(std::string(name))) called.emplace(name);
        for (const std::string_view name : kHugeDistances)
            if (externals.contains(std::string(name))) called.emplace(name);
        for (const std::string_view name : kFloatToLong)
            if (externals.contains(std::string(name))) called.emplace(name);
        for (const std::string_view name : kRotations)
            if (externals.contains(std::string(name))) called.emplace(name);
        if (externals.contains(std::string(kFloatResult))) called.emplace(kFloatResult);
        for (const auto& [name, same] : kOtherNames)
            if (externals.contains(std::string(name))) called.emplace(name);
    }
    std::erase_if(called, [&](const std::string& name) { return held.contains(name); });
    return called;
}

std::string long_routines_source(const std::set<std::string>& names, bool far_code) {
    std::string out;
    for (const std::string_view name : kStackChecks)
        if (names.contains(std::string(name))) out += stack_check(name);
    for (const std::string_view name : kWatcomRoutines)
        if (names.contains(std::string(name))) out += watcom_routine(name, far_code);
    for (const std::string_view name : kHugeDistances)
        if (names.contains(std::string(name))) out += huge_distance(name);
    for (const std::string_view name : kFloatToLong)
        if (names.contains(std::string(name))) out += float_to_long(name);
    for (const std::string_view name : kRotations)
        if (names.contains(std::string(name))) out += rotation(name);
    if (names.contains(std::string(kFloatResult))) out += "double _near _fac;\n";
    for (std::size_t i = 0; i < codegen16::kLongRoutineNames.size(); ++i) {
        const std::string_view name = codegen16::kLongRoutineNames[i];
        if (names.contains(std::string(name))) out += routine(i, name);
        for (const auto& [other, same] : kOtherNames)
            if (same == name && names.contains(std::string(other))) out += routine(i, other);
    }
    return out;
}

}  // namespace cb::build
