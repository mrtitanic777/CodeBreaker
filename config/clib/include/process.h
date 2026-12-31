/* process.h -- the program and its threads. */
#ifndef _INC_PROCESS
#define _INC_PROCESS

#include <stdlib.h>
#define _WIDE_PROGRAMS
#include <_wide.h>

#ifdef __cplusplus
extern "C" {
#endif

int _LIB_CALL _getpid(void);

#if !defined(_LIB_16) || !defined(_WINDOWS)                 /* (Windows 3.1's library has none of these) */
/* Another program. Without a type in its name NAME.COM goes before NAME.EXE (32 bits: then NAME.BAT and NAME.CMD). The letters behind the name say
   l: its words are arguments, up to a null pointer; v: they are an array. The first is its own name, and none is put in quotes.
   e: its variables come last, as an array; otherwise it gets those of this program. p: it is looked for in the folders of PATH, too. */
#define _P_WAIT 0                       /* until it ends: gives its exit code */
#define _P_OVERLAY 2                    /* it takes the place of this one, as with _exec */
#define _OLD_P_OVERLAY 2
extern int _LIB_NEAR _LIB_CALL _p_overlay;     /* the same number, for objects made with other headers */
#define _P_NOWAIT 1                     /* 32 bits: gives its handle at once */
#define _P_NOWAITO 3
#define _P_DETACH 4                     /* ... without a console: gives 0 */
int _LIB_CALL _spawnl(int mode, const char *path, const char *word, ...);
int _LIB_CALL _spawnle(int mode, const char *path, const char *word, ...);
int _LIB_CALL _spawnlp(int mode, const char *path, const char *word, ...);
int _LIB_CALL _spawnlpe(int mode, const char *path, const char *word, ...);
int _LIB_CALL _spawnv(int mode, const char *path, const char *const *words);
int _LIB_CALL _spawnve(int mode, const char *path, const char *const *words, const char *const *variables);
int _LIB_CALL _spawnvp(int mode, const char *path, const char *const *words);
int _LIB_CALL _spawnvpe(int mode, const char *path, const char *const *words, const char *const *variables);
/* The same, and this program is over: they come back only with -1, when that one cannot start. No function of atexit is called and no stream written out. */
int _LIB_CALL _execl(const char *path, const char *word, ...);
int _LIB_CALL _execle(const char *path, const char *word, ...);
int _LIB_CALL _execlp(const char *path, const char *word, ...);
int _LIB_CALL _execlpe(const char *path, const char *word, ...);
int _LIB_CALL _execv(const char *path, const char *const *words);
int _LIB_CALL _execve(const char *path, const char *const *words, const char *const *variables);
int _LIB_CALL _execvp(const char *path, const char *const *words);
int _LIB_CALL _execvpe(const char *path, const char *const *words, const char *const *variables);
#ifndef _LIB_16
/* The end of a program that _P_NOWAIT started: gives its handle, and its exit code to `code`. */
int _LIB_CALL _cwait(int *code, int program, int action);
#define _WAIT_CHILD 0                   /* (what `action` is makes no difference) */
#define _WAIT_GRANDCHILD 1
/* A DLL, while the program runs: its handle, or 0; and a function in it, by its name and the number -1, or by its number and no name. */
int _LIB_CALL _loaddll(char *name);
int _LIB_CALL _unloaddll(int library);
int(_LIB_CALL *_LIB_CALL _getdllprocaddr(int library, char *name, int number))();
#endif
#endif

#ifndef _LIB_16
/* A thread begins with `start`(argument). _beginthread: the handle, which is closed when the thread ends; -1: errno says why not.
   _beginthreadex: as CreateThread; the handle is the caller's to close; 0: errno says why not. */
unsigned long _LIB_CALL _beginthread(void(_LIB_CALL *start)(void *), unsigned stack, void *argument);
unsigned long _LIB_CALL _beginthreadex(void *security, unsigned stack, unsigned(__stdcall *start)(void *), void *argument, unsigned how, unsigned *number);
/* The end of the thread that calls: what coming back from `start` does. */
void _LIB_CALL _endthread(void);
void _LIB_CALL _endthreadex(unsigned code);
#endif

#if !__STDC__                           /* the older names */
int _LIB_CALL getpid(void);
#if !defined(_LIB_16) || !defined(_WINDOWS)
#define P_WAIT _P_WAIT
#define P_OVERLAY _P_OVERLAY
#define OLD_P_OVERLAY _OLD_P_OVERLAY
#define P_NOWAIT _P_NOWAIT
#define P_NOWAITO _P_NOWAITO
#define P_DETACH _P_DETACH
int _LIB_CALL spawnl(int mode, const char *path, const char *word, ...);
int _LIB_CALL spawnle(int mode, const char *path, const char *word, ...);
int _LIB_CALL spawnlp(int mode, const char *path, const char *word, ...);
int _LIB_CALL spawnlpe(int mode, const char *path, const char *word, ...);
int _LIB_CALL spawnv(int mode, const char *path, const char *const *words);
int _LIB_CALL spawnve(int mode, const char *path, const char *const *words, const char *const *variables);
int _LIB_CALL spawnvp(int mode, const char *path, const char *const *words);
int _LIB_CALL spawnvpe(int mode, const char *path, const char *const *words, const char *const *variables);
int _LIB_CALL execl(const char *path, const char *word, ...);
int _LIB_CALL execle(const char *path, const char *word, ...);
int _LIB_CALL execlp(const char *path, const char *word, ...);
int _LIB_CALL execlpe(const char *path, const char *word, ...);
int _LIB_CALL execv(const char *path, const char *const *words);
int _LIB_CALL execve(const char *path, const char *const *words, const char *const *variables);
int _LIB_CALL execvp(const char *path, const char *const *words);
int _LIB_CALL execvpe(const char *path, const char *const *words, const char *const *variables);
#ifndef _LIB_16
int _LIB_CALL cwait(int *code, int program, int action);
#define WAIT_CHILD _WAIT_CHILD
#define WAIT_GRANDCHILD _WAIT_GRANDCHILD
#endif
#endif
#endif

#ifdef __cplusplus
}
#endif

#endif
