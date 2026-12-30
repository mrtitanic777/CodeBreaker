// Types known at run time: dynamic_cast, typeid, and the library's classes that belong to them (type_info, exception, bad_cast, bad_typeid,
// __non_rtti_object).
//
// Before a class's table of virtual functions stands the address of its record. The compiler writes (kernel/Core.BuildTools, front/cplusplus/
// exception_tables.cpp):
//   the record    0 zero, 4 where this table's pointer is in the whole object, 8 how far before it the word is that says how much further it has moved
//                 (0: there is none), 12 the type, 16 the classes
//   the classes   0 zero, 4 flags, 8 how many, 12 the address of the list: the class itself and all its bases, each followed by its own
//   a class       0 the type, 4 how many of the list are its bases, 8 its place in the whole object (three words, as for what is thrown), 20 flags
//                 (1 not to be reached from outside, 2 more than one of it)
// An exception has 0 the table, 4 its text, 8 whether the text is to be given back.
#include <format>
#include <memory>
#include <utility>

#include "library_routines32_parts.hpp"

namespace cb::build::library_routines32 {

namespace {

// An object with virtual functions in EAX -> the whole one in EAX, its record in ECX.
constexpr std::string_view kWhole = R"(    push esi
    mov esi, eax
    mov ecx, [eax]
    mov ecx, [ecx-4]
    cmp dword [ecx], 0
    jne .bad
    sub eax, [ecx+4]
    cmp dword [ecx+8], 0
    je .done
    sub esi, [ecx+8]
    sub eax, [esi]
.done:
    pop esi
    ret
.bad:
    call codebreaker_no_object
)";
constexpr std::string_view kNoObject = R"(    push 0
    push dword .text
    push dword ??_7__non_rtti_object@@6B@
    mov eax, esp
    push dword codebreaker_throws___non_rtti_object
    push eax
    call __CxxThrowException@8
.text:
    db "no type at run time", 0
)";
// The system's handler while an object is looked at: what is not one may lie anywhere.
constexpr std::string_view kLooking = R"(    mov eax, [esp+4]
    test dword [eax+4], 6
    jnz .on
    cmp dword [eax], 0C0000005h
    jne .on
    call codebreaker_no_object
.on:
    mov eax, 1
    ret
)";

constexpr std::string_view kTypeId = R"(    mov eax, [esp+4]
    test eax, eax
    jz .none
    push dword codebreaker_looking
    push dword [fs:0]
    mov [fs:0], esp
    call codebreaker_whole
    mov eax, [ecx+12]
    pop dword [fs:0]
    pop ecx
    ret
.none:
    push 0
    push dword .text
    push dword ??_7bad_typeid@@6B@
    mov eax, esp
    push dword codebreaker_throws_bad_typeid
    push eax
    call __CxxThrowException@8
.text:
    db "typeid of a null pointer", 0
)";

constexpr std::string_view kCastToVoid = R"(    mov eax, [esp+4]
    test eax, eax
    jz .done
    push dword codebreaker_looking
    push dword [fs:0]
    mov [fs:0], esp
    call codebreaker_whole
    pop dword [fs:0]
    pop ecx
.done:
    ret
)";

// Two types in EAX and EDX -> the flag Z when they are the same: one address, or one name.
constexpr std::string_view kSameType = R"(    cmp eax, edx
    je .done
    push ecx
.letter:
    mov cl, [eax+8]
    cmp cl, [edx+8]
    jne .differs
    inc eax
    inc edx
    test cl, cl
    jnz .letter
.differs:
    pop ecx
.done:
    ret
)";

// (an object with virtual functions, how far it is in the part the pointer is to, that part's type, the type wanted, whether a reference is wanted).
// First a class wanted that has this very part as its base; then, when the part can be reached from outside, the only one there is.
constexpr std::string_view kDynamicCast = R"(    push ebp
    mov ebp, esp
    sub esp, 24
    push ebx
    push esi
    push edi
    push dword codebreaker_looking
    push dword [fs:0]
    mov [fs:0], esp
    xor eax, eax
    cmp [ebp+8], eax
    je .done
    mov eax, [ebp+8]
    call codebreaker_whole
    mov [ebp-4], eax
    mov eax, [ebp+8]
    sub eax, [ebp+12]
    mov [ebp-8], eax
    mov ecx, [ecx+16]
    mov eax, [ecx+8]
    mov esi, [ecx+12]
    lea eax, [esi+eax*4]
    mov [ebp-12], eax
    xor eax, eax
    mov [ebp-16], eax
    mov [ebp-20], eax
    mov [ebp-24], esi
