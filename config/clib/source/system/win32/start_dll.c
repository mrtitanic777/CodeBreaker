/* _DllMainCRTStartup@12 _CRT_INIT@12: the start and the end of a DLL */
#include <stdlib.h>
#include "win32.h"

#ifdef _MSC_VER
#pragma warning(disable : 4100)         /* not every argument is of use */
#endif

#define LEFT 0                          /* what Windows calls for */
#define TAKEN 1
#define THREAD_ENDS 3

BOOL __stdcall DllMain(HANDLE dll, DWORD why, void *with_program);

static int users;

/* For a DLL with a start of its own, too: before all else when it is taken, after all else when it is left. */
BOOL __stdcall _CRT_INIT(HANDLE dll, DWORD why, void *with_program) {
    if (why == TAKEN) {
        if (users++ == 0) _lib_begin();
    } else if (why == LEFT) {
        if (users <= 0) return 0;
        if (with_program != 0) _win32_be_alone();
        if (--users == 0 && !_lib_is_over) _cexit();
        if (users == 0 && with_program == 0) {          /* (else the program ends: other threads were stopped anywhere, and Windows takes all) */
            _win32_end_threads();
            _win32_end_heap();
        }
    } else if (why == THREAD_ENDS) {
        _sys_thread_ends();
    }
    return 1;
}

BOOL __stdcall _DllMainCRTStartup(HANDLE dll, DWORD why, void *with_program) {
    BOOL good;
    if (why == LEFT && users == 0) return 0;            /* (it was never taken) */
    if (why == TAKEN && !_CRT_INIT(dll, why, with_program)) return 0;
    good = DllMain(dll, why, with_program);
    if (why == TAKEN && !good) _CRT_INIT(dll, LEFT, 0);
    if (why == LEFT || why == THREAD_ENDS) _CRT_INIT(dll, why, with_program);
    return good;
}
