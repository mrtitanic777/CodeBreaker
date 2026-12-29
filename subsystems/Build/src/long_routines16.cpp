#include "build/long_routines16.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>
#include <vector>

#include "build/codegen16/long_routines.hpp"
#include "core/error.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "formats/omf.hpp"
#include "toolchain/x86asm/x86asm.hpp"

namespace cb::build {

namespace {

using codegen16::LongForm;
using codegen16::LongOperator;

// A routine: its name as the linker sees it, and its instructions, a line each, as both C's _asm and (in_assembly) our assembler read them. Without
// instructions it is the variable __fac.
struct Routine {
    std::string name;
    bool far_code = false;
    std::string code;
};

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

Routine routine(std::size_t index, std::string_view name) {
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
    return {std::string(name), far_code, std::move(body)};
}

// Open Watcom's own: DX:AX by CX:BX, the result in DX:AX, a division's rest in CX:BX.
constexpr std::string_view kWatcomRoutines[] = {"__U4M", "__I4M", "__U4D", "__I4D"};

Routine watcom_routine(std::string_view name, bool far_code) {
    std::string body = "        push si\n        push di\n";
    if (name.ends_with('M')) body += work_of(LongOperator::Mul);
    else if (name == "__U4D") body += kDivide;
    else
        body += "        push dx\n        mov di, dx\n        xor di, cx\n        push di\n        or dx, dx\n        jns plus\n" + negated("dx", "ax") +
                "    plus:\n        or cx, cx\n        jns plus_too\n" + negated("cx", "bx") + "    plus_too:\n" + std::string(kDivide) +
                "        pop di\n        or di, di\n        jns quotient_so\n" + negated("dx", "ax") + "    quotient_so:\n" +
                "        pop di\n        or di, di\n        jns rest_so\n" + negated("cx", "bx") + "    rest_so:\n";
    body += std::format("        pop di\n        pop si\n        {}\n", far_code ? "retf" : "ret");
    return {std::string(name), far_code, std::move(body)};
}

// What a function without /Gs calls first: the size of its variables is in AX (in CX for a _fastcall function, which has its arguments in the other
// registers), and SP is that much lower afterwards. Microsoft's own also stop the program when the stack is full; where it ends only their library knows.
constexpr std::string_view kStackChecks[] = {"__aNchkstk", "__aFchkstk", "__aNrchkstk", "__aFrchkstk"};

Routine stack_check(std::string_view name) {
    const bool far_code = name[3] == 'F';
    std::string body;
    if (name[4] == 'c') {
        body = far_code ? "        pop cx\n        pop dx\n        sub sp, ax\n        push dx\n        push cx\n        retf\n" : "        pop cx\n        sub sp, ax\n        jmp cx\n";
    } else {   // what is on the stack goes down with it: SI, BP and the place to return to
        body = "        push si\n        push bp\n        mov bp, sp\n        mov si, bp\n        sub si, cx\n        mov sp, si\n";
        for (int at = 0; at < (far_code ? 8 : 6); at += 2) body += std::format("        mov cx, [bp+{0}]\n        mov ss:[si+{0}], cx\n", at);
        body += std::format("        pop bp\n        pop si\n        {}\n", far_code ? "retf" : "ret");
    }
    return {std::string(name), far_code, std::move(body)};
}

// The distance of two huge pointers, in bytes: the segments' distance is one of 64 KB for each 1 shifted left by __AHSHIFT.
constexpr std::string_view kHugeDistances[] = {"__aNahdiff", "__aFahdiff"};

Routine huge_distance(std::string_view name) {
    const bool far_code = name[3] == 'F';
    const int at = far_code ? 6 : 4;
    return {std::string(name), far_code, std::format("        push bp\n        mov bp, sp\n        mov dx, [bp+{}]\n        sub dx, [bp+{}]\n        sbb bx, bx\n"
                       "        mov cx, offset _AHSHIFT\n        jcxz shifted\n    next:\n        sar bx, 1\n        rcr dx, 1\n        loop next\n    shifted:\n"
                       "        mov ax, [bp+{}]\n        sub ax, [bp+{}]\n        sbb dx, 0\n        pop bp\n        {} 8\n",
                       at + 2, at + 6, at, at + 4, far_code ? "retf" : "ret")};
}

// A floating value made a whole number of 4 bytes, towards 0: from the 8087's stack to DX:AX.
constexpr std::string_view kFloatToLong[] = {"__aNftol", "__aFftol"};

Routine float_to_long(std::string_view name) {
    const bool far_code = name[3] == 'F';
    return {std::string(name), far_code, std::format("        push bp\n        mov bp, sp\n        sub sp, 12\n        fstcw [bp-2]\n        fwait\n        mov ax, [bp-2]\n        or ah, 0Ch\n"
                       "        mov [bp-4], ax\n        fldcw [bp-4]\n        fistp qword ptr [bp-12]\n        fldcw [bp-2]\n        fwait\n        mov ax, [bp-12]\n        mov dx, [bp-10]\n        mov sp, bp\n        pop bp\n"
                       "        {}\n",
                       far_code ? "retf" : "ret")};
}

// 4 bytes in DX:AX rotated by CL places, to the left or to the right.
constexpr std::string_view kRotations[] = {"__aNllrot", "__aFllrot", "__aNlrrot", "__aFlrrot"};

Routine rotation(std::string_view name) {
    const bool far_code = name[3] == 'F', left = name[5] == 'l';
    return {std::string(name), far_code, std::format("        xor ch, ch\n        jcxz rotated\n    next:\n{}        loop next\n    rotated:\n        {}\n",
                       left ? "        shl ax, 1\n        rcl dx, 1\n        adc ax, 0\n" : "        shr dx, 1\n        rcr ax, 1\n        jnc none\n        or dh, 80h\n    none:\n", far_code ? "retf" : "ret")};
}

// Where a function leaves a float or a double that it gives back.
constexpr std::string_view kFloatResult = "__fac";

std::vector<Routine> routines_named(const std::set<std::string>& names, bool far_code) {
    std::vector<Routine> out;
    const auto has = [&](std::string_view name) { return names.contains(std::string(name)); };
    for (const std::string_view name : kStackChecks)
        if (has(name)) out.push_back(stack_check(name));
    for (const std::string_view name : kWatcomRoutines)
        if (has(name)) out.push_back(watcom_routine(name, far_code));
    for (const std::string_view name : kHugeDistances)
        if (has(name)) out.push_back(huge_distance(name));
    for (const std::string_view name : kFloatToLong)
        if (has(name)) out.push_back(float_to_long(name));
    for (const std::string_view name : kRotations)
        if (has(name)) out.push_back(rotation(name));
    if (has(kFloatResult)) out.push_back({std::string(kFloatResult), false, {}});
    for (std::size_t i = 0; i < codegen16::kLongRoutineNames.size(); ++i) {
        const std::string_view name = codegen16::kLongRoutineNames[i];
        if (has(name)) out.push_back(routine(i, name));
        for (const auto& [other, same] : kOtherNames)
            if (same == name && has(other)) out.push_back(routine(i, other));
    }
    return out;
}

// The number the segment of a huge pointer grows by is 1 shifted left by __AHSHIFT, a name with a number and no place.
constexpr std::string_view kHugeShift = "_AHSHIFT";
bool reads_the_shift(const Routine& r) { return r.code.find(kHugeShift) != std::string::npos; }

std::string in_c(const Routine& r) {
    if (r.code.empty()) return "double _near _fac;\n";
    // (C puts the first of the name's underscores before it)
    return std::format("{}void __declspec(naked) {} _cdecl {}(void) {{\n    _asm {{\n{}    }}\n}}\n", reads_the_shift(r) ? "extern int _cdecl _near _AHSHIFT;\n" : "", r.far_code ? "_far" : "_near",
                       r.name.substr(1), r.code);
}

// The same for our assembler: the labels are the routine's own (`.next`), and a segment is written inside the brackets.
std::string in_assembly(const Routine& r) {
    static const Regex label(R"(^ +(\w+):$)"), jump(R"(^( +(?:j\w+|loop)(?: short)? )(\w+)$)"), prefix(R"(\b([es]s):\[)");
    std::string out = std::format("align 2\nglobal {0}\n{0}:\n", r.name);
    if (r.code.empty()) return std::format("segment _BSS class=BSS align=2\ngroup DGROUP _BSS\nglobal {0}\n{0}: resb 8\n", r.name);
    for (const std::string_view line : text::lines(r.code)) {
        std::string s(line);
        if (const auto m = label.match(line)) s = std::format(".{}:", m->group(1));
        else if (const auto j = jump.match(line); j && j->group(2) != "cx") s = std::format("{}.{}", j->group(1), j->group(2));   // (`jmp cx` is a register's)
        s = prefix.replace_all(s, "[$1:");
        s = text::replace_all(s, "qword ptr", "qword");
        s = text::replace_all(s, "offset _AHSHIFT", "__AHSHIFT");
        out += s + "\n";
    }
    return out;
}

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
    for (const Routine& r : routines_named(names, far_code)) out += in_c(r);
    return out;
}

std::string long_routines_assembly(const std::set<std::string>& names, bool far_code, std::string_view segment, std::string_view segment_class) {
    std::string variables, code = std::format("segment {} class={} align=2\n", segment, segment_class);
    for (const Routine& r : routines_named(names, far_code)) {
        if (reads_the_shift(r) && variables.find("extern") == std::string::npos) variables += "extern __AHSHIFT\n";
        (r.code.empty() ? variables : code) += in_assembly(r);
    }
    return "; What the compiled code calls for integers of 4 bytes and the like, for CodeBreaker's assembler (codebreaker assemble -f obj).\nbits 16\n" + variables + code;
}

Bytes long_routines_object(const std::set<std::string>& names, bool far_code, std::string_view segment, std::string_view segment_class) {
    const std::string source = long_routines_assembly(names, far_code, segment, segment_class);
    x86asm::Request request;
    request.cwd = "C:/library";
    request.args = {"-f", "obj", "-w-all", "-o", "longs.obj", "longs.asm"};
    request.files["C:/library/longs.asm"] = Bytes(source.begin(), source.end());
    x86asm::Result made = x86asm::assemble(request);
    if (made.exit != 0 || made.files.size() != 1) throw Error("the routines for integers of 4 bytes: " + made.messages);
    return std::move(made.files.begin()->second);
}

}  // namespace cb::build
