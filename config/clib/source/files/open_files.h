/* open_files.h -- the table of open files, by the numbers of _open. */
#ifndef OPEN_FILES_H
#define OPEN_FILES_H

#include "../library.h"

/* (a handle of DOS is a small number) */
#ifdef _LIB_16
#define MOST_FILES 20
typedef int file_handle;
#else
#define MOST_FILES 512
typedef long file_handle;
#endif

#define IS_OPEN 0x01                    /* (the bits have the values of Microsoft's table, for who knows them) */
#define AT_END 0x02                     /* a ^Z was read, or nothing more is there */
#define IS_PIPE 0x08
#define IS_KEPT 0x10                    /* no program that this one starts gets it */
#define APPENDS 0x20
#define IS_DEVICE 0x40
#define IS_TEXT 0x80

struct open_file {
    file_handle handle;
    unsigned char flags;
    unsigned char has_next, next;       /* a character read too much where nothing can be read again */
    unsigned taken;                     /* so many bytes of the file made the text that _read gave last */
};
extern struct open_file _lib_files[MOST_FILES];

/* The open file of that number; null, with errno EBADF, if it is none. */
struct open_file *__cdecl _lib_file(int number);
/* A number for this handle; -1, with errno EMFILE, when all are in use. */
int __cdecl _lib_new_file(long handle, int flags);
/* For ungetc: the character put back is the one byte that was read last. */
void __cdecl _lib_took(int number);
/* How many bytes of the text that begins at `place` make its first `count` characters. The file is read on from elsewhere then. */
long __cdecl _lib_bytes_of(struct open_file *f, long place, long count);
/* errno for `error`, and -1. */
int __cdecl _lib_no(int error);


/* _open and its kin. `opens` is _sys_open, or the same for a `path` of wide characters. */
typedef int (__cdecl *opener)(const void *path, int how, int share, unsigned attributes, long *handle);
int __cdecl _lib_open_file(const void *path, int how, int share, int may, opener opens);

#endif