.wanted:
    cmp esi, [ebp-12]
    jae .searched
    mov ebx, [esi]
    mov eax, [ebx]
    mov edx, [ebp+20]
    call codebreaker_same_type
    jne .next_wanted
    mov edi, esi
.below:
    mov ecx, [edi]
    test byte [ebx+20], 1
    jnz .reached
    test byte [ecx+20], 1
    jnz .next_below
.reached:
    call .is_part
    jne .next_below
    mov ecx, ebx
    mov eax, [ebp-4]
    call codebreaker_part
    cmp dword [ebp-16], 0
    je .first
    cmp eax, [ebp-16]
    jne .fails
.first:
    mov [ebp-16], eax
    jmp .next_wanted
.next_below:
    add edi, 4
    mov eax, [ebx+4]
    lea eax, [esi+eax*4]
    cmp edi, eax
    jbe .below
.next_wanted:
    add esi, 4
    jmp .wanted
.searched:
    mov eax, [ebp-16]
    test eax, eax
    jnz .done
    mov esi, [ebp-24]
.beside:
    cmp esi, [ebp-12]
    jae .both
    mov ecx, [esi]
    add esi, 4
    test byte [ecx+20], 1
    jnz .beside
    call .is_part
    jne .not_the_part
    mov dword [ebp-20], 1
.not_the_part:
    test byte [ecx+20], 2
    jnz .beside
    mov eax, [ecx]
    mov edx, [ebp+20]
    call codebreaker_same_type
    jne .beside
    mov eax, [ebp-4]
    call codebreaker_part
    mov [ebp-16], eax
    jmp .beside
.both:
    mov eax, [ebp-16]
    cmp dword [ebp-20], 0
    je .fails
    test eax, eax
    jnz .done
.fails:
    xor eax, eax
    cmp [ebp+24], eax
    je .done
    push 0
    push dword .text
    push dword ??_7bad_cast@@6B@
    mov eax, esp
    push dword codebreaker_throws_bad_cast
    push eax
    call __CxxThrowException@8
.done:
    pop dword [fs:0]
    pop edi
    pop edi
    pop esi
    pop ebx
    mov esp, ebp
    pop ebp
    ret
.is_part:
    mov eax, [ecx]
    mov edx, [ebp+16]
    call codebreaker_same_type
    jne .is_not
    mov eax, [ebp-4]
    call codebreaker_part
    cmp eax, [ebp-8]
.is_not:
    ret
.text:
    db "bad dynamic_cast", 0
)";

// type_info: 0 the table, 4 unused, 8 its name with a dot before it.
constexpr std::string_view kTypesEqual = R"(    mov eax, ecx
    mov edx, [esp+4]
    call codebreaker_same_type
    mov eax, 0
    jne .no
    inc eax
.no:
    ret 4
)";
constexpr std::string_view kTypesDiffer = R"(    mov eax, ecx
    mov edx, [esp+4]
    call codebreaker_same_type
    mov eax, 0
    je .no
    inc eax
.no:
    ret 4
)";
constexpr std::string_view kTypeBefore = R"(    mov edx, [esp+4]
.letter:
    mov al, [ecx+9]
    cmp al, [edx+9]
    jne .differs
    inc ecx
    inc edx
    test al, al
    jnz .letter
.differs:
    mov eax, 0
    jnb .no
    inc eax
.no:
    ret 4
)";

// A text in EAX -> one of its own in EAX, 0 when there is none to be had. ECX stays.
constexpr std::string_view kKeepText = R"(    push ecx
    push esi
    push edi
    mov esi, eax
    test eax, eax
    jz .done
.letter:
    inc eax
    cmp byte [eax-1], 0
    jne .letter
    sub eax, esi
    mov edi, eax
    push eax
    push 0
    call _GetProcessHeap@0
    push eax
    call _HeapAlloc@12
    test eax, eax
    jz .done
    mov ecx, edi
    mov edi, eax
    rep movsb
.done:
    pop edi
    pop esi
    pop ecx
    ret
)";
constexpr std::string_view kWithoutText = R"(    xor eax, eax
    mov [ecx+4], eax
    mov [ecx+8], eax
    mov dword [ecx], ??_7exception@@6B@
    mov eax, ecx
    ret
)";
constexpr std::string_view kGiveText = R"(    cmp dword [ecx+8], 0
    je .done
    cmp dword [ecx+4], 0
    je .done
    push ecx
    push dword [ecx+4]
    push 0
    call _GetProcessHeap@0
    push eax
    call _HeapFree@12
    pop ecx
    mov dword [ecx+8], 0
