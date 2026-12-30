// Exceptions of C++: what a throw calls, and the handler that every function with a try or with objects to destroy names to the system.
//
// Such a function has, from its EBP: -4 the state it is in, -8 its handler and -12 the record before (these three are the record the system knows),
// -16 the ESP its handlers end with. Its handler puts the function's table into EAX and goes on to ___CxxFrameHandler. The tables are written by the
// compiler (kernel/Core.BuildTools, front/cplusplus/exception_tables.cpp):
//   the function  0 a number, 4 how many states, 8 the states, 12 how many tries, 16 the tries (the inner ones first)
//   a state       0 the state outside it, 4 what destroys its object (or 0)
//   a try         0 its first state, 4 its last, 8 the last of its handlers, 12 how many handlers, 16 the handlers
//   a handler     0 flags (1 const, 2 volatile, 8 a reference), 4 the type (0: any), 8 where its variable is from EBP (0: it has none), 12 its code
//   what is thrown  0 flags (as above), 4 what destroys it, 8 unused, 12 the types it is caught as: how many, then the address of each
//   such a type   0 flags (1 plain bytes, 2 by a reference only, 4 with virtual bases), 4 the type, 8 where that part is in the object: its distance,
//                 the distance of the pointer to the table of virtual bases (below 0: in none) and the place in that table, 20 its size, 24 what copies it
//   a type        8 its name
//
// While a handler runs, a record of ours is in the system's list: 0 the one before, 4 codebreaker_caught, 8 the object, 12 what is thrown, 16 the
// exception as the system gave it, 20 the function's record, 24 its table, 28 the try, 32 the function's word at -16. By it `throw;` finds what to throw
// again; the list is each thread's own, so nothing else has to be kept.
#include "library_routines32_parts.hpp"

namespace cb::build::library_routines32 {

namespace {

// (object, what is thrown), both 0 for `throw;`. The system is told each time whom to ask when nothing catches it.
constexpr std::string_view kThrow = R"(    mov eax, [esp+4]
    mov ecx, [esp+8]
    test ecx, ecx
    jnz .raise
    mov edx, [fs:0]
.next:
    cmp edx, -1
    je .nothing
    cmp dword [edx+4], codebreaker_caught
    je .again
    mov edx, [edx]
    jmp .next
.again:
    mov eax, [edx+8]
    mov ecx, [edx+12]
    test ecx, ecx
    jnz .raise
    mov edx, [edx+16]
    lea eax, [edx+20]
    push eax
    push dword [edx+16]
    mov eax, [edx+4]
    and eax, 1
    push eax
    push dword [edx]
    call _RaiseException@16
    ret 8
.nothing:
    call ?terminate@@YAXXZ
.raise:
    push ecx
    push eax
    push dword codebreaker_unhandled
    call _SetUnhandledExceptionFilter@4
    cmp eax, codebreaker_unhandled
    je .ready
    mov [codebreaker_unhandled_before], eax
.ready:
    push dword 19930520h
    mov eax, esp
    push eax
    push 3
    push 1
    push dword 0E06D7363h
    call _RaiseException@16
    add esp, 12
    ret 8
)";

// (exception, record, registers, unused), the function's table in EAX. It comes back when the function does not catch.
constexpr std::string_view kFrameHandler = R"(    push ebp
    mov ebp, esp
    sub esp, 28
    push ebx
    push esi
    push edi
    cld
    mov edi, eax
    mov esi, [ebp+8]
    mov ebx, [ebp+12]
    test dword [esi+4], 6
    jz .search
    push -1
    push edi
    push ebx
    call codebreaker_unwind_to
    add esp, 12
    jmp .goes_on
.search:
    mov [ebp-4], edi
    xor eax, eax
    mov [ebp-8], eax
    mov [ebp-28], eax
    cmp dword [esi], 0E06D7363h
    jne .known
    cmp dword [esi+16], 3
    jne .known
    cmp dword [esi+20], 19930520h
    jne .known
    mov eax, [esi+28]
    test eax, eax
    jz .goes_on
    mov [ebp-8], eax
.known:
    mov eax, [edi+12]
    mov [ebp-12], eax
    mov esi, [edi+16]
.try:
    dec dword [ebp-12]
    js .goes_on
    mov eax, [ebx+8]
    cmp eax, [esi]
    jl .next_try
    cmp eax, [esi+4]
    jg .next_try
    cmp dword [ebp-8], 0
    jne .handlers
    cmp dword [ebp-28], 0
    jne .handlers
    inc dword [ebp-28]
    push dword [ebp+16]
    push dword [ebp+8]
    call codebreaker_translate
    pop eax
    pop eax
.handlers:
    mov eax, [esi+12]
    mov [ebp-16], eax
    mov edi, [esi+16]
.handler:
    dec dword [ebp-16]
    js .next_try
    xor edx, edx
    mov eax, [edi+4]
    test eax, eax
    jz .found
    cmp byte [eax+8], 0
    je .found
    mov ecx, [ebp-8]
    test ecx, ecx
    jz .next_handler
    mov ecx, [ecx+12]
    mov eax, [ecx]
    mov [ebp-20], eax
.type:
    dec dword [ebp-20]
    js .next_handler
    add ecx, 4
    mov [ebp-24], ecx
    mov edx, [ecx]
    push edx
    push edi
    push dword [ebp-8]
    call codebreaker_catches
    pop edx
    pop edx
    pop edx
    mov ecx, [ebp-24]
    test eax, eax
    jz .type
.found:
    push edx
    push edi
    push esi
    push dword [ebp-4]
    push ebx
    push dword [ebp+8]
    call codebreaker_catch
.next_handler:
    add edi, 16
    jmp .handler
.next_try:
    add esi, 20
    jmp .try
.goes_on:
    mov eax, 1
    pop edi
    pop esi
    pop ebx
    mov esp, ebp
    pop ebp
    ret
)";

