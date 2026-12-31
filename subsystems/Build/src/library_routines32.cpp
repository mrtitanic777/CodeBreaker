#include "build/library_routines32.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "formats/omf.hpp"
#include "library_routines32_parts.hpp"
#include "toolchain/x86asm/x86asm.hpp"

namespace cb::build {

namespace {

using library_routines32::Routine;

// Behind some of the routines, under names no C has.
constexpr std::string_view kDivide = "codebreaker_divide", kUnwinding = "codebreaker_unwinding";

// The numbers a and b of 8 bytes, from the stack behind three saved registers, into EDX:EAX and ECX:EBX.
constexpr std::string_view kSaveAndLoad =
    "    push ebx\n    push esi\n    push edi\n    mov eax, [esp+16]\n    mov edx, [esp+20]\n    mov ebx, [esp+24]\n    mov ecx, [esp+28]\n";
constexpr std::string_view kRestore = "    pop edi\n    pop esi\n    pop ebx\n    ret 16\n";
constexpr std::string_view kRestIsResult = "    mov eax, ebx\n    mov edx, ecx\n";

std::string negated(std::string_view high, std::string_view low) { return std::format("    neg {1}\n    adc {0}, 0\n    neg {0}\n", high, low); }

std::string unsigned_division(bool rest) { return std::format("{}    call {}\n{}{}", kSaveAndLoad, kDivide, rest ? kRestIsResult : "", kRestore); }

// Without the signs; the quotient is below 0 when they differ, the rest when a is.
std::string signed_division(bool rest) {
    std::string out(kSaveAndLoad);
    out += "    mov esi, edx\n";
    if (!rest) out += "    xor esi, ecx\n";
    out += "    test edx, edx\n    jns .a\n" + negated("edx", "eax") + ".a:\n    test ecx, ecx\n    jns .b\n" + negated("ecx", "ebx") + std::format(".b:\n    call {}\n", kDivide);
    if (rest) out += kRestIsResult;
    return out + "    test esi, esi\n    jns .c\n" + negated("edx", "eax") + ".c:\n" + std::string(kRestore);
}

// EDX:EAX by CL. The processor counts to 31 only.
std::string shift_left() {
    return "    cmp cl, 64\n    jae .none\n    cmp cl, 32\n    jae .far\n    shld edx, eax, cl\n    shl eax, cl\n    ret\n"
           ".far:\n    mov edx, eax\n    xor eax, eax\n    shl edx, cl\n    ret\n.none:\n    xor eax, eax\n    xor edx, edx\n    ret\n";
}
std::string shift_right(bool has_sign) {
    const std::string_view by = has_sign ? "sar" : "shr", fill = has_sign ? "sar edx, 31" : "xor edx, edx";
    return std::format("    cmp cl, 64\n    jae .none\n    cmp cl, 32\n    jae .far\n    shrd eax, edx, cl\n    {0} edx, cl\n    ret\n"
                       ".far:\n    mov eax, edx\n    {1}\n    {0} eax, cl\n    ret\n.none:\n    {1}\n    mov eax, edx\n    ret\n",
                       by, fill);
}

// EAX bytes more of stack, each of its pages touched in turn, or the system does not give it. ECX stays.
constexpr std::string_view kMoreStack =
    "    push ecx\n    lea ecx, [esp+8]\n.page:\n    cmp eax, 1000h\n    jb .last\n    sub ecx, 1000h\n    sub eax, 1000h\n    test [ecx], eax\n    jmp .page\n"
    ".last:\n    sub ecx, eax\n    test [ecx], eax\n    mov eax, esp\n    mov esp, ecx\n    mov ecx, [eax]\n    mov eax, [eax+4]\n    jmp eax\n";

// A function with __try has, from its EBP: -24 its ESP, -20 what a filter sees of the exception, -16 the record the system knows: the one before, the
// handler, the table, the number of the block it is in. A row of the table: the block outside, the filter (0: a __finally), the handler.
constexpr std::string_view kHandler =
    "    push ebp\n    mov ebp, esp\n    sub esp, 8\n    push ebx\n    push esi\n    push edi\n    cld\n"
    "    mov ebx, [ebp+12]\n    mov eax, [ebp+8]\n    test dword [eax+4], 6\n    jnz .unwinds\n"   // (unwinding, for a handler outside)
    "    mov [ebp-8], eax\n    mov eax, [ebp+16]\n    mov [ebp-4], eax\n    lea eax, [ebp-8]\n    mov [ebx-4], eax\n    mov esi, [ebx+12]\n"
    ".next:\n    cmp esi, -1\n    je .search\n    mov edi, [ebx+8]\n    lea ecx, [esi+esi*2]\n    lea edi, [edi+ecx*4]\n"
    "    cmp dword [edi+4], 0\n    je .outside\n    push ebx\n    push esi\n    push edi\n    push ebp\n    lea ebp, [ebx+16]\n    call dword [edi+4]\n    pop ebp\n    pop edi\n    pop esi\n    pop ebx\n"
    "    test eax, eax\n    jz .outside\n    js .goes_on\n"
    "    push ebx\n    call __global_unwind2\n    add esp, 4\n    lea ebp, [ebx+16]\n    push esi\n    push ebx\n    call __local_unwind2\n    add esp, 8\n"
    "    mov eax, [edi]\n    mov [ebx+12], eax\n    call dword [edi+8]\n"   // (it sets ESP and stays in the function)
    ".outside:\n    mov esi, [edi]\n    jmp .next\n"
    ".unwinds:\n    push ebp\n    lea ebp, [ebx+16]\n    push -1\n    push ebx\n    call __local_unwind2\n    add esp, 8\n    pop ebp\n"
    ".search:\n    mov eax, 1\n    jmp .done\n.goes_on:\n    xor eax, eax\n.done:\n    pop edi\n    pop esi\n    pop ebx\n    mov esp, ebp\n    pop ebp\n    ret\n";

// (record, up to which block): each __finally on the way is called, with a record of our own in front that says so.
constexpr std::string_view kLocalUnwind =
    "    push ebx\n    push esi\n    push edi\n    mov eax, [esp+16]\n    push eax\n    push dword codebreaker_unwinding\n    push dword [fs:0]\n    mov [fs:0], esp\n"
    ".next:\n    mov ebx, [esp+28]\n    mov esi, [ebx+12]\n    cmp esi, -1\n    je .done\n    cmp esi, [esp+32]\n    je .done\n"
    "    mov edi, [ebx+8]\n    lea ecx, [esi+esi*2]\n    mov eax, [edi+ecx*4]\n    mov [ebx+12], eax\n    cmp dword [edi+ecx*4+4], 0\n    jne .next\n"
    "    push ebp\n    lea ebp, [ebx+16]\n    call dword [edi+ecx*4+8]\n    pop ebp\n    jmp .next\n"
    ".done:\n    pop dword [fs:0]\n    add esp, 8\n    pop edi\n    pop esi\n    pop ebx\n    ret\n";

const std::vector<Routine>& routines() {
    static const std::vector<Routine> all = [] {
        std::vector<Routine> out;
        const auto add = [&](std::string_view name, std::string code, std::vector<std::string_view> calls = {}) { out.push_back({name, std::move(calls), std::move(code), false, {}}); };
        add("__allmul", "    mov eax, [esp+8]\n    imul eax, [esp+12]\n    mov ecx, [esp+16]\n    imul ecx, [esp+4]\n    add ecx, eax\n    mov eax, [esp+4]\n    mul dword [esp+12]\n    add edx, ecx\n    ret 16\n");
        add("__alldiv", signed_division(false), {kDivide});
        add("__allrem", signed_division(true), {kDivide});
        add("__aulldiv", unsigned_division(false), {kDivide});
        add("__aullrem", unsigned_division(true), {kDivide});
        add("__allshl", shift_left());
        add("__allshr", shift_right(true));
        add("__aullshr", shift_right(false));
        // EDX:EAX by ECX:EBX, the rest in ECX:EBX. By one word it is two of the processor's; else the quotient is one word, a bit at a time.
        add(kDivide,
            "    test ecx, ecx\n    jnz .bits\n    mov ecx, eax\n    mov eax, edx\n    xor edx, edx\n    div ebx\n    xchg eax, ecx\n    div ebx\n    mov ebx, edx\n    mov edx, ecx\n    xor ecx, ecx\n    ret\n"
            ".bits:\n    push esi\n    push edi\n    push ebp\n    mov esi, edx\n    xor edi, edi\n    mov ebp, 32\n"
            ".next:\n    add eax, eax\n    adc esi, esi\n    adc edi, edi\n    cmp edi, ecx\n    jb .less\n    ja .goes\n    cmp esi, ebx\n    jb .less\n"
            ".goes:\n    sub esi, ebx\n    sbb edi, ecx\n    inc eax\n.less:\n    dec ebp\n    jnz .next\n    mov ebx, esi\n    mov ecx, edi\n    xor edx, edx\n    pop ebp\n    pop edi\n    pop esi\n    ret\n");
        // towards 0, from the coprocessor's stack to EDX:EAX
        add("__ftol", "    sub esp, 12\n    fstcw [esp]\n    fwait\n    mov ax, [esp]\n    or ah, 0Ch\n    mov [esp+2], ax\n    fldcw [esp+2]\n    fistp qword [esp+4]\n    fldcw [esp]\n    mov eax, [esp+4]\n    mov edx, [esp+8]\n    add esp, 12\n    ret\n");
        add("__chkstk", std::string(kMoreStack));
        add("__alloca_probe", std::string(kMoreStack));
        add("__except_handler3", std::string(kHandler), {"__global_unwind2", "__local_unwind2"});
        add("__local_unwind2", std::string(kLocalUnwind), {kUnwinding});
        add("__global_unwind2",   // (the system comes back to the place it is given, with what registers it likes)
            "    push ebp\n    mov ebp, esp\n    push ebx\n    push esi\n    push edi\n    push ebp\n    push 0\n    push 0\n    push dword .back\n    push dword [ebp+8]\n    call _RtlUnwind@16\n"
            ".back:\n    pop ebp\n    pop edi\n    pop esi\n    pop ebx\n    pop ebp\n    ret\n", {"_RtlUnwind@16"});
        // Whether a __finally runs because something left its block: __local_unwind2's record is in front, for the function of this EBP.
        add("__abnormal_termination",
            "    mov ecx, [fs:0]\n    xor eax, eax\n    cmp dword [ecx+4], codebreaker_unwinding\n    jne .no\n    mov edx, [ecx+8]\n    add edx, 16\n    cmp edx, ebp\n    jne .no\n    inc eax\n.no:\n    ret\n", {kUnwinding});
        add(kUnwinding, "    mov eax, 1\n    ret\n");
        // The frame of a function with something to destroy, as cl 4.0 asks for it with /O1: EBP, and from there -4 the state, -8 the handler (it comes in EAX), -12 the
        // record before. ECX is the caller's.
        add("__EH_prolog", "    push -1\n    push eax\n    push dword [fs:0]\n    mov [fs:0], esp\n    mov eax, [esp+12]\n    mov [esp+12], ebp\n    lea ebp, [esp+12]\n    jmp eax\n");
        std::ranges::move(library_routines32::exception_routines(), std::back_inserter(out));
        std::ranges::move(library_routines32::math_routines(), std::back_inserter(out));
        std::ranges::move(library_routines32::type_routines(), std::back_inserter(out));
        std::ranges::move(library_routines32::name_routines(), std::back_inserter(out));
        return out;
    }();
    return all;
}

constexpr std::string_view kFirstRecord = "__except_list";   // the word at FS:0, by its name

// The routines among these names, and those they call, but for what is held already.
std::set<std::string> with_called(const std::set<std::string>& names, const std::set<std::string>& held) {
    std::set<std::string> out;
    const auto want = [&](const auto& self, std::string_view name) -> void {
        const auto r = std::ranges::find(routines(), name, &Routine::name);
        if (r == routines().end() || held.contains(std::string(name)) || !out.emplace(name).second) return;
        for (const std::string_view other : r->calls) self(self, other);
    };
    for (const std::string& name : names) want(want, name);
    if (names.contains(std::string(kFirstRecord)) && !held.contains(std::string(kFirstRecord))) out.emplace(kFirstRecord);
    return out;
}

}  // namespace

std::set<std::string> library_routines32_missing(std::span<const Bytes> objects, std::span<const std::string> lines) {
    std::set<std::string> held, wanted;
    for (const Bytes& object : objects) {
        auto [publics, externals] = formats::omf::names_of(object);
        held.merge(publics);
        for (const auto& [name, communal] : formats::omf::read(object).communals) held.insert(name);   // (`int log;` is the program's own, too)
        wanted.merge(externals);
    }
    constexpr std::string_view kImport = "import '";
    for (const std::string& line : lines)
        if (line.starts_with(kImport)) held.insert(line.substr(kImport.size(), line.find('\'', kImport.size()) - kImport.size()));
    return with_called(wanted, held);
}

bool is_compilers_routine32(std::string_view symbol) {
    return symbol.starts_with("__") && symbol != "__purecall" && std::ranges::find(routines(), symbol, &Routine::name) != routines().end();
}

std::vector<std::string> imported_routines32(std::span<const std::string> imports) {
    std::vector<std::string> out;
    for (const std::string& name : imports)
        if ((name == "_ftol" || name.starts_with("_CI")) && is_compilers_routine32("_" + name)) out.push_back(name);
    return out;
}

std::set<std::string> library_routines32_named(std::string_view messages) {
    constexpr std::string_view kBetween = " \t\r\n\"'()";
    std::set<std::string> words;
    for (std::size_t at = messages.find_first_not_of(kBetween); at != std::string_view::npos;) {
        const std::size_t end = messages.find_first_of(kBetween, at);
        words.emplace(messages.substr(at, end == std::string_view::npos ? end : end - at));
        at = messages.find_first_not_of(kBetween, end);
    }
    return with_called(words, {});
}

std::vector<SystemRoutine> library_routines32_imports(const std::set<std::string>& names) {
    std::vector<SystemRoutine> out;
    for (const Routine& r : routines()) {
        if (!names.contains(std::string(r.name))) continue;
        for (const std::string_view symbol : r.calls)
            if (std::ranges::find(routines(), symbol, &Routine::name) == routines().end() && std::ranges::find(out, symbol, &SystemRoutine::symbol) == out.end())
                out.push_back({std::string(symbol.substr(1, symbol.find('@') - 1)), std::string(symbol)});
    }
    return out;
}

void library_routines32_import_lines(const std::set<std::string>& names, std::vector<std::string>& lines, const std::function<bool(const std::string&)>& is_own) {
    for (const auto& [name, symbol] : library_routines32_imports(names)) {
        if (is_own && is_own(name)) continue;
        const std::string head = std::format("import '{}' ", symbol);
        if (std::ranges::none_of(lines, [&](const std::string& line) { return line.starts_with(head); })) lines.push_back(std::format("{}'KERNEL32'.'{}'", head, name));
    }
}

std::string library_routines32_source(const std::set<std::string>& names, ObjectForm form) {
    std::string out = "bits 32\n";
    std::set<std::string_view> elsewhere;   // (the system's, and those the program has itself)
    for (const Routine& r : routines())
        if (names.contains(std::string(r.name)))
            for (const std::string_view other : r.calls)
                if (!names.contains(std::string(other)) && elsewhere.insert(other).second) out += std::format("extern {}\n", other);
    if (names.contains(std::string(kFirstRecord))) out += std::format("absolute 0\nglobal {0}\n{0}:\n", kFirstRecord);
    const auto section = [&](std::string_view head, bool data) {
        bool any = false;
        for (const Routine& r : routines()) {
            if (r.is_data != data || !names.contains(std::string(r.name))) continue;
            if (!any) out += head;
            any = true;
            out += std::format("align 4\n{2}global {0}\n{0}:\n{1}", r.name, r.code, r.before);
        }
    };
    const bool omf = form == ObjectForm::Omf;
    section(omf ? "segment _TEXT use32 class=CODE align=16\n" : "section .text align=16\n", false);
    section(omf ? "segment _DATA use32 class=DATA align=4\n" : "section .data align=4\n", true);
    return out;
}

Bytes library_routines32_object(const std::set<std::string>& names, ObjectForm form) {
    const std::string source = library_routines32_source(names, form);
    x86asm::Request request;
    request.cwd = "C:/library";
    request.args = {"-f", form == ObjectForm::Omf ? "obj" : "win32", "-w-all", "-o", "library.obj", "library.asm"};
    request.files["C:/library/library.asm"] = Bytes(source.begin(), source.end());
    x86asm::Result made = x86asm::assemble(request);
    if (made.exit != 0 || made.files.size() != 1) throw Error("the routines of the C library: " + made.messages);
    return std::move(made.files.begin()->second);
}

}  // namespace cb::build
