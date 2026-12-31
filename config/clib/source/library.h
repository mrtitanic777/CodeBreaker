/* library.h -- what the library's own sources share. No program includes it.
   The first line of every source names what it gives, up to the colon (build/c_library.cpp reads it).

   A program may have functions of its own by the names that are not the library's (open, read, strdup), and in practice also in
   place of standard ones (its own malloc and free). So:
   - A name of standard C has a source to itself, which calls no other standard function: what two of them need is a _lib_ function.
   - A name without an underscore that is not in standard C has a source to itself in old_names, which only passes on. No other
     source calls it.
   - A variable that other sources use has a value, be it 0: one without is in no library's index, and only there to be replaced.
   - Memory that the program will give back with free comes from malloc, all other from _sys_allocate. */
#ifndef LIBRARY_H
#define LIBRARY_H

#include <stddef.h>
#include <time.h>
#include "system/system.h"

/* ---- what runs before main and after it

   A part of the library that must be ready before main, or end after it, gives its variable here a function. So it takes part
   only in programs that use it; the start knows no more than the names (program/initialize.c). */

typedef void (__cdecl *function)(void);
extern function _lib_prepare_threads, _lib_prepare_clock, _lib_prepare_files, _lib_prepare_floating, _lib_prepare_characters, _lib_end_streams, _lib_end_floating;

/* Calls those between the two that are not null, from the first. */
void __cdecl _initterm(function *from, function *to);

/* All that is to be done before main or WinMain: arguments, environment, the functions above and those of the program. */
void __cdecl _lib_begin(void);
#ifndef _LIB_16
void __cdecl _lib_wide_begin(void);     /* for wmain and wWinMain: with the arguments and the environment in wide characters alone */
#endif

/* A large variable of a function that does not call itself. A 16-bit program has 2 KB of stack and no threads: there it is a static one. */
#ifdef _LIB_16
#define LARGE static
#else
#define LARGE
#endif

/* A variable whose address another function gets. A DLL of 16-bit Windows is called on the stack of the program, where a near pointer does not lead:
   there it is a static one, too. So it takes its value from a statement, not where it is made. */
#if defined(_LIB_DLL) && (defined(_M_I86SM) || defined(_M_I86MM))
#define ADDRESSED static
#else
#define ADDRESSED
#endif

/* ---- the data of a thread */

#define MESSAGE_SIZE 96
struct thread {
    int error;                          /* errno */
    unsigned long system_error;         /* _doserrno */
    char *next_word;                    /* strtok */
#ifndef _LIB_16
    wchar_t *next_wide_word;            /* wcstok */
    unsigned char *next_double_word;    /* _mbstok */
#endif
#ifdef _SYS_HAS_THREADS                 /* (without threads they stand with the functions that need them) */
    char message[MESSAGE_SIZE];         /* _strerror */
    struct tm calendar;                 /* gmtime, localtime */
    char date[26];                      /* asctime, ctime */
    wchar_t wide_date[26];              /* _wasctime, _wctime */
    int floating_error;                 /* _fpecode */
    void *fault;                        /* _pxcptinfoptrs */
#endif
    void *handle;                       /* the system's for a thread of _beginthread */
    unsigned long chance;               /* rand: one less than its number, for that begins as 1 */
};
/* The first thread's; its errno, _doserrno, _fpecode and _pxcptinfoptrs are the variables by these names. */
extern struct thread _lib_first_thread;

/* A function for the end of the program, of one of the two kinds; the other is null. Not 0: it was taken. */
int __cdecl _lib_at_end(function plain, int (__cdecl *with_result)(void));

/* What the library itself has to do at the end, when no function of the program is called any more. */
void __cdecl _lib_end_last(void);

/* The program ends: a DLL has nothing more to do. */
extern int _lib_is_over;

/* memmove. */
void *__cdecl _lib_move(void *to, const void *from, size_t count);

/* The path of `name` in the next of the folders that `folders` lists, with ; between them; that one is taken off the list. "": it is longer than `size`.
   Gives 0 when there is none left. */
int __cdecl _lib_in_folder(const char **folders, const char *name, char *to, size_t size);
#ifndef _LIB_16
int __cdecl _lib_wide_in_folder(const wchar_t **folders, const wchar_t *name, wchar_t *to, size_t size);
#endif

/* errno and _doserrno for an error of the system. */
void __cdecl _lib_failed(int error);

/* Ends the program with "runtime error R60nn" on the error output. */
void __cdecl _amsg_exit(int number);

#endif