// (exception, registers): the system's exception goes to the function that the thread has set with _set_se_translator, which may throw one of C++.
constexpr std::string_view kTranslate = R"(    mov eax, [codebreaker_translator_place]
    test eax, eax
    jz .done
    mov ecx, [esp+4]
    cmp dword [ecx], 0E06D7363h
    je .done
    dec eax
    push eax
    call _TlsGetValue@4
    test eax, eax
    jz .done
    mov ecx, [esp+4]
    push dword [esp+8]
    push ecx
    mov edx, esp
    push edx
    push dword [ecx]
    call eax
    add esp, 16
.done:
    ret
)";

// The place of the thread's own word is one more than the system's number for it, 0 while there is none; only one thread at a time looks for it.
constexpr std::string_view kSetTranslator = R"(    push ebx
.wait:
    mov eax, 1
    xchg eax, [codebreaker_translator_lock]
    test eax, eax
    jz .alone
    push 0
    call _Sleep@4
    jmp .wait
.alone:
    mov ebx, [codebreaker_translator_place]
    test ebx, ebx
    jnz .there
    call _TlsAlloc@0
    lea ebx, [eax+1]
    mov [codebreaker_translator_place], ebx
.there:
    mov dword [codebreaker_translator_lock], 0
    xor eax, eax
    dec ebx
    js .done
    push ebx
    call _TlsGetValue@4
    push eax
    push dword [esp+12]
    push ebx
    call _TlsSetValue@8
    pop eax
.done:
    pop ebx
    ret
)";

// (what is thrown, a handler, a type it is caught as) -> whether the handler takes it. const and volatile may be added, not lost.
constexpr std::string_view kCatches = R"(    push esi
    push edi
    mov ecx, [esp+20]
    mov edx, [esp+16]
    mov esi, [ecx+4]
    mov edi, [edx+4]
    cmp esi, edi
    je .same
