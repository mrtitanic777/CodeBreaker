/* library.h -- what the library's own sources share. No program includes it.
   The first line of every source names what it gives, up to the colon: _strcpy _strcat ... (build/c_library.cpp reads it). */
#ifndef LIBRARY_H
#define LIBRARY_H

#include <stddef.h>
#include "system/system.h"

/* ---- what runs before main and after it

   The linker puts the sections .CRT$X.. in the order of their names; each holds pointers to functions. A part of the
   library that must be ready before main, or end after it, has its pointer there, so that it takes part only in
   programs that use it. */

typedef void (__cdecl *function)(void);

/* Calls those between the two that are not null, from the first. */
void __cdecl _initterm(function *from, function *to);

/* All that is to be done before main or WinMain: arguments, environment, the functions in .CRT$XI and .CRT$XC. */
void __cdecl _lib_begin(void);

/* ---- the data of a thread */

struct thread {
    int error;                          /* errno */
    unsigned long system_error;         /* _doserrno */
    char *next_word;                    /* strtok */
    char message[96];                   /* _strerror */
};
/* The first thread's; its errno and _doserrno are the variables by these names. */
extern struct thread _lib_first_thread;

/* errno and _doserrno for an error of the system. */
void __cdecl _lib_failed(int error);

/* Ends the program with "runtime error R60nn" on the error output. */
void __cdecl _amsg_exit(int number);

#endif
