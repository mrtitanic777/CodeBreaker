/* wchar.h -- wide characters, in 32 bits: their kinds, their texts, and numbers from those. The other headers have them, too, each its own. */
#ifndef _INC_WCHAR
#define _INC_WCHAR

#include <stddef.h>
#include <stdio.h>

#define _WIDE_KINDS
#define _WIDE_TEXTS
#define _WIDE_NUMBERS
#define _WIDE_STREAMS
#include <_wide.h>

#endif