.letter:
    mov al, [esi+8]
    cmp al, [edi+8]
    jne .no
    inc esi
    inc edi
    test al, al
    jnz .letter
.same:
    mov eax, [edx]
    test byte [ecx], 2
    jz .by_value
    test al, 8
    jz .no
.by_value:
    mov ecx, [esp+12]
    mov ecx, [ecx]
    and ecx, 3
    not eax
    test eax, ecx
    jnz .no
    mov eax, 1
    jmp .done
.no:
    xor eax, eax
.done:
    pop edi
    pop esi
    ret
)";

// An object in EAX, a type it is caught as in ECX -> that part of it in EAX. ECX and EDX stay.
constexpr std::string_view kPart = R"(    push edx
    push esi
    mov esi, eax
    add eax, [ecx+8]
    mov edx, [ecx+12]
    test edx, edx
    js .done
    add eax, edx
    mov esi, [esi+edx]
    mov edx, [ecx+16]
    add eax, [esi+edx]
.done:
    pop esi
    pop edx
    ret
)";

// (exception, record, the function's table, the try, its handler, the type it is caught as or 0): the handler's variable is made, everything from the
// throw to the try is left, the handler runs, and the function goes on where that says. It does not come back.
// (A try inside a handler of the same function: that handler goes on afterwards, so its record is where the leaving ends.)
constexpr std::string_view kCatch = R"(    push ebp
    mov ebp, esp
    sub esp, 36
    mov esi, [ebp+8]
    mov ebx, [ebp+12]
    mov edi, [ebp+24]
    mov ecx, [ebp+28]
    test ecx, ecx
    jz .made
    mov edx, [edi+8]
    test edx, edx
    jz .made
    lea edx, [ebx+edx+12]
    mov eax, [esi+24]
    test byte [edi], 8
    jnz .reference
    test byte [ecx], 1
    jnz .simple
    call codebreaker_part
    cmp dword [ecx+24], 0
    jne .constructor
    call .bytes
    jmp .made
.reference:
    call codebreaker_part
    mov [edx], eax
    jmp .made
.simple:
    call .bytes
    cmp dword [ecx+20], 4
    jne .made
    mov eax, [edx]
    test eax, eax
    jz .made
    call codebreaker_part
    mov [edx], eax
    jmp .made
.bytes:
    push ecx
    push esi
    push edi
    mov esi, eax
    mov edi, edx
    mov ecx, [ecx+20]
    rep movsb
    pop edi
    pop esi
    pop ecx
    ret
.constructor:
    push dword codebreaker_nothing_thrown
    push dword [fs:0]
    mov [fs:0], esp
    test byte [ecx], 4
    jz .without_bases
    push 1
.without_bases:
    push eax
    mov eax, [ecx+24]
    mov ecx, edx
    call eax
    pop dword [fs:0]
    add esp, 4
.made:
    mov edx, [ebp+20]
    mov edx, [edx]
    mov ecx, [fs:0]
.newest:
    cmp ecx, ebx
    je .leave
    cmp dword [ecx+4], codebreaker_caught
    jne .older
    cmp [ecx+20], ebx
    jne .older
    mov eax, [ecx+28]
    cmp edx, [eax+4]
    jle .older
    cmp edx, [eax+8]
    jle .leave
.older:
    mov ecx, [ecx]
    jmp .newest
.leave:
    push ebp
    push 0
    push dword [ebp+8]
    push dword .back
    push ecx
    call _RtlUnwind@16
.back:
    pop ebp
    cld
    mov ebx, [ebp+12]
    mov esi, [ebp+20]
    push dword [esi]
    push dword [ebp+16]
    push ebx
    call codebreaker_unwind_to
    add esp, 12
    mov eax, [esi+4]
    inc eax
    mov [ebx+8], eax
    mov esi, [ebp+8]
    mov [ebp-20], esi
    xor eax, eax
    xor ecx, ecx
    cmp dword [esi], 0E06D7363h
    jne .known
    cmp dword [esi+16], 3
    jne .known
    cmp dword [esi+20], 19930520h
    jne .known
    mov eax, [esi+24]
    mov ecx, [esi+28]
