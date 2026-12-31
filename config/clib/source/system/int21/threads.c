/* _sys_thread _sys_thread_ends _sys_lock _sys_unlock _sys_sleep: there is one thread */
#include "int21.h"

struct thread *__cdecl _sys_thread(void) { return &_lib_first_thread; }
void __cdecl _sys_thread_ends(void) {}
void __cdecl _sys_lock(long *lock) { *lock = 1; }
void __cdecl _sys_unlock(long *lock) { *lock = 0; }

void __cdecl _sys_sleep(unsigned long milliseconds) {
    const unsigned long from = _sys_ticks();
    while (_sys_ticks() - from < milliseconds) {}
}
