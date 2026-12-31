/* longjmp: back to a place */
#include <setjmp.h>
#include "frames.h"

#define COOKIE 0x56433230UL             /* (setjmp.c) */
typedef void(__stdcall *LEAVE)(int *place);

/* Leaves the functions with a __try that were called since then, and the __try blocks of the function itself that it entered since then. */
static void __cdecl leave_until(int *place) {
    const _JUMP_BUFFER *const to = (const _JUMP_BUFFER *)place;
    void *first;
    __asm {
        mov eax, fs:[0]
        mov first, eax
    }
    if ((unsigned long)first != to->Registration) _global_unwind2((struct frame *)to->Registration);
    if (to->Cookie == COOKIE && to->UnwindFunc != 0) (*(LEAVE)to->UnwindFunc)(place);
}

#ifdef _MSC_VER
#pragma warning(disable : 4100)         /* the arguments are in the instructions */
#endif

__declspec(naked) void __cdecl longjmp(jmp_buf place, int result) {
    __asm {
        push ebp
        mov ebp, esp
        push dword ptr [ebp + 8]
        call leave_until
        mov edx, [ebp + 8]
        mov eax, [ebp + 12]
        cmp eax, 1
        adc eax, 0                      ; (never 0)
        mov ebp, [edx]
        mov ebx, [edx + 4]
        mov edi, [edx + 8]
        mov esi, [edx + 12]
        mov esp, [edx + 16]
        add esp, 4
        jmp dword ptr [edx + 20]
    }
}
