/* system.h -- what the library asks of the system it runs on. Everything that differs between DOS, 16-bit Windows and 32-bit
   Windows is behind these functions, in one folder for each (dos, win16, win32); int21 has what the first two share. Nothing
   above them asks which system it is. A new system is a folder with these functions, and with the start of a program:

     mainCRTStartup, WinMainCRTStartup, _DllMainCRTStartup or what its linker looks for. It calls _lib_begin(), then the
     program's function, then exit() with what that gave.

   A function that gives an int without another word about it gives 0, or the system's number for its error. These numbers
   are DOS's on all three; _lib_failed (library.h) makes errno of them. Texts end with 0. `to` with `size`: at most that much
   is written there; the result is how much there is, the 0 counted, so that a second call can bring enough room. */
#ifndef SYSTEM_H
#define SYSTEM_H

#include <_library.h>
#include <stddef.h>

/* ---- the program */

/* Before all others, once. Sets _osver and its family (stdlib.h). */
void __cdecl _sys_begin(void);
/* The end, at once. Does not come back. */
void __cdecl _sys_exit(int code);
/* argv[0]. */
size_t __cdecl _sys_program(char *to, size_t size);
/* The command line behind the program's name, as it was typed. */
size_t __cdecl _sys_command_line(char *to, size_t size);
/* The environment: NAME=VALUE one after the other, each with its 0, and another 0 after the last. */
size_t __cdecl _sys_environment(char *to, size_t size);
/* A variable for the programs that this one starts; an empty value takes it away. `length`: the name's. */
int __cdecl _sys_set_variable(const char *name, size_t length, const char *value);
/* The number that the system knows the running program by. */
int __cdecl _sys_number(void);
/* Tells the user why the program cannot go on, where there may be no error output (16-bit Windows: a box). */
void __cdecl _sys_say(const char *text);
/* Runs `command` with the system's command interpreter and waits; its exit code goes to `code`. A null command only asks
   whether there is an interpreter: 0, there is one. */
int __cdecl _sys_run(const char *command, int *code);
/* Starts the program `path` with these words, up to a null pointer, the first its own name, and these variables; null: those of this one. `how` is one
   of these, or an error that _lib_failed makes EINVAL of. */
#define SYS_WAITS 0                     /* to its end: `result` is its exit code */
#define SYS_GOES_ON 1                   /* `result` is its handle */
#define SYS_REPLACED 2                  /* this program is over, and that one in its place: comes back only with an error */
#define SYS_GOES_ON_TOO 3
#define SYS_DETACHED 4
int __cdecl _sys_start(const char *path, const char *const *words, const char *const *variables, int how, int *result);
/* The types that a program's name may have, in their order; null after the last. */
const char *__cdecl _sys_program_type(int i);
/* Is a program of this name also looked for in the folders of PATH? */
int __cdecl _sys_is_searched(const char *name);

/* Calls the functions that the program's objects have in one of the linker's lists, as those of C++ do. */
#define SYS_FIRST 0
#define SYS_CONSTRUCTORS 1
#define SYS_AT_END 2
#define SYS_LAST 3
void __cdecl _sys_run_list(int which);

/* ---- memory: the heap that malloc is made of */

/* Null when there is none left. `size` is never 0. */
void *__cdecl _sys_allocate(size_t size, int zeroed);
/* The same block, moved if need be, but not when `in_place`. Null: it stays as it was. */
void *__cdecl _sys_resize(void *block, size_t size, int in_place);
void __cdecl _sys_release(void *block);
size_t __cdecl _sys_size_of(void *block);
/* 0: in order. 1: there is no heap yet. 2: it is damaged. */
int __cdecl _sys_check_heap(void);
/* Gives memory that is not in use back. */
void __cdecl _sys_shrink_heap(void);
/* The block behind `after`, in use or not; null: the first. 0: there is none left. What is not in use is filled, where the system allows that. */
struct sys_block {
    void _LIB_FAR *at;
    size_t size;
    int is_used;
};
int __cdecl _sys_next_block(void _LIB_FAR *after, struct sys_block *block);
void __cdecl _sys_fill_heap(char value);

/* ---- threads: a system with one thread has a few lines here */

#ifndef _LIB_16
#define _SYS_HAS_THREADS
#endif

/* The data of the thread that calls (library.h); that of the first one before _sys_begin, and when there is no memory. */
struct thread;
struct thread *__cdecl _sys_thread(void);
/* The calling thread needs its data no longer. */
void __cdecl _sys_thread_ends(void);
/* For a few instructions at a time. `lock` begins as 0. */
void __cdecl _sys_lock(long *lock);
void __cdecl _sys_unlock(long *lock);
void __cdecl _sys_sleep(unsigned long milliseconds);

