/* longjmp: back to a place */
#include <setjmp.h>
#include "win32.h"

#ifdef _MSC_VER
#pragma warning(disable : 4035 4100)     /* the arguments and the result are in the instructions */
#endif

API void SYSTEM RtlUnwind(void *frame, void *place, void *record, void *value);

/* Leaves the functions with a __try that were called since then. */
static void __cdecl leave_until(void *frame) { RtlUnwind(frame, 0, 0, 0); }

__declspec(naked) void __cdecl longjmp(jmp_buf place, int result) {
    __asm {
        push ebp
        mov ebp, esp
        mov edx, [ebp + 8]
        mov eax, [edx + 24]
        cmp eax, fs:[0]
        je here
        push eax
        call leave_until
    here:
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
