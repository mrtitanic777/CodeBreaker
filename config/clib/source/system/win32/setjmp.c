/* _setjmp _setjmp3: a place to come back to */
#include <setjmp.h>

#ifdef _MSC_VER
#pragma function(_setjmp)               /* (a compiler that knows it itself) */
#pragma warning(disable : 4035 4100)     /* the arguments and the result are in the instructions */
#endif

#undef setjmp
#define COOKIE 56433230h                /* "VC20": what follows it is there, too */

/* `count` words follow: what is to be called when the place is gone back to, the innermost __try, and more for the former. */
__declspec(naked) int __cdecl _setjmp3(jmp_buf place, int count, ...) {
    __asm {
        mov edx, [esp + 4]
        mov [edx], ebp
        mov [edx + 4], ebx
        mov [edx + 8], edi
        mov [edx + 12], esi
        mov [edx + 16], esp
        mov eax, [esp]                  ; where it was called
        mov [edx + 20], eax
        mov eax, fs:[0]                 ; the innermost function with a __try
        mov [edx + 24], eax
        mov dword ptr [edx + 32], COOKIE
        mov dword ptr [edx + 28], -1
        mov dword ptr [edx + 36], 0
        mov ecx, [esp + 8]
        test ecx, ecx
        jz done
        mov eax, [esp + 12]
        mov [edx + 36], eax
        dec ecx
        jz done
        mov eax, [esp + 16]
        mov [edx + 28], eax
        push esi
        push edi
        lea esi, [esp + 28]
        lea edi, [edx + 40]
        dec ecx
        cmp ecx, 6
        jbe few
        mov ecx, 6
    few:
        rep movsd
        pop edi
        pop esi
    done:
        xor eax, eax
        ret
    }
}

__declspec(naked) int __cdecl _setjmp(jmp_buf place) {
    __asm {
        push 0
        push dword ptr [esp + 8]
        call _setjmp3
        add esp, 8
        mov edx, [esp + 4]              ; (that was called from here: what differs is where, and the stack)
        mov [edx + 16], esp
        mov ecx, [esp]
        mov [edx + 20], ecx
        ret
    }
}
