/* mbctype.h -- what a byte is in a text whose characters have one byte or two, and the code page that says so. 32 bits. */
#ifndef _INC_MBCTYPE
#define _INC_MBCTYPE

#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The code page. A program begins with that of Windows. */
int _LIB_CALL _setmbcp(int page);       /* 0, or -1 if there is no such page */
int _LIB_CALL _getmbcp(void);           /* 0: each character has one byte */

#define _MB_CP_SBCS 0                   /* one byte each */
#define _MB_CP_OEM (-2)                 /* that of DOS */
#define _MB_CP_ANSI (-3)                /* that of Windows */
#define _KANJI_CP 932

/* The first of two bytes, the second. */
int _LIB_CALL _ismbblead(unsigned int c);
int _LIB_CALL _ismbbtrail(unsigned int c);
/* The same for the byte at `at`, by the text from `start` on. */
int _LIB_CALL _ismbslead(const unsigned char *start, const unsigned char *at);
int _LIB_CALL _ismbstrail(const unsigned char *start, const unsigned char *at);

/* A byte that is a character: as in ctype.h, and in page 932 a syllable or sign of Japanese, too. */
int _LIB_CALL _ismbbalnum(unsigned int c);
int _LIB_CALL _ismbbalpha(unsigned int c);
int _LIB_CALL _ismbbgraph(unsigned int c);
int _LIB_CALL _ismbbprint(unsigned int c);
int _LIB_CALL _ismbbpunct(unsigned int c);
/* Those of Japanese alone. */
int _LIB_CALL _ismbbkana(unsigned int c);       /* either */
int _LIB_CALL _ismbbkprint(unsigned int c);
int _LIB_CALL _ismbbkalnum(unsigned int c);     /* a syllable */
int _LIB_CALL _ismbbkpunct(unsigned int c);     /* a sign */

/* The kinds, a bit each; [0] is EOF's, [c + 1] that of c. */
extern unsigned char _mbctype[];
#define _MS 0x01                        /* syllable */
#define _MP 0x02                        /* sign */
#define _M1 0x04                        /* first byte */
#define _M2 0x08                        /* second byte */

#define _ismbblead(c) ((_mbctype + 1)[(unsigned char)(c)] & _M1)
#define _ismbbtrail(c) ((_mbctype + 1)[(unsigned char)(c)] & _M2)
#define _ismbbkana(c) ((_mbctype + 1)[(unsigned char)(c)] & (_MS | _MP))
#define _ismbbkprint(c) ((_mbctype + 1)[(unsigned char)(c)] & (_MS | _MP))
#define _ismbbkalnum(c) ((_mbctype + 1)[(unsigned char)(c)] & _MS)
#define _ismbbkpunct(c) ((_mbctype + 1)[(unsigned char)(c)] & _MP)

/* What _mbbtype and _mbsbtype give. */
#define _MBC_SINGLE 0
#define _MBC_LEAD 1
#define _MBC_TRAIL 2
#define _MBC_ILLEGAL (-1)

#ifdef __cplusplus
}
#endif

#endif
