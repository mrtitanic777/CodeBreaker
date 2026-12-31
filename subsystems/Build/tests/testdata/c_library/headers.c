/* What the headers promise, checked while this is compiled: an array of -1 elements is an error. */
#include <stdarg.h>
#include <float.h>
#include <limits.h>
#include <errno.h>
#include <stddef.h>
#include <stddef.h>
#include <assert.h>
#include <conio.h>
#include <ctype.h>
#include <direct.h>
#include <excpt.h>
#include <fcntl.h>
#include <io.h>
#include <locale.h>
#include <malloc.h>
#include <math.h>
#include <memory.h>
#include <process.h>
#include <setjmp.h>
#include <share.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tchar.h>
#include <sys/types.h>
#include <sys/locking.h>
#include <sys/stat.h>
#include <sys/timeb.h>
#include <sys/utime.h>
#include <time.h>
#ifndef _M_I86
#include <mbctype.h>
#include <mbstring.h>
#include <wchar.h>
#include <dos.h>
#include <fpieee.h>
#endif

#define HOLDS(name, condition) typedef char name[(condition) ? 1 : -1]

struct record { char a; long b; char c[3]; double d; };

HOLDS(size_is_unsigned, (size_t)-1 > 0 && sizeof(size_t) == sizeof(int));
HOLDS(difference_is_signed, (ptrdiff_t)-1 < 0 && sizeof(ptrdiff_t) == sizeof(int));
HOLDS(wide_character, sizeof(wchar_t) == 2 && (wchar_t)-1 > 0);
HOLDS(offsets, offsetof(struct record, a) == 0 && offsetof(struct record, c) == offsetof(struct record, b) + sizeof(long));
HOLDS(list, sizeof(va_list) == 4);

HOLDS(chars, CHAR_BIT == 8 && SCHAR_MIN == -128 && SCHAR_MAX == 127 && UCHAR_MAX == 255 && CHAR_MAX - CHAR_MIN == 255);
HOLDS(shorts, SHRT_MIN < 0 && SHRT_MIN == -SHRT_MAX - 1 && USHRT_MAX == 65535U);
HOLDS(ints, INT_MIN == -INT_MAX - 1 && INT_MAX > 0 && (unsigned)INT_MAX * 2 + 1 == UINT_MAX && UINT_MAX == (unsigned)-1);
HOLDS(longs, LONG_MIN == -LONG_MAX - 1 && LONG_MAX == 0x7fffffffL && ULONG_MAX == (unsigned long)-1);
#if INT_MAX != 32767 && INT_MAX != 2147483647L
#error INT_MAX is of use to the preprocessor, too
#endif

HOLDS(errors, EDOM == 33 && ERANGE == 34 && ENOENT == 2);
HOLDS(digits, FLT_DIG == 6 && DBL_DIG == 15 && LDBL_DIG >= DBL_DIG && DBL_MANT_DIG == 53 && LDBL_MAX_EXP >= 1024);

float smallest = FLT_MIN, steps = FLT_EPSILON;
double large = DBL_MAX, small_one = DBL_MIN;
char *nothing = NULL;

int sum(int count, ...) {
    int total = 0;
    va_list list;
    va_start(list, count);
    while (count-- > 0) {
        total += va_arg(list, int);
        total += (int)va_arg(list, long);
        total += (int)va_arg(list, double);
    }
    va_end(list);
    return total;
}

int failed(void) {
    errno = EDOM;
    return errno;
}
