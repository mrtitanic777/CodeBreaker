/* sys/types.h -- types that the headers of files and time share. */
#ifndef _INC_TYPES
#define _INC_TYPES

#include <_library.h>

#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
typedef long time_t;
#endif

#ifndef _INO_T_DEFINED
#define _INO_T_DEFINED
typedef unsigned short _ino_t;
#if !__STDC__
typedef unsigned short ino_t;
#endif
#endif

#ifndef _DEV_T_DEFINED
#define _DEV_T_DEFINED
#ifdef _LIB_16
typedef short _dev_t;
#else
typedef unsigned int _dev_t;
#endif
#if !__STDC__
typedef _dev_t dev_t;
#endif
#endif

#ifndef _OFF_T_DEFINED
#define _OFF_T_DEFINED
typedef long _off_t;
#if !__STDC__
typedef long off_t;
#endif
#endif

#endif
