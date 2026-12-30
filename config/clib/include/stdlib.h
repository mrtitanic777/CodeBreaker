/* stdlib.h -- memory, the program's end, numbers and their text, sorting, chance. */
#ifndef _INC_STDLIB
#define _INC_STDLIB

#include <stddef.h>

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

/* ---- the program */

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
extern char **_environ;
extern int _fmode;                      /* how files are opened: _O_TEXT, _O_BINARY; 0: as text */
extern unsigned int _osver, _winver, _winmajor, _winminor;

extern char *_sys_errlist[];           /* the texts of strerror */
extern int _sys_nerr;                   /* ... and how many */

unsigned long *_LIB_CALL __doserrno(void);
#define _doserrno (*__doserrno())       /* the system's own number for the last error */

#if !__STDC__                           /* the older names */
#define onexit_t _onexit_t
_onexit_t _LIB_CALL onexit(_onexit_t function);
#define environ _environ
#endif

#ifdef __cplusplus
}
#endif

#endif
