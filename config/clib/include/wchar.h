/* wchar.h -- wide characters, in 32 bits: their kinds, their texts, numbers from those, and all functions that take a name in them. The other headers have them, too, each its own. */
#ifndef _INC_WCHAR
#define _INC_WCHAR

#include <stddef.h>
#include <stdio.h>

#define _WIDE_KINDS
#define _WIDE_TEXTS
#define _WIDE_NUMBERS
#define _WIDE_STREAMS
#define _WIDE_FILES
#define _WIDE_FOLDERS
#define _WIDE_ABOUT
#define _WIDE_COUNTRY
#define _WIDE_TIMES
#define _WIDE_PROGRAMS
#include <_wide.h>

#endif
