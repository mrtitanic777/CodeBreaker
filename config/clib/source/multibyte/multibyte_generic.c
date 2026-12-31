/* _tcschr _tcsrchr _tcsstr _tcsspn _tcscspn _tcspbrk _tcstok _tcscmp _tcsicmp _tcsncmp _tcsnccmp _tcsnicmp _tcsncicmp _tcscoll _tcsicoll _tcsncoll _tcsnccoll _tcsnicoll _tcsncicoll _tcsncat _tcsnccat _tcsncpy _tcsnccpy _tcsset _tcsnset _tcsncset _tcsrev _tcslwr _tcsupr _tcsclen _tcsspnp _tcsnbcnt _tcsnccnt _tcsnextc _tcsinc _tcsninc _tcsdec _tclen _tccpy: the functions of mbstring.h for texts of plain char, by the names of tchar.h */
#include "multibyte.h"
#define _MBCS
#include <tchar.h>

char *__cdecl _tcschr(const char *in, unsigned int c) { return (char *)_mbschr((const byte *)in, c); }
char *__cdecl _tcsrchr(const char *in, int c) { return (char *)_mbsrchr((const byte *)in, c); }
char *__cdecl _tcsstr(const char *in, const char *what) { return (char *)_mbsstr((const byte *)in, (const byte *)what); }
size_t __cdecl _tcsspn(const char *in, const char *any) { return _mbsspn((const byte *)in, (const byte *)any); }
size_t __cdecl _tcscspn(const char *in, const char *any) { return _mbscspn((const byte *)in, (const byte *)any); }
char *__cdecl _tcspbrk(const char *in, const char *any) { return (char *)_mbspbrk((const byte *)in, (const byte *)any); }
char *__cdecl _tcstok(char *in, const char *between) { return (char *)_mbstok((byte *)in, (const byte *)between); }
int __cdecl _tcscmp(const char *a, const char *b) { return _mbscmp((const byte *)a, (const byte *)b); }
int __cdecl _tcsicmp(const char *a, const char *b) { return _mbsicmp((const byte *)a, (const byte *)b); }
int __cdecl _tcsncmp(const char *a, const char *b, size_t bytes) { return _mbsnbcmp((const byte *)a, (const byte *)b, bytes); }
int __cdecl _tcsnccmp(const char *a, const char *b, size_t characters) { return _mbsncmp((const byte *)a, (const byte *)b, characters); }
int __cdecl _tcsnicmp(const char *a, const char *b, size_t bytes) { return _mbsnbicmp((const byte *)a, (const byte *)b, bytes); }
int __cdecl _tcsncicmp(const char *a, const char *b, size_t characters) { return _mbsnicmp((const byte *)a, (const byte *)b, characters); }
int __cdecl _tcscoll(const char *a, const char *b) { return _mbscoll((const byte *)a, (const byte *)b); }
int __cdecl _tcsicoll(const char *a, const char *b) { return _mbsicoll((const byte *)a, (const byte *)b); }
int __cdecl _tcsncoll(const char *a, const char *b, size_t bytes) { return _mbsnbcoll((const byte *)a, (const byte *)b, bytes); }
int __cdecl _tcsnccoll(const char *a, const char *b, size_t characters) { return _mbsncoll((const byte *)a, (const byte *)b, characters); }
int __cdecl _tcsnicoll(const char *a, const char *b, size_t bytes) { return _mbsnbicoll((const byte *)a, (const byte *)b, bytes); }
int __cdecl _tcsncicoll(const char *a, const char *b, size_t characters) { return _mbsnicoll((const byte *)a, (const byte *)b, characters); }
char *__cdecl _tcsncat(char *to, const char *from, size_t bytes) { return (char *)_mbsnbcat((byte *)to, (const byte *)from, bytes); }
char *__cdecl _tcsnccat(char *to, const char *from, size_t characters) { return (char *)_mbsncat((byte *)to, (const byte *)from, characters); }
char *__cdecl _tcsncpy(char *to, const char *from, size_t bytes) { return (char *)_mbsnbcpy((byte *)to, (const byte *)from, bytes); }
char *__cdecl _tcsnccpy(char *to, const char *from, size_t characters) { return (char *)_mbsncpy((byte *)to, (const byte *)from, characters); }
char *__cdecl _tcsset(char *text, unsigned int c) { return (char *)_mbsset((byte *)text, c); }
char *__cdecl _tcsnset(char *text, unsigned int c, size_t bytes) { return (char *)_mbsnbset((byte *)text, c, bytes); }
char *__cdecl _tcsncset(char *text, unsigned int c, size_t characters) { return (char *)_mbsnset((byte *)text, c, characters); }
char *__cdecl _tcsrev(char *text) { return (char *)_mbsrev((byte *)text); }
char *__cdecl _tcslwr(char *text) { return (char *)_mbslwr((byte *)text); }
char *__cdecl _tcsupr(char *text) { return (char *)_mbsupr((byte *)text); }
size_t __cdecl _tcsclen(const char *text) { return _mbslen((const byte *)text); }
char *__cdecl _tcsspnp(const char *in, const char *any) { return (char *)_mbsspnp((const byte *)in, (const byte *)any); }
size_t __cdecl _tcsnbcnt(const char *text, size_t characters) { return _mbsnbcnt((const byte *)text, characters); }
size_t __cdecl _tcsnccnt(const char *text, size_t bytes) { return _mbsnccnt((const byte *)text, bytes); }
unsigned int __cdecl _tcsnextc(const char *text) { return _mbsnextc((const byte *)text); }
char *__cdecl _tcsinc(const char *at) { return (char *)_mbsinc((const byte *)at); }
char *__cdecl _tcsninc(const char *at, size_t characters) { return (char *)_mbsninc((const byte *)at, characters); }
char *__cdecl _tcsdec(const char *start, const char *at) { return (char *)_mbsdec((const byte *)start, (const byte *)at); }
size_t __cdecl _tclen(const char *c) { return _mbclen((const byte *)c); }
void __cdecl _tccpy(char *to, const char *from) { _mbccpy((byte *)to, (const byte *)from); }
