/* ctype.h -- what kind of character it is. The argument is a character without sign, or EOF. */
#ifndef _INC_CTYPE
#define _INC_CTYPE

#include <stddef.h>
#define _WIDE_KINDS
#include <_wide.h>

#ifdef __cplusplus
extern "C" {
#endif

int _LIB_CALL isalpha(int c);
int _LIB_CALL isupper(int c);
int _LIB_CALL islower(int c);
int _LIB_CALL isdigit(int c);
int _LIB_CALL isxdigit(int c);
int _LIB_CALL isspace(int c);
int _LIB_CALL ispunct(int c);
int _LIB_CALL isalnum(int c);
int _LIB_CALL isprint(int c);
int _LIB_CALL isgraph(int c);
int _LIB_CALL iscntrl(int c);
int _LIB_CALL toupper(int c);
int _LIB_CALL tolower(int c);

/* ---- not in standard C */

int _LIB_CALL _isctype(int c, int kinds);   /* is it of one of these kinds (below) */
int _LIB_CALL _toupper(int c);          /* only for a small letter */
int _LIB_CALL _tolower(int c);          /* only for a large one */
int _LIB_CALL __isascii(int c);
int _LIB_CALL __toascii(int c);
int _LIB_CALL __iscsymf(int c);         /* may begin a name of C */
int _LIB_CALL __iscsym(int c);          /* may be in one */

#ifdef __cplusplus
}
#endif

/* The kinds, a bit each; [0] is EOF's, [c + 1] that of c. */
#define _UPPER 0x1
#define _LOWER 0x2
#define _DIGIT 0x4
#define _SPACE 0x8
#define _PUNCT 0x10
#define _CONTROL 0x20
#define _BLANK 0x40                     /* the blank alone */
#define _HEX 0x80
#define _LEADBYTE 0x8000
#ifndef _LIB_16
#define _ALPHA (0x100 | _UPPER | _LOWER)
#endif

#if !__STDC__                           /* the older names */
#define isascii __isascii
#define toascii __toascii
#define iscsymf __iscsymf
#define iscsym __iscsym
#endif

#endif