.done:
    ret
)";
constexpr std::string_view kAssigned = R"(    mov edx, [esp+4]
    cmp edx, ecx
    je .done
    push edx
    call codebreaker_give_text
    pop edx
    mov eax, [edx+4]
    mov edx, [edx+8]
    test edx, edx
    jz .kept
    push edx
    call codebreaker_keep_text
    pop edx
.kept:
    mov [ecx+4], eax
    mov [ecx+8], edx
.done:
    mov eax, ecx
    ret 4
)";
constexpr std::string_view kWhat = R"(    mov eax, [ecx+4]
    test eax, eax
    jnz .done
    mov eax, .none
.done:
    ret
.none:
    db "unknown exception", 0
)";
// (flags: 1 the memory as well)
constexpr std::string_view kDeleting = R"(    push ecx
    call codebreaker_give_text
    test byte [esp+8], 1
    jz .done
    push dword [esp]
    call ??3@YAXPAX@Z
    pop ecx
.done:
    pop eax
    ret 4
)";

constexpr std::string_view kNew = R"(    mov eax, [esp+4]
    push eax
    push 0
    call _GetProcessHeap@0
    push eax
    call _HeapAlloc@12
    ret
)";
constexpr std::string_view kDelete = R"(    mov eax, [esp+4]
    test eax, eax
    jz .done
    push eax
    push 0
    call _GetProcessHeap@0
    push eax
    call _HeapFree@12
.done:
    ret
)";

constexpr std::string_view kHeap = "_GetProcessHeap@0", kAllocate = "_HeapAlloc@12", kFree = "_HeapFree@12", kKeep = "codebreaker_keep_text", kGive = "codebreaker_give_text";

struct Library {
    std::vector<Routine>& out;


    // A name that is put together lives as long as the program.
    static std::string_view kept(std::string text) {
        static std::vector<std::unique_ptr<std::string>> all;
        return *all.emplace_back(std::make_unique<std::string>(std::move(text)));
    }
    void add(std::string_view name, std::string_view code, std::vector<std::string_view> calls = {}) { out.push_back({name, std::move(calls), std::string(code), false, {}}); }
    void add_data(std::string_view name, std::string code, std::vector<std::string_view> calls, std::string before = {}) { out.push_back({name, std::move(calls), std::move(code), true, std::move(before)}); }

    // The type, its table of virtual functions, and what is thrown for an object of it. `bases`: of the classes, itself first.
    void add_class(std::string_view name, const std::vector<std::string_view>& bases, const std::vector<std::string_view>& functions, bool is_thrown) {
        const auto of = [](std::string_view what, std::string_view c) { return kept(std::format("codebreaker_{}_{}", what, c)); };
        add_data(of("type", name), std::format("    dd ??_7type_info@@6B@, 0\n    db \".?AV{}@@\", 0\n", name), {"??_7type_info@@6B@"});
        add_data(of("base", name), std::format("    dd {}, {}, 0, -1, 0, 0\n", of("type", name), bases.size() - 1), {of("type", name)});
        std::string list, thrown;
        std::vector<std::string_view> listed, caught;
        for (const std::string_view b : bases) {
            list += std::format("    dd {}\n", of("base", b));
            listed.push_back(of("base", b));
            thrown += std::format("    dd {}\n", of("caught", b));
            caught.push_back(of("caught", b));
        }
        const std::string_view classes = of("classes", name), record = of("record", name), table = kept(std::format("??_7{}@@6B@", name));
        add_data(classes, std::format("    dd 0, 0, {}, .list\n.list:\n{}", bases.size(), list), listed);
        add_data(record, std::format("    dd 0, 0, 0, {}, {}\n", of("type", name), classes), {of("type", name), classes});
        std::string entries;
        for (const std::string_view f : functions) entries += std::format("    dd {}\n", f);
        std::vector<std::string_view> calls = functions;
        calls.push_back(record);
        add_data(table, entries, calls, std::format("    dd {}\n", record));
        if (!is_thrown) return;
        const std::string_view copy = kept(std::format("??0{0}@@QAE@ABV0@@Z", name)), gone = kept(std::format("??1{}@@UAE@XZ", name));
        add_data(of("caught", name), std::format("    dd 0, {}, 0, -1, 0, 12, {}\n", of("type", name), copy), {of("type", name), copy});
        caught.push_back(gone);
        add_data(of("throws", name), std::format("    dd 0, {}, 0, .list\n.list:\n    dd {}\n{}", gone, bases.size(), thrown), caught);
        // (a text by its address, or by a reference to that)
        const bool by_reference = name == "exception" || name == "bad_cast";
        add(kept(std::format("??0{}@@QAE@{}@Z", name, by_reference ? "ABQBD" : "PBD")),
            std::format("    mov eax, [esp+4]\n{}    call {}\n    mov [ecx+4], eax\n    mov dword [ecx+8], 1\n    mov dword [ecx], {}\n    mov eax, ecx\n    ret 4\n", by_reference ? "    mov eax, [eax]\n" : "", kKeep, table),
            {kKeep, table});
        add(copy,
            std::format("    mov edx, [esp+4]\n    mov eax, [edx+4]\n    mov edx, [edx+8]\n    test edx, edx\n    jz .kept\n    push edx\n    call {}\n    pop edx\n.kept:\n    mov [ecx+4], eax\n    mov [ecx+8], edx\n"
                        "    mov dword [ecx], {}\n    mov eax, ecx\n    ret 4\n", kKeep, table),
            {kKeep, table});
        add(gone, std::format("    jmp {}\n", kGive), {kGive});
    }
};

}  // namespace

