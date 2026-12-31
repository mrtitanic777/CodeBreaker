/* stdlib.h -- memory, the program's end, numbers and their text, sorting, chance. */
#ifndef _INC_STDLIB
#define _INC_STDLIB

#include <stddef.h>
#define _WIDE_NUMBERS
#include <_wide.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

/* ---- memory (and malloc.h) */

void *_LIB_CALL malloc(size_t size);
void *_LIB_CALL calloc(size_t count, size_t size);
void *_LIB_CALL realloc(void *block, size_t size);
void _LIB_CALL free(void *block);

/* ---- numbers */

typedef struct _div_t {
    int quot, rem;
} div_t;
typedef struct _ldiv_t {
    long quot, rem;
} ldiv_t;

int _LIB_CALL abs(int number);
long _LIB_CALL labs(long number);
div_t _LIB_CALL div(int number, int by);
ldiv_t _LIB_CALL ldiv(long number, long by);

int _LIB_CALL atoi(const char *text);
long _LIB_CALL atol(const char *text);
double _LIB_CALL atof(const char *text);
long _LIB_CALL strtol(const char *text, char **end, int base);
unsigned long _LIB_CALL strtoul(const char *text, char **end, int base);
double _LIB_CALL strtod(const char *text, char **end);
#ifdef _LIB_16
long double __cdecl _strtold(const char *text, char **end);
long double __cdecl _atold(const char *text);
#endif

#define RAND_MAX 0x7fff
int _LIB_CALL rand(void);
void _LIB_CALL srand(unsigned int first);

/* Not in standard C: */
char *_LIB_CALL _itoa(int number, char *to, int base);
char *_LIB_CALL _ltoa(long number, char *to, int base);
char *_LIB_CALL _ultoa(unsigned long number, char *to, int base);
char *_LIB_CALL _ecvt(double value, int count, int *point, int *is_negative);          /* `count` digits */
char *_LIB_CALL _fcvt(double value, int count, int *point, int *is_negative);          /* so many behind the point */
char *_LIB_CALL _gcvt(double value, int count, char *to);
unsigned _LIB_CALL _rotl(unsigned number, int by);
unsigned _LIB_CALL _rotr(unsigned number, int by);
unsigned long _LIB_CALL _lrotl(unsigned long number, int by);
unsigned long _LIB_CALL _lrotr(unsigned long number, int by);
void _LIB_CALL _swab(char *from, char *to, int count);                                  /* the two bytes of each pair exchanged */
#ifndef __cplusplus
#ifndef max
#define max(a, b) ((a) > (b) ? (a) : (b))
#endif
#ifndef min
#define min(a, b) ((a) < (b) ? (a) : (b))
#endif
#endif

/* ---- sorting */

void _LIB_CALL qsort(void *array, size_t count, size_t size, int (_LIB_CALL *compare)(const void *, const void *));
void *_LIB_CALL bsearch(const void *key, const void *array, size_t count, size_t size, int (_LIB_CALL *compare)(const void *, const void *));

/* ---- characters of several bytes, and wide ones */

extern int __mb_cur_max;
#define MB_CUR_MAX __mb_cur_max
int _LIB_CALL mblen(const char *text, size_t count);
#ifndef _LIB_16
size_t _LIB_CALL _mbstrlen(const char *text);   /* in characters */
#endif
int _LIB_CALL mbtowc(wchar_t *to, const char *text, size_t count);
int _LIB_CALL wctomb(char *to, wchar_t c);
size_t _LIB_CALL mbstowcs(wchar_t *to, const char *text, size_t count);
size_t _LIB_CALL wcstombs(char *to, const wchar_t *text, size_t count);
#ifdef _LIB_16
int __far __cdecl _fmblen(const char __far *text, size_t count);
int __far __cdecl _fmbtowc(wchar_t __far *to, const char __far *text, size_t count);
int __far __cdecl _fwctomb(char __far *to, wchar_t c);
size_t __far __cdecl _fmbstowcs(wchar_t __far *to, const char __far *text, size_t count);
size_t __far __cdecl _fwcstombs(char __far *to, const wchar_t __far *text, size_t count);
#endif

/* ---- paths */

