/* _errno errno __doserrno _doserrno __fpecode _fpecode __pxcptinfoptrs _pxcptinfoptrs _lib_first_thread: what each thread has of its own */
#include <errno.h>
#include <float.h>
#include <signal.h>
#include <stdlib.h>
#include "../library.h"

#undef errno
#undef _doserrno
#undef _fpecode
#undef _pxcptinfoptrs
int _LIB_NEAR errno = 0;
#ifdef _LIB_16
int __near _doserrno = 0;               /* (there is one thread: the variable alone) */
#else
unsigned long _doserrno = 0;
int _fpecode = _FPE_EXPLICITGEN;        /* (what raise gives, which is no fault of Windows') */
void *_pxcptinfoptrs = 0;
#endif
struct thread _lib_first_thread = {0};

int *__cdecl _errno(void) {
    struct thread *mine = _sys_thread();
    return mine == &_lib_first_thread ? &errno : &mine->error;
}

#ifndef _LIB_16
unsigned long *__cdecl __doserrno(void) {
    struct thread *mine = _sys_thread();
    return mine == &_lib_first_thread ? &_doserrno : &mine->system_error;
}

int *__cdecl __fpecode(void) {
    struct thread *mine = _sys_thread();
    if (mine == &_lib_first_thread) return &_fpecode;
    if (mine->floating_error == 0) mine->floating_error = _FPE_EXPLICITGEN;
    return &mine->floating_error;
}

void **__cdecl __pxcptinfoptrs(void) {
    struct thread *mine = _sys_thread();
    return mine == &_lib_first_thread ? &_pxcptinfoptrs : &mine->fault;
}
#endif