.known:
    mov [ebp-28], eax
    mov [ebp-24], ecx
    mov dword [ebp-32], codebreaker_caught
    mov [ebp-16], ebx
    mov eax, [ebp+16]
    mov [ebp-12], eax
    mov eax, [ebp+20]
    mov [ebp-8], eax
    mov eax, [ebx-4]
    mov [ebp-4], eax
    mov eax, [fs:0]
    mov [ebp-36], eax
    lea eax, [ebp-36]
    mov [fs:0], eax
    mov eax, [ebp+24]
    mov eax, [eax+12]
    push ebp
    lea ebp, [ebx+12]
    call eax
    pop ebp
    mov ebx, [ebp+12]
    mov ecx, [ebp-4]
    mov [ebx-4], ecx
    mov esi, eax
    mov eax, [ebp-36]
    mov [fs:0], eax
    push dword [ebp-24]
    push dword [ebp-28]
    push eax
    call codebreaker_destroy_thrown
    lea ebp, [ebx+12]
    mov esp, [ebx-4]
    jmp esi
)";

// (record, the function's table, a state): the objects of the states up to this one are destroyed, the newest first.
constexpr std::string_view kUnwindTo = R"(    push ebx
    push esi
    push edi
    mov ebx, [esp+16]
    mov esi, [esp+20]
    mov edi, [esp+24]
    mov esi, [esi+8]
    push dword codebreaker_nothing_thrown
    push dword [fs:0]
    mov [fs:0], esp
.next:
    mov eax, [ebx+8]
    cmp eax, edi
    je .done
    cmp eax, -1
    je .done
    lea ecx, [esi+eax*8]
    mov eax, [ecx]
    mov [ebx+8], eax
    mov eax, [ecx+4]
    test eax, eax
    jz .next
    push ebx
    push esi
    push edi
    push ebp
    lea ebp, [ebx+12]
    call eax
    pop ebp
    pop edi
    pop esi
    pop ebx
    jmp .next
.done:
    pop dword [fs:0]
    add esp, 4
    pop edi
    pop esi
    pop ebx
    ret
)";

// (a record of the system's list, object, what is thrown): the object is destroyed, unless a handler further out still has it.
constexpr std::string_view kDestroyThrown = R"(    mov ecx, [esp+12]
    test ecx, ecx
    jz .done
    mov ecx, [ecx+4]
    test ecx, ecx
    jz .done
    mov eax, [esp+4]
.next:
    cmp eax, -1
    je .last
    cmp dword [eax+4], codebreaker_caught
    jne .other
    mov edx, [eax+8]
    cmp edx, [esp+8]
    je .done
.other:
    mov eax, [eax]
    jmp .next
.last:
    mov eax, ecx
    mov ecx, [esp+8]
    push dword codebreaker_nothing_thrown
    push dword [fs:0]
    mov [fs:0], esp
    call eax
    pop dword [fs:0]
    add esp, 4
.done:
    ret
)";

// The system's handler for the record of a running handler: something leaves it. Its own objects go first, then what it had caught, unless that is what
// leaves.
constexpr std::string_view kCaught = R"(    mov ecx, [esp+4]
    test dword [ecx+4], 6
    jz .done
    push ebx
    mov ebx, [esp+12]
    mov ecx, [ebx+24]
    mov eax, [ebx+28]
    mov eax, [eax+4]
    mov edx, [ecx+8]
    push dword [edx+eax*8+8]
    push ecx
    push dword [ebx+20]
    call codebreaker_unwind_to
    add esp, 12
    mov eax, [ebx+20]
    mov ecx, [ebx+32]
    mov [eax-4], ecx
    mov ecx, [esp+8]
    cmp dword [ecx], 0E06D7363h
    jne .gone
    mov eax, [ecx+24]
    cmp eax, [ebx+8]
    je .left
