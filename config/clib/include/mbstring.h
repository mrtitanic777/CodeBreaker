/* mbstring.h -- texts whose characters have one byte or two, by the code page of _setmbcp (mbctype.h). 32 bits.
   A character is given as a number: 'a', or 0x835C for the bytes 83h 5Ch. A first byte that the end of the text follows is no character. */
#ifndef _INC_MBSTRING
#define _INC_MBSTRING

#include <stddef.h>
#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif

/* As the functions of string.h by the same end. With "nb" the number is one of bytes, with "n" alone one of characters. */
unsigned char *_LIB_CALL _mbscpy(unsigned char *to, const unsigned char *from);
unsigned char *_LIB_CALL _mbsncpy(unsigned char *to, const unsigned char *from, size_t characters);
unsigned char *_LIB_CALL _mbsnbcpy(unsigned char *to, const unsigned char *from, size_t bytes);
unsigned char *_LIB_CALL _mbscat(unsigned char *to, const unsigned char *from);
unsigned char *_LIB_CALL _mbsncat(unsigned char *to, const unsigned char *from, size_t characters);
unsigned char *_LIB_CALL _mbsnbcat(unsigned char *to, const unsigned char *from, size_t bytes);
unsigned char *_LIB_CALL _mbsdup(const unsigned char *text);

int _LIB_CALL _mbscmp(const unsigned char *a, const unsigned char *b);
int _LIB_CALL _mbsncmp(const unsigned char *a, const unsigned char *b, size_t characters);
int _LIB_CALL _mbsnbcmp(const unsigned char *a, const unsigned char *b, size_t bytes);
int _LIB_CALL _mbsicmp(const unsigned char *a, const unsigned char *b);
int _LIB_CALL _mbsnicmp(const unsigned char *a, const unsigned char *b, size_t characters);
int _LIB_CALL _mbsnbicmp(const unsigned char *a, const unsigned char *b, size_t bytes);
/* By the order of the page's country; _NLSCMPERROR if there is something in them that is no character. */
int _LIB_CALL _mbscoll(const unsigned char *a, const unsigned char *b);
int _LIB_CALL _mbsncoll(const unsigned char *a, const unsigned char *b, size_t characters);
int _LIB_CALL _mbsnbcoll(const unsigned char *a, const unsigned char *b, size_t bytes);
int _LIB_CALL _mbsicoll(const unsigned char *a, const unsigned char *b);
int _LIB_CALL _mbsnicoll(const unsigned char *a, const unsigned char *b, size_t characters);
int _LIB_CALL _mbsnbicoll(const unsigned char *a, const unsigned char *b, size_t bytes);
#ifndef _NLSCMPERROR
#define _NLSCMPERROR 2147483647
#endif

unsigned char *_LIB_CALL _mbschr(const unsigned char *in, unsigned int c);
unsigned char *_LIB_CALL _mbsrchr(const unsigned char *in, unsigned int c);
unsigned char *_LIB_CALL _mbsstr(const unsigned char *in, const unsigned char *what);
size_t _LIB_CALL _mbsspn(const unsigned char *in, const unsigned char *any);            /* (in bytes, both) */
size_t _LIB_CALL _mbscspn(const unsigned char *in, const unsigned char *any);
unsigned char *_LIB_CALL _mbspbrk(const unsigned char *in, const unsigned char *any);
unsigned char *_LIB_CALL _mbsspnp(const unsigned char *in, const unsigned char *any);   /* the first that is not among them, or null */
unsigned char *_LIB_CALL _mbstok(unsigned char *in, const unsigned char *between);

unsigned char *_LIB_CALL _mbsset(unsigned char *text, unsigned int c);
unsigned char *_LIB_CALL _mbsnset(unsigned char *text, unsigned int c, size_t characters);
unsigned char *_LIB_CALL _mbsnbset(unsigned char *text, unsigned int c, size_t bytes);
unsigned char *_LIB_CALL _mbsrev(unsigned char *text);
unsigned char *_LIB_CALL _mbslwr(unsigned char *text);
unsigned char *_LIB_CALL _mbsupr(unsigned char *text);

/* ---- from character to character */

size_t _LIB_CALL _mbslen(const unsigned char *text);                                    /* in characters */
size_t _LIB_CALL _mbsnbcnt(const unsigned char *text, size_t characters);               /* the bytes of the first characters */
size_t _LIB_CALL _mbsnccnt(const unsigned char *text, size_t bytes);                    /* the characters in the first bytes */
size_t _LIB_CALL _mbclen(const unsigned char *c);                                       /* 1 or 2 */
void _LIB_CALL _mbccpy(unsigned char *to, const unsigned char *from);
unsigned int _LIB_CALL _mbsnextc(const unsigned char *text);                            /* the first character */
unsigned char *_LIB_CALL _mbsinc(const unsigned char *at);                              /* the place of the next one */
unsigned char *_LIB_CALL _mbsninc(const unsigned char *at, size_t characters);          /* not beyond the end */
unsigned char *_LIB_CALL _mbsdec(const unsigned char *start, const unsigned char *at);  /* the place of the one before, null at the start */
int _LIB_CALL _mbbtype(unsigned char c, int before);                                    /* _MBC_...: what `c` is behind a byte of that kind */
int _LIB_CALL _mbsbtype(const unsigned char *text, size_t at);

#define _mbccmp(a, b) _mbsncmp(a, b, 1)

/* ---- what a character is */

int _LIB_CALL _ismbcalnum(unsigned int c);
int _LIB_CALL _ismbcalpha(unsigned int c);
int _LIB_CALL _ismbcdigit(unsigned int c);
int _LIB_CALL _ismbcgraph(unsigned int c);
int _LIB_CALL _ismbclower(unsigned int c);
int _LIB_CALL _ismbcprint(unsigned int c);
int _LIB_CALL _ismbcpunct(unsigned int c);
int _LIB_CALL _ismbcspace(unsigned int c);
int _LIB_CALL _ismbcupper(unsigned int c);
int _LIB_CALL _ismbclegal(unsigned int c);      /* a first and a second byte */
unsigned int _LIB_CALL _mbctolower(unsigned int c);
unsigned int _LIB_CALL _mbctoupper(unsigned int c);

/* ---- page 932 alone; with any other the answer is no, or the character as it was */

int _LIB_CALL _ismbchira(unsigned int c);       /* a syllable of Hiragana, of Katakana */
int _LIB_CALL _ismbckata(unsigned int c);
int _LIB_CALL _ismbcsymbol(unsigned int c);
int _LIB_CALL _ismbcl0(unsigned int c);         /* the parts of the standard JIS: before the Kanji, the usual ones, the rarer ones */
int _LIB_CALL _ismbcl1(unsigned int c);
int _LIB_CALL _ismbcl2(unsigned int c);
unsigned int _LIB_CALL _mbctohira(unsigned int c);
unsigned int _LIB_CALL _mbctokata(unsigned int c);
unsigned int _LIB_CALL _mbbtombc(unsigned int c);       /* a character of one byte in the wide form of two, and back */
unsigned int _LIB_CALL _mbctombb(unsigned int c);
unsigned int _LIB_CALL _mbcjistojms(unsigned int c);    /* from the code of JIS to that of the page, and back; 0: there is none */
unsigned int _LIB_CALL _mbcjmstojis(unsigned int c);

#ifdef __cplusplus
}
#endif

#endif
