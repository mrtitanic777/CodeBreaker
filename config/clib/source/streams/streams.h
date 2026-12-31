/* streams.h -- what the sources of stdio share. */
#ifndef STREAMS_H
#define STREAMS_H

#include <stdio.h>
#include "../library.h"

#define OWN_BUFFER _IOMYBUF             /* from _sys_allocate, not the program's */
#define COMMITS 0x4000                  /* of _lib_mode alone: a flush goes to the disk */
#define IN_USE (_IOREAD | _IOWRT | _IORW)
#ifdef _LIB_16                          /* (in small programs it comes from the 64 KB of all data) */
#define BUFFER_SIZE 512
#else
#define BUFFER_SIZE 4096
#endif

/* What there is of a stream beside what a program sees of it: in 16 bits a FILE has room for nothing more. */
struct beside {
    int size;                           /* of the buffer */
    char *temporary;                    /* the name of a file that goes when it is closed */
    char one;                           /* the buffer of a stream without one */
    char commits;
#ifdef _SYS_HAS_THREADS
    struct thread *thread;              /* who holds it */
    int times;
    long lock;
#endif
};
struct beside *__cdecl _lib_beside(FILE *stream);

/* A stream is one thread's from _lib_hold to _lib_let_go; the same thread may hold it again. */
void __cdecl _lib_hold(FILE *stream);
void __cdecl _lib_let_go(FILE *stream);

/* A stream that is not in use; null, there is no memory. It is held. */
FILE *__cdecl _lib_free_stream(void);
/* Calls that for every stream in use, held; gives how many times it gave 0, or EOF if it gave anything else once. */
int __cdecl _lib_each_stream(int (__cdecl *f)(FILE *stream), FILE *from);

/* fflush(NULL). It is in the source that writes out what is left at the end of the program: whoever opens or writes a stream names it. */
int __cdecl _lib_flush_written(void);

/* setvbuf. */
int __cdecl _lib_set_buffer(FILE *stream, char *buffer, int how, size_t size);

/* These want the stream held. */
int __cdecl _lib_get(FILE *stream);
int __cdecl _lib_put(int c, FILE *stream);
/* So many of `count` were written, read. */
size_t __cdecl _lib_write(const char *from, size_t count, FILE *stream);
int __cdecl _lib_unget(int c, FILE *stream);
int __cdecl _lib_flush(FILE *stream);
int __cdecl _lib_close(FILE *stream);
int __cdecl _lib_seek(FILE *stream, long distance, int from);
long __cdecl _lib_tell(FILE *stream);
void __cdecl _lib_drop_buffer(FILE *stream);
/* What fopen does, for a stream that is held; null and not in use if it fails. */
FILE *__cdecl _lib_open(const char *path, const char *mode, int share, FILE *stream);
/* The stream leads to that file from now on; less than 0: to none, and this gives null. */
FILE *__cdecl _lib_begin_stream(FILE *stream, int file, int flags);
/* How a mode's letters open a file, and the stream's flags; -1: they are none. */
int __cdecl _lib_mode(const char *mode, int *flags);
/* A name for a file that is not there, for tmpfile and _tempnam; a block from malloc. */
char *__cdecl _lib_new_name(const char *folder, const char *begins);
void __cdecl _lib_free_name(char *name);

#endif
