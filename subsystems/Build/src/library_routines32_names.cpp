// type_info::name: the type in C++'s words, read from the name that the linker knows it by (.?AVA@n@@ is class n::A). It gives the words of Visual C++ 4.0's library.
#include <string>
#include <string_view>
#include <vector>

#include "library_routines32_parts.hpp"

namespace cb::build::library_routines32 {

namespace {

// The words are made once and stay with the type, where Microsoft's library has them too (at 4). ESI is where the name is read and EDI where the next text is put, in
// a block that EBX leads to: 0 where it ends, 4 the stack to go back to when the name is none we know (then it is given as it stands), 8 and 52 the names and the
// parameters that a digit stands for, up to ten of each with their number before them. A text once made stays in the block; the parts give its address in EAX.
//
// A type is written around what it belongs to, from the inside: `.type` is given the qualifiers that stand behind its name and the text behind those, `*` or
// `(__cdecl*)(int)`. (0: nothing. An object given back has one more blank behind it in Microsoft's words, qualified or not: then its qualifiers end in a blank or are an empty text.)
constexpr std::string_view kName = R"(    mov eax, [ecx+4]
    test eax, eax
    jz .make
    ret
.make:
    push ebp
    push ebx
    push esi
    push edi
    push ecx
    push 10000h
    push 0
    call _GetProcessHeap@0
    push eax
    call _HeapAlloc@12
    mov ecx, [esp]
    test eax, eax
    jz .as_it_is
    mov ebx, eax
    add eax, 0FFF0h
    mov [ebx], eax
    mov [ebx+4], esp
    mov dword [ebx+8], 0
    mov dword [ebx+52], 0
    lea edi, [ebx+96]
    lea esi, [ecx+9]
    cmp byte [esi], '?'
    jne .whole
    add esi, 2
.whole:
    push 0
    push 0
    call .type
    cmp byte [esi], 0
    jne .fail
    mov esi, eax
    xor ecx, ecx
.measure:
    inc ecx
    cmp byte [esi+ecx-1], 0
    jne .measure
    push ecx
    push ecx
    push 0
    call _GetProcessHeap@0
    push eax
    call _HeapAlloc@12
    pop ecx
    test eax, eax
    jz .fail
    mov edi, eax
    rep movsb
    mov ecx, [esp]
    mov [ecx+4], eax
    push eax
    call .release
    pop eax
.out:
    pop ecx
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret
.fail:
    mov esp, [ebx+4]
    call .release
    mov ecx, [esp]
.as_it_is:
    lea eax, [ecx+9]
    jmp .out
.release:
    push ebx
    push 0
    call _GetProcessHeap@0
    push eax
    call _HeapFree@12
    ret

; One letter, a text, a text behind a blank. ECX and EDX stay.
.end:
    xor al, al
.put:
    cmp edi, [ebx]
    jae .fail
    stosb
    ret
.behind_blank:
    test eax, eax
    jz .put_all
    push eax
    mov al, ' '
    call .put
    pop eax
.text:
    test eax, eax
    jz .put_all
    push esi
    mov esi, eax
.letter:
    lodsb
    test al, al
    jz .put_text
    call .put
    jmp .letter
.put_text:
    pop esi
.put_all:
    ret

; (qualifiers, what stands behind)
.type:
    push ebp
    mov ebp, esp
    sub esp, 16
    lodsb
.typed:
    cmp al, '?'
    je .object
    cmp al, '$'
    je .without_pointer
    cmp al, '_'
    je .longer
    cmp al, 'C'
    jb .reference
    cmp al, 'P'
    jb .plain
    cmp al, 'S'
    jbe .pointer
    cmp al, 'W'
    jbe .class
.plain:
    mov edx, .plain_types
    mov ah, al
.look:
    mov al, [edx]
    inc edx
    test al, al
    jz .fail
    cmp al, ah
    je .found
.pass:
    inc edx
    cmp byte [edx-1], 0
    jne .pass
    jmp .look
.found:
    mov eax, edx
.named:
    mov [ebp-4], edi
    call .text
    mov eax, [ebp+8]
    call .behind_blank
    mov eax, [ebp+12]
    call .behind_blank
    call .end
    mov eax, [ebp-4]
    jmp .type_done
.through:
    push eax
    push dword [ebp-8]
    call .type
.type_done:
    mov esp, ebp
    pop ebp
    ret 8

.object:
    lodsb
    call .qualifiers
    mov [ebp-8], edi
    test eax, eax
    jz .is_plain
    call .text
    mov al, ' '
    call .put
.is_plain:
    call .end
    mov eax, [ebp+12]
    jmp .through
.longer:
    lodsb
    mov edx, .int64
    cmp al, 'J'
    je .found
    mov edx, .unsigned_int64
    cmp al, 'K'
    je .found
    jmp .fail
.class:
    mov edx, .union
    cmp al, 'T'
    je .has_kind
    mov edx, .struct
    cmp al, 'U'
    je .has_kind
    mov edx, .class_word
    cmp al, 'V'
    je .has_kind
    mov edx, .enum
    lodsb
    cmp al, '0'
    jb .fail
    cmp al, '7'
    ja .fail
.has_kind:
    mov [ebp-8], edx
    call .scope
    mov [ebp-12], eax
    mov [ebp-4], edi
    mov eax, [ebp-8]
    call .text
    mov eax, [ebp-12]
    call .text
    call .end
    mov eax, [ebp-4]
    jmp .named

; 4: * or &, 8: the qualifiers of what it leads to, or the word behind a method's parameters, 12: a class.
; Its own qualifiers do not count when something in front has said them.
.reference:
    cmp al, 'A'
    jb .fail
    mov dword [ebp-4], .and
    call .qualifiers
    test eax, eax
    jz .has_own
    mov eax, .volatile
    jmp .has_own
.pointer:
    mov dword [ebp-4], .star
    sub al, 'P'-'A'
    call .qualifiers
.has_own:
    cmp dword [ebp+8], 0
    jne .is_said
    mov [ebp+8], eax
.is_said:
    lodsb
    mov dword [ebp-8], 0
    mov dword [ebp-12], 0
    cmp al, '6'
    je .to_function
    cmp al, '8'
    je .to_method
    cmp al, 'Q'
    jae .to_member
    call .qualifiers
    mov [ebp-8], eax
    mov [ebp-12], edi
    call .pointer_itself
    mov eax, [ebp-12]
    cmp byte [esi], 'Y'
    jne .through
    inc esi
    call .dimensions
    mov [ebp-4], eax
    mov [ebp-16], edi
    mov al, '('
    call .put
    mov eax, [ebp-12]
    call .text
    mov al, ')'
    call .put
    mov eax, [ebp-4]
    call .text
    call .end
    mov eax, [ebp-16]
    jmp .through
.to_member:
    sub al, 'Q'-'A'
    call .qualifiers
    mov [ebp-8], eax
    call .scope
    mov [ebp-16], edi
    call .text
    mov eax, .of
    call .text
    call .pointer_itself
    mov eax, [ebp-16]
    jmp .through
.pointer_itself:
    mov eax, [ebp-4]
    call .text
    mov eax, [ebp+8]
    call .behind_blank
    mov eax, [ebp+12]
    call .behind_blank
    jmp .end
.to_method:
    call .scope
    mov [ebp-12], eax
    lodsb
    call .qualifiers
    mov [ebp-8], eax
.to_function:
    call .convention
    mov edx, eax
    mov [ebp-16], edi
    mov al, '('
    call .put
    mov eax, edx
    call .text
    mov eax, [ebp-12]
    test eax, eax
    jz .has_class
    call .behind_blank
    mov eax, .of
    call .text
.has_class:
    mov eax, [ebp-4]
    call .text
    mov eax, [ebp+8]
    test eax, eax
    jz .no_own
    call .text
    mov eax, [ebp+12]
    call .behind_blank
    jmp .has_inner
.no_own:
    mov eax, [ebp+12]
    call .text
.has_inner:
    mov al, ')'
    call .put
    call .end
    push dword [ebp-8]
    push dword [ebp-16]
    call .function
    jmp .type_done

; An array or a function itself, not by a pointer.
.without_pointer:
    lodsb
    cmp al, '$'
    jne .fail
    lodsb
    cmp al, 'A'
    je .plain_function
    cmp al, 'B'
    jne .fail
    lodsb
    cmp al, 'Y'
    jne .fail
    call .dimensions
    mov [ebp+12], eax
    lodsb
    cmp al, 'Q'
    jne .typed
    mov al, 'P'
    jmp .typed
.plain_function:
    lodsb
    cmp al, '6'
    jne .fail
    call .convention
    push 0
    push eax
    call .function
    jmp .type_done

; (what stands before the parameters, what behind them). What it gives back is read first and written last: twice, the second time around the rest.
.function:
    push ebp
    mov ebp, esp
    sub esp, 28
    mov [ebp-4], esi
    mov eax, [ebx+8]
    mov [ebp-8], eax
    mov eax, [ebx+52]
    mov [ebp-12], eax
    push 0
    push 0
    call .type
    call .parameters
    mov [ebp-16], eax
    lodsb
    cmp al, 'Z'
    jne .fail
    mov [ebp-20], esi
    mov eax, [ebx+8]
    mov [ebp-24], eax
    mov eax, [ebx+52]
    mov [ebp-28], eax
    mov esi, [ebp-4]
    mov eax, [ebp-8]
    mov [ebx+8], eax
    mov eax, [ebp-12]
    mov [ebx+52], eax
    push edi
    mov eax, [ebp+8]
    call .text
    mov al, '('
    call .put
    mov eax, [ebp-16]
    call .text
    mov al, ')'
    call .put
    mov eax, [ebp+12]
    call .text
    call .end
    push 0
    call .type
    mov esi, [ebp-20]
    mov edx, [ebp-24]
    mov [ebx+8], edx
    mov edx, [ebp-28]
    mov [ebx+52], edx
    mov esp, ebp
    pop ebp
    ret 8

.parameters:
    mov eax, .void
    cmp byte [esi], 'X'
    jne .some
    inc esi
    ret
.some:
    push ebp
    mov ebp, esp
    push 0
.parameter:
    lodsb
    cmp al, '@'
    je .parameters_done
    cmp al, 'Z'
    je .and_more
    cmp al, '9'
    ja .new
    movzx eax, al
    sub eax, '0'
    jb .fail
    cmp eax, [ebx+52]
    jae .fail
    mov eax, [ebx+eax*4+56]
    jmp .has_parameter
.new:
    dec esi
    push esi
    push 0
    push 0
    call .type
    pop edx
    inc edx
    cmp edx, esi
    je .has_parameter
    mov ecx, [ebx+52]
    cmp ecx, 10
    jae .has_parameter
    mov [ebx+ecx*4+56], eax
    inc dword [ebx+52]
.has_parameter:
    mov edx, [ebp-4]
    call .listed
    mov [ebp-4], eax
    jmp .parameter
.and_more:
    mov eax, .more
    mov edx, [ebp-4]
    call .listed
    jmp .parameters_end
.parameters_done:
    mov eax, [ebp-4]
.parameters_end:
    mov esp, ebp
    pop ebp
    ret

; The text EAX behind the list EDX.
.listed:
    push edi
    push eax
    mov eax, edx
    test eax, eax
    jz .first
    call .text
    mov al, ','
    call .put
.first:
    pop eax
    call .text
    call .end
    pop eax
    ret

; A to D.
.qualifiers:
    sub al, 'A'
    jb .fail
    jz .none
    cmp al, 3
    ja .fail
    je .both
    cmp al, 2
    je .only_volatile
    mov eax, .const
    ret
.only_volatile:
    mov eax, .volatile
    ret
.both:
    mov eax, .const_volatile
    ret
.none:
    xor eax, eax
    ret

; A to J, two letters for each.
.convention:
    lodsb
    sub al, 'A'
    jb .fail
    cmp al, 9
    ja .fail
    movzx eax, al
    shr eax, 1
    mov eax, [eax*4+.conventions]
    ret

; The parts of a name, the innermost first, up to an @.
.scope:
    push 0
.scope_part:
    cmp byte [esi], '@'
    je .scope_done
    cmp byte [esi], '?'
    jne .in_scope
    mov al, [esi+1]
    sub al, '0'
    cmp al, 9
    jbe .in_function
.in_scope:
    call .part
    pop edx
    push edi
    call .text
    mov eax, edx
    test eax, eax
    jz .has_outer
    push edx
    mov eax, .of
    call .text
    pop eax
    call .text
.has_outer:
    call .end
    jmp .scope_part
.scope_done:
    inc esi
    pop eax
    test eax, eax
    jz .fail
    ret

; A class inside a function (A@?1??f@@YAXXZ@): the function is not told. Its name ends in @@, and all of it in Z@ or, of C, in 9@.
.in_function:
    inc esi
    cmp byte [esi], 0
    je .fail
    cmp word [esi], '@@'
    jne .in_function
    inc esi
    cmp word [esi+1], '9@'
    jne .to_end
    inc esi
    jmp .function_done
.to_end:
    inc esi
    cmp byte [esi], 0
    je .fail
    cmp word [esi], 'Z@'
    jne .to_end
    cmp byte [esi+2], 'Z'
    je .to_end
.function_done:
    inc esi
    jmp .scope_done

.part:
    lodsb
    cmp al, '?'
    je .special
    cmp al, '9'
    ja .word
    sub al, '0'
    jb .fail
    movzx eax, al
    cmp eax, [ebx+8]
    jae .fail
    mov eax, [ebx+eax*4+12]
    ret
.word:
    dec esi
.new_word:
    push edi
.word_letter:
    lodsb
    test al, al
    jz .fail
    cmp al, '@'
    je .word_done
    call .put
    jmp .word_letter
.word_done:
    call .end
    pop eax
.keep:
    mov ecx, [ebx+8]
    cmp ecx, 10
    jae .is_kept
    mov [ebx+ecx*4+12], eax
    inc dword [ebx+8]
.is_kept:
    ret
.special:
    lodsb
    cmp al, '$'
    je .template
    cmp al, '%'
    je .without_name
    cmp al, 'A'
    jne .fail
.without_name:
    lodsb
    test al, al
    jz .fail
    cmp al, '@'
    jne .without_name
    mov eax, .anonymous
    jmp .keep

; Inside a template digits begin anew: what they stood for outside waits on the stack.
.template:
    push ebp
    mov ebp, esp
    sub esp, 8
    mov ecx, 22
.put_aside:
    push dword [ebx+ecx*4+4]
    dec ecx
    jnz .put_aside
    mov [ebx+8], ecx
    mov [ebx+52], ecx
    mov [ebp-8], ecx
    call .new_word
    mov [ebp-4], eax
.argument:
    cmp byte [esi], '@'
    je .arguments_done
    cmp word [esi], '$0'
    je .is_number
    push 0
    push 0
    call .type
    jmp .has_argument
.is_number:
    add esi, 2
    call .number
.has_argument:
    mov edx, [ebp-8]
    call .listed
    mov [ebp-8], eax
    jmp .argument
.arguments_done:
    inc esi
    mov edx, edi
    mov eax, [ebp-4]
    call .text
    mov al, '<'
    call .put
    mov eax, [ebp-8]
    call .text
    mov al, '>'
    call .put
    call .end
    xor ecx, ecx
.take_back:
    inc ecx
    pop dword [ebx+ecx*4+4]
    cmp ecx, 22
    jne .take_back
    mov eax, edx
    mov esp, ebp
    pop ebp
    jmp .keep

; [3][4]: how many, then each.
.dimensions:
    call .value
    mov ecx, eax
    push edi
.dimension:
    mov al, '['
    call .put
    push ecx
    call .value
    call .decimal
    pop ecx
    mov al, ']'
    call .put
    dec ecx
    jnz .dimension
    call .end
    pop eax
    ret
.number:
    push edi
    cmp byte [esi], '?'
    jne .is_above
    inc esi
    mov al, '-'
    call .put
.is_above:
    call .value
    call .decimal
    call .end
    pop eax
    ret
; A digit is one less than the number; else it is of base 16 in the letters A to P, up to an @.
.value:
    push edx
    xor edx, edx
    movzx eax, byte [esi]
    inc esi
    sub eax, '0'
    cmp eax, 9
    ja .of_letters
    inc eax
    pop edx
    ret
.of_letters:
    sub eax, 'A'-'0'
    cmp eax, 15
    ja .fail
    shl edx, 4
    or edx, eax
    movzx eax, byte [esi]
    inc esi
    sub eax, '0'
    cmp eax, '@'-'0'
    jne .of_letters
    mov eax, edx
    pop edx
    ret
.decimal:
    push edx
    push ebp
    mov ebp, 10
    xor ecx, ecx
.digit:
    xor edx, edx
    div ebp
    push edx
    inc ecx
    test eax, eax
    jnz .digit
.put_digit:
    pop eax
    add al, '0'
    call .put
    dec ecx
    jnz .put_digit
    pop ebp
    pop edx
    ret

.plain_types:
    db "Csigned char", 0, "Dchar", 0, "Eunsigned char", 0, "Fshort", 0, "Gunsigned short", 0, "Hint", 0, "Iunsigned int", 0
    db "Jlong", 0, "Kunsigned long", 0, "Mfloat", 0, "Ndouble", 0, "Olong double", 0, "X"
.void:
    db "void"
.nothing:
    db 0, 0
.int64:
    db "__int64", 0
.unsigned_int64:
    db "unsigned __int64", 0
.union:
    db "union ", 0
.struct:
    db "struct ", 0
.class_word:
    db "class ", 0
.enum:
    db "enum ", 0
.const:
    db "const", 0
.const_volatile:
    db "const "
.volatile:
    db "volatile", 0
.star:
    db "*", 0
.and:
    db "&", 0
.of:
    db "::", 0
.more:
    db "...", 0
.anonymous:
    db "`anonymous namespace'", 0
.cdecl:
    db "__cdecl", 0
.pascal:
    db "__pascal", 0
.thiscall:
    db "__thiscall", 0
.stdcall:
    db "__stdcall", 0
.fastcall:
    db "__fastcall", 0
    align 4
.conventions:
    dd .cdecl, .pascal, .thiscall, .stdcall, .fastcall
)";

}  // namespace

std::vector<Routine> name_routines() { return {{"?name@type_info@@QBEPBDXZ", {"_GetProcessHeap@0", "_HeapAlloc@12", "_HeapFree@12"}, std::string(kName), false, {}}}; }

}  // namespace cb::build::library_routines32
