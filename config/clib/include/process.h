/* process.h -- the program and its threads. */
#ifndef _INC_PROCESS
#define _INC_PROCESS

#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

int _LIB_CALL _getpid(void);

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
#endif

#ifdef __cplusplus
}
#endif

#endif
