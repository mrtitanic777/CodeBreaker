/* _errno errno __doserrno _doserrno _lib_first_thread: what each thread has of its own */
#include <errno.h>
#include <stdlib.h>
#include "../library.h"

#undef errno
#undef _doserrno
int _LIB_NEAR errno = 0;
#ifdef _LIB_16
int __near _doserrno = 0;               /* (there is one thread: the variable alone) */
#else
unsigned long _doserrno = 0;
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
#endif