/* ---- open files, by the system's own handle */

#define SYS_READ 1                      /* how a file is opened */
#define SYS_WRITE 2
#define SYS_CREATE 4                    /* make it when it is not there */
#define SYS_NEW 8                       /* ... and fail when it is */
#define SYS_EMPTY 16                    /* cut it to nothing */
#define SYS_NOT_INHERITED 32            /* not for programs that this one starts */
#define SYS_DELETE 64                   /* gone when it is closed, where the system can do that */

/* `share`: DOS's word for it, 0x00 (as it was before SHARE), 0x10 alone, 0x20 no writing, 0x30 no reading, 0x40 all. */
int __cdecl _sys_open(const char *path, int how, int share, unsigned attributes, long *handle);
int __cdecl _sys_close(long handle);
/* Without an error `done` is less than `count` at the end of the file, and when a disk is full. */
int __cdecl _sys_read(long handle, void *to, size_t count, size_t *done);
int __cdecl _sys_write(long handle, const void *from, size_t count, size_t *done);
/* `from`: 0 the beginning, 1 here, 2 the end. `place`: where that is. */
int __cdecl _sys_seek(long handle, long distance, int from, long *place);
/* The file ends where it is now read or written. */
int __cdecl _sys_cut(long handle);
/* What was written is on the disk when this comes back. */
int __cdecl _sys_flush(long handle);
int __cdecl _sys_duplicate(long handle, long *second);
/* A part of the file for this program alone, or free again. */
int __cdecl _sys_lock_part(long handle, long place, long length, int locked);
/* The handles a program begins with: 0 input, 1 output, 2 errors (DOS: 3 the serial line, 4 the printer). -1: none. */
long __cdecl _sys_standard(int number);
/* The files that the program which started this one gave it by their numbers: how many; and one of them, by the bits of files/open_files.h, or 0. */
int __cdecl _sys_given_files(void);
int __cdecl _sys_given_file(int number, long *handle);

/* That handle takes the place of one of the first three, also for the programs that this one starts. */
void __cdecl _sys_make_standard(int number, long handle);

#define SYS_DISK 0                      /* what a handle leads to */
#define SYS_DEVICE 1                    /* the console, a printer, NUL */
#define SYS_PIPE 2
int __cdecl _sys_kind(long handle);

/* ---- files and folders by their names */

/* A date and time as people of the place read it. */
struct sys_time {
    int year;                           /* 1980 */
    int month, day;                     /* from 1 */
    int hour, minute, second, thousandth;
};

#define SYS_READ_ONLY 0x01              /* attributes: DOS's */
#define SYS_HIDDEN 0x02
#define SYS_SYSTEM 0x04
#define SYS_FOLDER 0x10
#define SYS_ARCHIVE 0x20

/* (room for a name with its 0; that of a time zone, which DOS does not know) */
#ifdef _LIB_16
#define SYS_NAME 14
#define SYS_ZONE_NAME 2
#else
#define SYS_NAME 260
#define SYS_ZONE_NAME 64
#endif
struct sys_file {
    unsigned attributes;
    unsigned long size;
    struct sys_time written, read, made;    /* year 0: the system does not keep it */
    char name[SYS_NAME];                /* (from _sys_find) */
};

int __cdecl _sys_attributes(const char *path, unsigned *attributes);
int __cdecl _sys_set_attributes(const char *path, unsigned attributes);
int __cdecl _sys_file_of(long handle, struct sys_file *file);
int __cdecl _sys_set_written(long handle, const struct sys_time *written);
int __cdecl _sys_delete(const char *path);
int __cdecl _sys_rename(const char *from, const char *to);
int __cdecl _sys_make_folder(const char *path);
int __cdecl _sys_remove_folder(const char *path);
int __cdecl _sys_change_folder(const char *path);
/* `drive`: 1 for A:, 0 for the one in use. With drive and backslash. 0: the drive is not there. */
size_t __cdecl _sys_folder(int drive, char *to, size_t size);
int __cdecl _sys_drive(void);
int __cdecl _sys_change_drive(int drive);
/* Clusters in all and free, sectors to a cluster, bytes to a sector. */
int __cdecl _sys_disk_space(int drive, unsigned long space[4]);

/* All that match `path`, which may have * and ? in its last part, one after the other: error 18 after the last. `search`
   is the system's own for the time between; the first call makes it. */
int __cdecl _sys_find(const char *path, unsigned attributes, long *search, struct sys_file *file);
int __cdecl _sys_find_next(long search, struct sys_file *file);
int __cdecl _sys_find_close(long search);