std::vector<Routine> type_routines() {
    std::vector<Routine> out;
    Library l{out};
    constexpr std::string_view kThrow = "__CxxThrowException@8", kSame = "codebreaker_same_type", kPart = "codebreaker_part", kFind = "codebreaker_whole", kLook = "codebreaker_looking",
                               kNone = "codebreaker_no_object";
    l.add("___RTDynamicCast", kDynamicCast, {kFind, kLook, kSame, kPart, kThrow, "??_7bad_cast@@6B@", "codebreaker_throws_bad_cast"});
    l.add("___RTtypeid", kTypeId, {kFind, kLook, kThrow, "??_7bad_typeid@@6B@", "codebreaker_throws_bad_typeid"});
    l.add("___RTCastToVoid", kCastToVoid, {kFind, kLook});
    l.add(kFind, kWhole, {kNone});
    l.add(kLook, kLooking, {kNone});
    l.add(kNone, kNoObject, {kThrow, "??_7__non_rtti_object@@6B@", "codebreaker_throws___non_rtti_object"});
    l.add(kSame, kSameType);

    l.add("??8type_info@@QBEHABV0@@Z", kTypesEqual, {kSame});
    l.add("??9type_info@@QBEHABV0@@Z", kTypesDiffer, {kSame});
    l.add("?before@type_info@@QBEHABV1@@Z", kTypeBefore);
    l.add("?raw_name@type_info@@QBEPBDXZ", "    lea eax, [ecx+8]\n    ret\n");
    l.add("??1type_info@@UAE@XZ", "    ret\n");
    l.add("codebreaker_no_deleting", "    mov eax, ecx\n    ret 4\n");   // (what typeid gives is never deleted)
    l.add_class("type_info", {"type_info"}, {"codebreaker_no_deleting"}, false);

    const std::vector<std::string_view> functions = {"codebreaker_deleting", "?what@exception@@UBEPBDXZ"};
    l.add_class("exception", {"exception"}, functions, true);
    l.add_class("bad_cast", {"bad_cast", "exception"}, functions, true);
    l.add_class("bad_typeid", {"bad_typeid", "exception"}, functions, true);
    l.add_class("__non_rtti_object", {"__non_rtti_object", "bad_typeid", "exception"}, functions, true);
    l.add("??0exception@@QAE@XZ", kWithoutText, {"??_7exception@@6B@"});
    l.add("??4exception@@QAEAAV0@ABV0@@Z", kAssigned, {kGive, kKeep});
    l.add("?what@exception@@UBEPBDXZ", kWhat);
    l.add("codebreaker_deleting", kDeleting, {kGive, "??3@YAXPAX@Z"});
    l.add(kKeep, kKeepText, {kHeap, kAllocate});
    l.add(kGive, kGiveText, {kHeap, kFree});
    l.add("??2@YAPAXI@Z", kNew, {kHeap, kAllocate});
    l.add("??3@YAXPAX@Z", kDelete, {kHeap, kFree});
    l.add("__purecall", "    push 255\n    call _ExitProcess@4\n", {"_ExitProcess@4"});
    return out;
}

}  // namespace cb::build::library_routines32
