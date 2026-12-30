/* _library.h -- what the headers of CodeBreaker's C library share. */
#ifndef _INC_LIBRARY
#define _INC_LIBRARY

/* The library's functions keep their calling convention, whatever /Gd, /Gr, /Gz or /Gc says. */
#if defined(_MSC_VER)
#define _LIB_CALL __cdecl
#else
#define _LIB_CALL
#endif

/* 16 bits: the library's own data are in the program's data segment. */
#if defined(_MSC_VER) && defined(_M_I86) && !defined(_M_IX86)
#define _LIB_16 1
#define _LIB_NEAR __near
#define _LIB_FAR __far
#else
#define _LIB_NEAR
#define _LIB_FAR
#endif

#endif