#ifndef _LIB_16
/* ---- the same with names in wide characters: 32 bits alone. In the library's own sources SYS(open) is the one or the other (character.h). */

struct sys_wide_file {
    unsigned attributes;
    unsigned long size;
    struct sys_time written, read, made;
    wchar_t name[SYS_NAME];
};
size_t __cdecl _sys_wide_program(wchar_t *to, size_t size);
size_t __cdecl _sys_wide_command_line(wchar_t *to, size_t size);
size_t __cdecl _sys_wide_environment(wchar_t *to, size_t size);
int __cdecl _sys_wide_set_variable(const wchar_t *name, size_t length, const wchar_t *value);
int __cdecl _sys_wide_run(const wchar_t *command, int *code);
int __cdecl _sys_wide_start(const wchar_t *path, const wchar_t *const *words, const wchar_t *const *variables, int how, int *result);
const wchar_t *__cdecl _sys_wide_program_type(int i);
int __cdecl _sys_wide_is_searched(const wchar_t *name);
int __cdecl _sys_wide_open(const wchar_t *path, int how, int share, unsigned attributes, long *handle);
int __cdecl _sys_wide_attributes(const wchar_t *path, unsigned *attributes);
int __cdecl _sys_wide_set_attributes(const wchar_t *path, unsigned attributes);
int __cdecl _sys_wide_delete(const wchar_t *path);
int __cdecl _sys_wide_rename(const wchar_t *from, const wchar_t *to);
int __cdecl _sys_wide_make_folder(const wchar_t *path);
int __cdecl _sys_wide_remove_folder(const wchar_t *path);
int __cdecl _sys_wide_change_folder(const wchar_t *path);
size_t __cdecl _sys_wide_folder(int drive, wchar_t *to, size_t size);
int __cdecl _sys_wide_find(const wchar_t *path, unsigned attributes, long *search, struct sys_wide_file *file);
int __cdecl _sys_wide_find_next(long search, struct sys_wide_file *file);

/* From the one kind of character to the other, as the computer's code page has it: what it has not becomes a character like it, or "?". */
size_t __cdecl _sys_widen(const char *from, wchar_t *to, size_t size);
size_t __cdecl _sys_narrow(const wchar_t *from, char *to, size_t size);
#endif

/* ---- the console, apart from input and output that lead elsewhere */

/* One key, waited for; not shown. The two halves of a key without a character come one after the other. -1: no console. */
int __cdecl _sys_key(void);
/* Whether a key was struck and not read. */
int __cdecl _sys_key_waits(void);
/* 0: there is no console. */
int __cdecl _sys_show(char c);
/* A line that is typed, and shown, of up to `size` characters, and a 0 behind it; in DOS that 0 is one of them. Its length, or -1: there is no console. */
int __cdecl _sys_line(char *to, size_t size);

/* ---- the clock */

void __cdecl _sys_now(struct sys_time *now);
/* Thousandths of a second since some moment before _sys_begin. */
unsigned long __cdecl _sys_ticks(void);
/* When the clock is changed: in `month`, 0 for never, on the `day`th `weekday` (Sunday: 0), 5 for the last one, at that time of the
   clock before it is changed. With a year it is that day of the month, once. */
struct sys_change {
    int year, month, weekday, day, hour, minute;
};
struct sys_zone {
    long minutes;                       /* behind Greenwich in winter */
    long summer;                        /* ... and so much is added to that in summer: -60 */
    struct sys_change to_winter, to_summer;
    char names[2][SYS_ZONE_NAME];       /* of the time in winter and in summer */
    int is_summer;                      /* now */
};
/* 0: the system does not know. */
int __cdecl _sys_zone(struct sys_zone *zone);

/* ---- floating point: asked for only by a program that computes with it */

/* Makes the coprocessor ready, or what the system has in its place. Not 0: there is neither. */
int __cdecl _sys_prepare_floating(void);
/* As a program begins: numbers are rounded to the nearest, and no error stops the program. */
void __cdecl _sys_reset_floating(void);
/* The program computes no more. */
void __cdecl _sys_end_floating(void);

/* ---- what interrupts a program */

/* `asked` is called when the user presses ^C (2) or ^Break (21); it gives 1 when it dealt with that. Null: no longer. */
int __cdecl _sys_on_break(int (__cdecl *asked)(int signal));
/* The same for an error that the processor finds: SIGILL, SIGFPE or SIGSEGV; `code` is one of float.h's for SIGFPE. After a 1 the
   instruction is tried again. A system that cannot tell does nothing here. */
void __cdecl _sys_on_fault(int (__cdecl *asked)(int signal, int code));

#endif
