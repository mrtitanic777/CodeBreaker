/* _errno errno __doserrno _doserrno _lib_first_thread: what each thread has of its own */
#include <errno.h>
#include <stdlib.h>
#include "../library.h"

#undef errno
#undef _doserrno
int errno;
unsigned long _doserrno;
struct thread _lib_first_thread;

int *__cdecl _errno(void) {
    struct thread *mine = _sys_thread();
    return mine == &_lib_first_thread ? &errno : &mine->error;
}

unsigned long *__cdecl __doserrno(void) {
    struct thread *mine = _sys_thread();
    return mine == &_lib_first_thread ? &_doserrno : &mine->system_error;
}
