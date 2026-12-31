/* excpt.h -- __try, __except and __finally. */
#ifndef _INC_EXCPT
#define _INC_EXCPT

#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EXCEPTION_EXECUTE_HANDLER 1     /* what the expression of __except may be: the block behind it runs */
#define EXCEPTION_CONTINUE_SEARCH 0     /* another one may take it */
#define EXCEPTION_CONTINUE_EXECUTION (-1)       /* the instruction is tried again */

typedef enum _EXCEPTION_DISPOSITION {
    ExceptionContinueExecution,
    ExceptionContinueSearch,
    ExceptionNestedException,
    ExceptionCollidedUnwind
} EXCEPTION_DISPOSITION;

/* The compiler knows these itself; each has its place: */
unsigned long _LIB_CALL _exception_code(void);          /* in __except and its expression */
void *_LIB_CALL _exception_info(void);                  /* in the expression alone */
int _LIB_CALL _abnormal_termination(void);              /* in __finally */
#define GetExceptionCode _exception_code
#define exception_code _exception_code
#define GetExceptionInformation() ((struct _EXCEPTION_POINTERS *)_exception_info())
#define exception_info() ((struct _EXCEPTION_POINTERS *)_exception_info())
#define AbnormalTermination _abnormal_termination
#define abnormal_termination _abnormal_termination

#ifdef __cplusplus
}
#endif

#endif