.gone:
    push dword [ebx+12]
    push dword [ebx+8]
    push dword [ebx]
    call codebreaker_destroy_thrown
    add esp, 12
.left:
    pop ebx
.done:
    mov eax, 1
    ret
)";

// The system's handler while objects are destroyed or copied for an exception: another one of C++ that leaves this ends the program.
constexpr std::string_view kNothingThrown = R"(    mov ecx, [esp+4]
    test dword [ecx+4], 6
    jnz .done
    cmp dword [ecx], 0E06D7363h
    jne .done
    call ?terminate@@YAXXZ
.done:
    mov eax, 1
    ret
)";

// What the system asks last, (the exception and the registers): one of C++ ends the program, for others it is as it was before.
constexpr std::string_view kUnhandled = R"(    mov eax, [esp+4]
    mov eax, [eax]
    cmp dword [eax], 0E06D7363h
    jne .other
    call ?terminate@@YAXXZ
.other:
    mov eax, [codebreaker_unhandled_before]
    test eax, eax
    jz .none
    jmp eax
.none:
    ret 4
)";

// What setjmp keeps (the library's headers say so): 0 EBP, 4 EBX, 8 EDI, 12 ESI, 16 ESP, 20 where it was called, 24 the first of the system's records,
// 28 the state of the function that one is of, 32 a mark, 36 what leaves that function's states, 40 more for it. The last three with _setjmp3 alone.
constexpr std::string_view kSetJump = R"(    mov edx, [esp+4]
    mov dword [edx+32], 0
    mov ecx, [fs:0]
    mov eax, -1
    cmp ecx, eax
    je .keep
    mov eax, [ecx+12]
.keep:
    mov [edx+28], eax
    jmp codebreaker_keep_place
)";
// (the buffer, how many more, what leaves the states, the state, more for it)
constexpr std::string_view kSetJump3 = R"(    mov edx, [esp+4]
    mov dword [edx+32], 56433230h
    xor eax, eax
    mov [edx+36], eax
    dec eax
    mov [edx+28], eax
    mov ecx, [esp+8]
    test ecx, ecx
    jz .keep
    mov eax, [esp+12]
    mov [edx+36], eax
    dec ecx
    jz .keep
    mov eax, [esp+16]
    mov [edx+28], eax
.more:
    dec ecx
    jz .keep
    cmp ecx, 6
    ja .more
    mov eax, [esp+16+ecx*4]
    mov [edx+36+ecx*4], eax
    jmp .more
.keep:
    jmp codebreaker_keep_place
)";
constexpr std::string_view kKeepPlace = R"(    mov [edx], ebp
    mov [edx+4], ebx
    mov [edx+8], edi
    mov [edx+12], esi
    mov [edx+16], esp
    mov eax, [esp]
    mov [edx+20], eax
    mov eax, [fs:0]
    mov [edx+24], eax
    xor eax, eax
    ret
)";
constexpr std::string_view kLongJump = R"(    mov ebx, [esp+4]
    mov edi, [esp+8]
    mov esi, [ebx+24]
    cmp esi, [fs:0]
    je .left
    push esi
    call __global_unwind2
    pop eax
.left:
    cmp esi, -1
    je .goes
    cmp dword [ebx+32], 56433230h
    jne .old
    mov eax, [ebx+36]
    test eax, eax
    jz .goes
    push ebx
    call eax
    jmp .goes
.old:
    push dword [ebx+28]
    push esi
    call __local_unwind2
    add esp, 8
