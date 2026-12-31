/* signals.h -- the handlers of signal.h. */
#ifndef SIGNALS_H
#define SIGNALS_H

#include <signal.h>
#include "../library.h"

/* Where the handler of that number is; null: there is no such number. */
_lib_handler *__cdecl _lib_handler_of(int number);
/* Calls it: what raise does. */
int __cdecl _lib_raise(int number);
/* The same for what the system reports: `code` says what kind of SIGFPE it is. 0: the program has no handler, the system does what it does. */
int __cdecl _lib_signal(int number, int code);

#endif
