/* library.h -- what the library's own sources share. No program includes it.
   The first line of every source names what it gives, up to the colon (build/c_library.cpp reads it).

   A program may have functions of its own by the names that are not the library's (open, read, strdup), and in practice also in
   place of standard ones (its own malloc and free). So:
   - A name of standard C has a source to itself, which calls no other standard function: what two of them need is a _lib_ function.
   - A name without an underscore that is not in standard C has a source to itself in old_names, which only passes on. No other
     source calls it.
   - Memory that the program will give back with free comes from malloc, all other from _sys_allocate. */
#ifndef LIBRARY_H
#define LIBRARY_H

#include <stddef.h>
#include <time.h>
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
    struct tm calendar;                 /* gmtime, localtime */
    char date[26];                      /* asctime, ctime */
    void *handle;                       /* the system's for a thread of _beginthread */
    unsigned long chance;               /* rand: one less than its number, for that begins as 1 */
};
/* The first thread's; its errno and _doserrno are the variables by these names. */
extern struct thread _lib_first_thread;

/* A function for the end of the program, of one of the two kinds; the other is null. Not 0: it was taken. */
int __cdecl _lib_at_end(function plain, int (__cdecl *with_result)(void));

/* The program ends: a DLL has nothing more to do. */
extern int _lib_is_over;

/* memmove. */
void *__cdecl _lib_move(void *to, const void *from, size_t count);

/* errno and _doserrno for an error of the system. */
void __cdecl _lib_failed(int error);

/* Ends the program with "runtime error R60nn" on the error output. */
void __cdecl _amsg_exit(int number);

#endif
