/* multibyte.h -- texts whose characters have one byte or two, by the code page of _setmbcp.

   What all functions here agree on: a first byte with nothing behind it but the end of the text is no character. The text ends
   there, so that nobody reads or steps past its end. */
#ifndef MULTIBYTE_H
#define MULTIBYTE_H

#include <mbctype.h>
#include <mbstring.h>
#include "../library.h"

typedef unsigned char byte;

/* The code of a character; where each has one byte, the higher byte does not count. */
#define CODE_OF(c) (_getmbcp() == 0 ? (byte)(c) : (c))
#define JAPANESE (_getmbcp() == _KANJI_CP)

/* The country whose letters and order the code page has, as Windows counts countries; 0: none. */
extern unsigned long _lib_page_country;

/* How many bytes the character at `t` has: 1, 2, or 0 at the end of the text. */
int __cdecl _lib_width(const byte *t);
/* Its code. */
unsigned __cdecl _lib_character(const byte *t);
/* The bytes of the text, without half a character at its end. */
size_t __cdecl _lib_bytes(const byte *t);
/* The bytes of its first `characters`. */
size_t __cdecl _lib_first_bytes(const byte *t, size_t characters);
/* The bytes of all characters that end within the first `bytes`. */
size_t __cdecl _lib_whole_bytes(const byte *t, size_t bytes);
/* Whether a character of `any` has that code. */
int __cdecl _lib_is_among(unsigned c, const byte *any);
/* Without a difference between large and small letters: what they are compared by. */
unsigned __cdecl _lib_folded(unsigned c);

/* ---- Windows (system/win32/code_pages.c) */

/* The first bytes of a code page, as pairs from-to with 0 behind them. 0: characters of one byte; -1: there is no such page. */
int __cdecl _sys_code_page(unsigned page, byte leads[12]);
unsigned __cdecl _sys_page_of_windows(void);
unsigned __cdecl _sys_page_of_dos(void);
/* The kinds of a character of two bytes, as those of ctype.h. */
unsigned __cdecl _sys_kinds(unsigned long country, unsigned c);
/* A character of two bytes as a large or small letter; itself if it has none. */
unsigned __cdecl _sys_letter(unsigned long country, unsigned c, int is_large);
/* By the order of the country; _NLSCMPERROR if there is something in them that is no character. */
int __cdecl _sys_order(unsigned long country, const byte *a, size_t a_bytes, const byte *b, size_t b_bytes, int is_any_letter);

#endif
