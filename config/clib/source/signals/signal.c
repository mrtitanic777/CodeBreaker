/* signal: says what is to be done when the program is interrupted */
#include <errno.h>
#include "signals.h"

static int __cdecl interrupted(int number) { return _lib_signal(number, 0); }

void(__cdecl *__cdecl signal(int number, void(__cdecl *handler)(int)))(int) {
    _lib_handler *place = _lib_handler_of(number), before;
    if (place == 0) {
        errno = EINVAL;
        return SIG_ERR;
    }
    before = *place;
    *place = handler;
    if (handler != SIG_DFL) {
        if (number == SIGINT) _sys_on_break(interrupted);
#ifdef SIGBREAK
        if (number == SIGBREAK) _sys_on_break(interrupted);
#endif
        if (number == SIGILL || number == SIGFPE || number == SIGSEGV) _sys_on_fault(_lib_signal);
    }
    return before;
}
