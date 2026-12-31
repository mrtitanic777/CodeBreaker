/* _global_unwind2: leaves the functions with a __try that were called since then */
#include "frames.h"
#include "win32.h"

API void SYSTEM RtlUnwind(void *frame, void *place, void *what, void *value);

#ifdef _MSC_VER
#pragma warning(disable : 4100)         /* the argument is in the instructions */
#endif

static void __cdecl unwind(struct frame *frame) { RtlUnwind(frame, 0, 0, 0); }

__declspec(naked) void __cdecl _global_unwind2(struct frame *frame) {
    __asm {
        push ebp
        mov ebp, esp
        push ebx                        ; (Windows does not keep them)
        push esi
        push edi
        push dword ptr [ebp + 8]
        call unwind
        add esp, 4
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
    }
}