.goes:
    mov eax, edi
    cmp eax, 1
    adc eax, 0
    mov edx, ebx
    mov ebp, [edx]
    mov ebx, [edx+4]
    mov edi, [edx+8]
    mov esi, [edx+12]
    mov esp, [edx+16]
    pop ecx
    jmp [edx+20]
)";
constexpr std::string_view kLeaveTries = R"(    mov eax, [esp+4]
    push dword [eax+28]
    push dword [eax+24]
    call __local_unwind2
    add esp, 8
    ret 4
)";
// (setjmp in a handler finds the record of that, not the function's)
constexpr std::string_view kLeaveStates = R"(    mov eax, [esp+4]
    mov ecx, [eax+24]
    cmp dword [ecx+4], codebreaker_caught
    jne .function
    mov ecx, [ecx+20]
.function:
    push dword [eax+28]
    push dword [eax+40]
    push ecx
    call codebreaker_unwind_to
    add esp, 12
    ret 4
)";

// Arrays of objects, with a record of ours in the system's list: 0 the one before, 4 codebreaker_in_array, 8 the array, 12 the size of an object, 16 how
// many there are to be destroyed, 20 what destroys one. (array, size, how many, what makes one, what destroys one)
constexpr std::string_view kMakeArray = R"(    push ebp
    mov ebp, esp
    push dword [ebp+24]
    push 0
    push dword [ebp+12]
    push dword [ebp+8]
    push dword codebreaker_in_array
    push dword [fs:0]
    mov [fs:0], esp
    push ebx
    push esi
    mov esi, [ebp+8]
    mov ebx, [ebp+16]
.next:
    dec ebx
    js .done
    mov ecx, esi
    call dword [ebp+20]
    inc dword [ebp-8]
    add esi, [ebp+12]
    jmp .next
.done:
    pop esi
    pop ebx
    pop dword [fs:0]
    mov esp, ebp
    pop ebp
    ret 20
)";
// (array, size, how many, what destroys one)
constexpr std::string_view kDestroyArray = R"(    push ebp
    mov ebp, esp
    push dword [ebp+20]
    push dword [ebp+16]
    push dword [ebp+12]
    push dword [ebp+8]
    push dword codebreaker_in_array
    push dword [fs:0]
    mov [fs:0], esp
    push esp
    call codebreaker_destroy_left
    pop eax
    pop dword [fs:0]
    mov esp, ebp
    pop ebp
    ret 16
)";
constexpr std::string_view kDestroyLeft = R"(    push ebx
    mov ebx, [esp+8]
    cmp dword [ebx+20], 0
    je .done
.next:
    cmp dword [ebx+16], 0
    jle .done
    dec dword [ebx+16]
    mov ecx, [ebx+16]
    imul ecx, [ebx+12]
    add ecx, [ebx+8]
    call dword [ebx+20]
    jmp .next
.done:
    pop ebx
    ret
)";
constexpr std::string_view kInArray = R"(    mov eax, [esp+4]
    test dword [eax+4], 6
    jz .done
    mov eax, [esp+8]
    push dword codebreaker_nothing_thrown
    push dword [fs:0]
    mov [fs:0], esp
    push eax
    call codebreaker_destroy_left
    pop eax
    pop dword [fs:0]
    pop eax
.done:
    mov eax, 1
    ret
)";

constexpr std::string_view kTerminate = R"(    mov eax, [codebreaker_on_terminate]
    test eax, eax
    jz .end
    call eax
.end:
    push 3
    call _ExitProcess@4
)";

constexpr std::string_view kUnexpected = R"(    mov eax, [codebreaker_on_unexpected]
    test eax, eax
    jz .end
    call eax
.end:
    call ?terminate@@YAXXZ
)";

constexpr std::string_view kSetUnexpected = R"(    mov eax, [esp+4]
    xchg eax, [codebreaker_on_unexpected]
    ret
)";

constexpr std::string_view kSetTerminate = R"(    mov eax, [esp+4]
    xchg eax, [codebreaker_on_terminate]
    ret
)";

}  // namespace

