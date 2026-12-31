/* _tls_index _tls_used: the variables that each thread has for itself, __declspec(thread) */
#include "win32.h"

/* What Windows reads of a program or DLL that has such variables. The linker finds it by its name. */
typedef struct {
    const void *from, *to;              /* their first values: each thread gets a copy */
    unsigned long *number;              /* Windows writes there which place of a thread's list is this module's */
    const void *functions;
    unsigned long zeros, flags;
} THREAD_VARIABLES;

unsigned long _tls_index = 0;

/* (compiled code puts the values into .tls$, which stands between these two) */
#pragma data_seg(".tls")
static unsigned long first = 0;
#pragma data_seg(".tls$ZZZ")
static unsigned long last = 0;
#pragma data_seg()

const THREAD_VARIABLES _tls_used = {&first, &last, &_tls_index, 0, 0, 0};