#define _MAX_PATH 260
#define _MAX_DRIVE 3
#define _MAX_DIR 256
#define _MAX_FNAME 256
#define _MAX_EXT 256
void _LIB_CALL _splitpath(const char *path, char *drive, char *folder, char *name, char *extension);
void _LIB_CALL _makepath(char *path, const char *drive, const char *folder, const char *name, const char *extension);
char *_LIB_CALL _fullpath(char *to, const char *path, size_t size);
/* The path of a file in this folder, or else in the first of those that the variable lists (PATH) where it is; "": in none. */
void _LIB_CALL _searchenv(const char *name, const char *variable, char *path);
#ifndef _LIB_16

/* ---- small services of the computer */

void _LIB_CALL _beep(unsigned int hertz, unsigned int milliseconds);
void _LIB_CALL _sleep(unsigned long milliseconds);
void _LIB_CALL _seterrormode(int mode);         /* Windows' own SEM_... */
#endif

/* ---- the program */

void _LIB_CALL abort(void);
char *_LIB_CALL getenv(const char *name);
int _LIB_CALL _putenv(const char *text);        /* "NAME=value"; "NAME=" takes it away */
int _LIB_CALL system(const char *command);

void _LIB_CALL exit(int code);
void _LIB_CALL _exit(int code);
void _LIB_CALL _cexit(void);            /* as exit and _exit, but the program goes on */
void _LIB_CALL _c_exit(void);
int _LIB_CALL atexit(void (_LIB_CALL *function)(void));

#ifndef _ONEXIT_T_DEFINED
#define _ONEXIT_T_DEFINED
typedef int (_LIB_CALL *_onexit_t)(void);
#endif
_onexit_t _LIB_CALL _onexit(_onexit_t function);

extern int __argc;
extern char **__argv;
#ifndef _LIB_16                         /* the same in wide characters: null in a program that begins with main, as those are where it begins with wmain */
extern wchar_t **__wargv;
extern wchar_t **_wenviron;             /* (until the first _wgetenv or _wputenv) */
extern wchar_t *_wpgmptr;
#endif
extern char **_LIB_NEAR _environ;
extern int _LIB_NEAR _fmode;                      /* how files are opened: _O_TEXT, _O_BINARY; 0: as text */
extern char _LIB_FAR *_LIB_NEAR _pgmptr;         /* the program's name */
extern int _LIB_NEAR _fileinfo;                  /* not 0: a program that _spawn starts knows the open files by their numbers */
#ifdef _LIB_16
extern unsigned int __near _osver, __near _winver;      /* the versions of DOS and of Windows, and their parts */
extern unsigned char __near _osmajor, __near _osminor, __near _winmajor, __near _winminor;
#define _DOS_MODE 0
#define _OS2_MODE 1
#define _WIN_MODE 2
extern unsigned char __near _osmode;
#define _REAL_MODE 0
#define _PROT_MODE 1
extern unsigned char __near _cpumode;
extern unsigned int __near _psp;        /* the segment of the program's prefix */
#else
extern unsigned int _osver, _winver, _winmajor, _winminor;
#endif

extern char *_LIB_NEAR _sys_errlist[];           /* the texts of strerror */
extern int _LIB_NEAR _sys_nerr;                   /* ... and how many */

/* the system's own number for the last error */
#ifdef _LIB_16
extern int __near _doserrno;
#else
unsigned long *_LIB_CALL __doserrno(void);
#define _doserrno (*__doserrno())
#endif

#if !__STDC__                           /* the older names */
#define onexit_t _onexit_t
char *_LIB_CALL itoa(int number, char *to, int base);
char *_LIB_CALL ltoa(long number, char *to, int base);
char *_LIB_CALL ultoa(unsigned long number, char *to, int base);
char *_LIB_CALL ecvt(double value, int count, int *point, int *is_negative);
char *_LIB_CALL fcvt(double value, int count, int *point, int *is_negative);
char *_LIB_CALL gcvt(double value, int count, char *to);
int _LIB_CALL putenv(const char *text);
void _LIB_CALL swab(char *from, char *to, int count);
_onexit_t _LIB_CALL onexit(_onexit_t function);
#define environ _environ
#endif

#ifdef __cplusplus
}
#endif

#endif