std::vector<Routine> exception_routines() {
    std::vector<Routine> out;
    const auto add = [&](std::string_view name, std::string_view code, std::vector<std::string_view> calls = {}, bool is_data = false) {
        out.push_back({name, std::move(calls), std::string(code), is_data, {}});
    };
    add("__CxxThrowException@8", kThrow, {"codebreaker_caught", "codebreaker_unhandled", "codebreaker_unhandled_before", "?terminate@@YAXXZ", "_RaiseException@16", "_SetUnhandledExceptionFilter@4"});
    add("___CxxFrameHandler", kFrameHandler, {"codebreaker_catches", "codebreaker_catch", "codebreaker_unwind_to", "codebreaker_translate"});
    add("__setjmp", kSetJump, {"codebreaker_keep_place"});
    add("__setjmp3", kSetJump3, {"codebreaker_keep_place"});
    add("codebreaker_keep_place", kKeepPlace);
    add("_longjmp", kLongJump, {"__global_unwind2", "__local_unwind2"});
    add("__seh_longjmp_unwind@4", kLeaveTries, {"__local_unwind2"});
    add("___CxxLongjmpUnwind@4", kLeaveStates, {"codebreaker_caught", "codebreaker_unwind_to"});
    add("??_L@YGXPAXIHP6EX0@Z1@Z", kMakeArray, {"codebreaker_in_array"});
    add("??_M@YGXPAXIHP6EX0@Z@Z", kDestroyArray, {"codebreaker_in_array", "codebreaker_destroy_left"});
    add("codebreaker_in_array", kInArray, {"codebreaker_nothing_thrown", "codebreaker_destroy_left"});
    add("codebreaker_destroy_left", kDestroyLeft);
    add("codebreaker_translate", kTranslate, {"codebreaker_translator_place", "_TlsGetValue@4"});
    add("?_set_se_translator@@YAP6AXIPAU_EXCEPTION_POINTERS@@@ZP6AXI0@Z@Z", kSetTranslator,
        {"codebreaker_translator_place", "codebreaker_translator_lock", "_Sleep@4", "_TlsAlloc@0", "_TlsGetValue@4", "_TlsSetValue@8"});
    add("codebreaker_translator_place", "    dd 0\n", {}, true);
    add("codebreaker_translator_lock", "    dd 0\n", {}, true);
    add("codebreaker_catches", kCatches);
    add("codebreaker_part", kPart);
    add("codebreaker_catch", kCatch, {"codebreaker_part", "codebreaker_unwind_to", "codebreaker_caught", "codebreaker_nothing_thrown", "codebreaker_destroy_thrown", "_RtlUnwind@16"});
    add("codebreaker_unwind_to", kUnwindTo, {"codebreaker_nothing_thrown"});
    add("codebreaker_destroy_thrown", kDestroyThrown, {"codebreaker_caught", "codebreaker_nothing_thrown"});
    add("codebreaker_caught", kCaught, {"codebreaker_destroy_thrown", "codebreaker_unwind_to"});
    add("codebreaker_nothing_thrown", kNothingThrown, {"?terminate@@YAXXZ"});
    add("codebreaker_unhandled", kUnhandled, {"codebreaker_unhandled_before", "?terminate@@YAXXZ"});
    add("codebreaker_unhandled_before", "    dd 0\n", {}, true);
    add("?terminate@@YAXXZ", kTerminate, {"codebreaker_on_terminate", "_ExitProcess@4"});
    add("?set_terminate@@YAP6AXXZP6AXXZ@Z", kSetTerminate, {"codebreaker_on_terminate"});
    add("?unexpected@@YAXXZ", kUnexpected, {"codebreaker_on_unexpected", "?terminate@@YAXXZ"});
    add("?set_unexpected@@YAP6AXXZP6AXXZ@Z", kSetUnexpected, {"codebreaker_on_unexpected"});
    add("codebreaker_on_unexpected", "    dd 0\n", {}, true);
    add("codebreaker_on_terminate", "    dd 0\n", {}, true);
    return out;
}

}  // namespace cb::build::library_routines32
