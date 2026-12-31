/* signal.h -- what interrupts a program. */
#ifndef _INC_SIGNAL
#define _INC_SIGNAL

#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef _SIG_ATOMIC_T_DEFINED
#define _SIG_ATOMIC_T_DEFINED
typedef int sig_atomic_t;
#endif

#define SIGINT 2                        /* ^C */
#define SIGILL 4                        /* no instruction of the processor */
#define SIGFPE 8                        /* an error in computing with a point; the handler is told which (float.h) */
#define SIGSEGV 11                      /* memory that is not the program's */
#define SIGTERM 15
#ifndef _LIB_16
#define SIGBREAK 21                     /* ^Break */
#endif
#define SIGABRT 22                      /* abort */
#define NSIG 23

typedef void(_LIB_CALL *_lib_handler)(int);
#define SIG_DFL ((_lib_handler)0)       /* the program ends */
#define SIG_IGN ((_lib_handler)1)       /* nothing happens */
#define SIG_ERR ((_lib_handler)-1)      /* from signal: there is no such one */

void(_LIB_CALL *_LIB_CALL signal(int number, void(_LIB_CALL *handler)(int)))(int);
int _LIB_CALL raise(int number);

#ifndef _LIB_16                         /* for a handler: the _FPE_... of SIGFPE, and Windows' EXCEPTION_POINTERS of a fault */
int *_LIB_CALL __fpecode(void);        /* (each thread has its own) */
void **_LIB_CALL __pxcptinfoptrs(void);
#ifdef _MT
#define _fpecode (*__fpecode())
#define _pxcptinfoptrs (*__pxcptinfoptrs())
#else
extern int _fpecode;
extern void *_pxcptinfoptrs;
#endif
#endif

#ifdef __cplusplus
}
#endif

#endif
