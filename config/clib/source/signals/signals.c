/* _lib_handler_of _lib_raise _lib_signal: the handlers of signal.h */
#include <errno.h>
#include <float.h>
#include <stdlib.h>
#include "signals.h"

static const int numbers[] = {SIGINT, SIGILL, SIGFPE, SIGSEGV, SIGTERM, SIGABRT,
#ifdef SIGBREAK
                              SIGBREAK
#endif
};
#define COUNT ((int)(sizeof(numbers) / sizeof(numbers[0])))
static _lib_handler handlers[COUNT];

_lib_handler *__cdecl _lib_handler_of(int number) {
    int i;
    for (i = 0; i < COUNT; ++i)
        if (numbers[i] == number) return &handlers[i];
    return 0;
}

/* (a handler is called once; it sets itself again if it wants to) */
int __cdecl _lib_signal(int number, int code) {
    _lib_handler *place = _lib_handler_of(number), handler = *place;
    if (handler == SIG_DFL) return 0;
    if (handler == SIG_IGN) return 1;
#ifdef _LIB_16                          /* (there it stays for SIGFPE) */
    if (number != SIGFPE)
#endif
        *place = SIG_DFL;
    if (number == SIGFPE) (*(void(__cdecl *)(int, int))handler)(number, code);
    else (*handler)(number);
    return 1;
}

int __cdecl _lib_raise(int number) {
    if (_lib_handler_of(number) == 0) {
        errno = EINVAL;
        return -1;
    }
    if (!_lib_signal(number, _FPE_EXPLICITGEN)) _exit(3);
    return 0;
}
