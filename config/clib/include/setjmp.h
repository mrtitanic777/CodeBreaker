/* setjmp.h -- back to a place in a function that called this one. */
#ifndef _INC_SETJMP
#define _INC_SETJMP

#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef _LIB_16
typedef int jmp_buf[9];
#else
typedef int jmp_buf[16];
typedef struct {                        /* what is in it */
    unsigned long Ebp, Ebx, Edi, Esi, Esp, Eip;
    unsigned long Registration, TryLevel, Cookie, UnwindFunc, UnwindData[6];
} _JUMP_BUFFER;
#endif

#define setjmp _setjmp
int _LIB_CALL _setjmp(jmp_buf place);
void _LIB_CALL longjmp(jmp_buf place, int result);

#ifdef __cplusplus
}
#endif

#endif
