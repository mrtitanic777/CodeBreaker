/* _sys_thread _sys_thread_ends _sys_lock _sys_unlock: there is one thread */
#include "int21.h"

struct thread *__cdecl _sys_thread(void) { return &_lib_first_thread; }
void __cdecl _sys_thread_ends(void) {}
void __cdecl _sys_lock(long *lock) { *lock = 1; }
void __cdecl _sys_unlock(long *lock) { *lock = 0; }
