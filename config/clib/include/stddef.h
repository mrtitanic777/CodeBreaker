/* stddef.h -- the types that every header needs, NULL and offsetof. */
#ifndef _INC_STDDEF
#define _INC_STDDEF

#include <_library.h>

#ifndef _SIZE_T_DEFINED
#define _SIZE_T_DEFINED
typedef unsigned int size_t;
#endif

#ifndef _PTRDIFF_T_DEFINED
#define _PTRDIFF_T_DEFINED
typedef int ptrdiff_t;
#endif

#if !defined(_WCHAR_T_DEFINED) && !defined(_NATIVE_WCHAR_T_DEFINED)
#define _WCHAR_T_DEFINED
typedef unsigned short wchar_t;
#endif

#ifndef NULL
#ifdef __cplusplus
#define NULL 0
#else
#define NULL ((void *)0)
#endif
#endif

#ifdef _LIB_16                          /* (by way of a long: a far pointer is no word) */
#define offsetof(type, member) ((size_t)(unsigned long)&((type *)0)->member)
#else
#define offsetof(type, member) ((size_t)&((type *)0)->member)
#endif

#ifdef __cplusplus
extern "C" {
#endif
#ifdef _LIB_16
extern int _LIB_NEAR _LIB_CALL errno;
#else
int *_LIB_CALL _errno(void);            /* each thread has its own */
#define errno (*_errno())
#endif
#ifdef __cplusplus
}
#endif

#endif
