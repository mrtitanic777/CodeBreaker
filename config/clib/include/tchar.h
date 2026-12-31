/* tchar.h -- one name for a function on texts, whatever their characters are: of one byte; with _MBCS of one or two (mbstring.h); with _UNICODE
   wide ones. In 16 bits there is only the first. */
#ifndef _INC_TCHAR
#define _INC_TCHAR

#include <_library.h>
#include <stddef.h>

/* Which of the names a macro stands for. */
#if defined(_UNICODE) && !defined(_LIB_16)
#include <wchar.h>
#define _TCHAR_OF(narrow, wide) wide
#define _TCHAR_KIND(narrow, multibyte, wide) wide
#define _TCHAR_TEXT(narrow, common, multibyte, wide) wide
#elif defined(_MBCS) && !defined(_LIB_16)
#include <mbctype.h>
#include <mbstring.h>
#define _TCHAR_OF(narrow, wide) narrow
#define _TCHAR_KIND(narrow, multibyte, wide) multibyte
#ifdef _MB_MAP_DIRECT                   /* those of mbstring.h themselves, whose texts are of unsigned char */
#define _TCHAR_TEXT(narrow, common, multibyte, wide) multibyte
#else
#define _TCHAR_TEXT(narrow, common, multibyte, wide) common
#endif
#else
#include <string.h>
#define _TCHAR_OF(narrow, wide) narrow
#define _TCHAR_KIND(narrow, multibyte, wide) narrow
#define _TCHAR_TEXT(narrow, common, multibyte, wide) narrow
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the characters */

#ifndef __TCHAR_DEFINED
#define __TCHAR_DEFINED
#if defined(_UNICODE) && !defined(_LIB_16)
typedef wchar_t _TCHAR, _TSCHAR, _TUCHAR, _TXCHAR;
typedef wint_t _TINT;
#else
typedef char _TCHAR;
typedef signed char _TSCHAR;
typedef unsigned char _TUCHAR;
#if defined(_MBCS) && !defined(_LIB_16)
typedef unsigned char _TXCHAR;          /* as mbstring.h has them */
typedef unsigned int _TINT;
#else
typedef char _TXCHAR;
typedef int _TINT;
#endif
#endif
#endif
#ifndef _TCHAR_DEFINED
#define _TCHAR_DEFINED
#if !__STDC__
typedef _TCHAR TCHAR;
#endif
#endif

#if defined(_UNICODE) && !defined(_LIB_16)
#define __T(x) L##x
#else
#define __T(x) x
#endif
#define _T(x) __T(x)
#define _TEXT(x) __T(x)
#define _TEOF _TCHAR_OF(EOF, WEOF)

/* ---- the program */

#define _tmain _TCHAR_OF(main, wmain)
#define _tWinMain _TCHAR_OF(WinMain, wWinMain)
#define _tenviron _TCHAR_OF(_environ, _wenviron)
#define _tgetenv _TCHAR_OF(getenv, _wgetenv)
#define _tputenv _TCHAR_OF(_putenv, _wputenv)
#define _tsystem _TCHAR_OF(system, _wsystem)
#define _texecl _TCHAR_OF(_execl, _wexecl)
#define _texecle _TCHAR_OF(_execle, _wexecle)
#define _texeclp _TCHAR_OF(_execlp, _wexeclp)
#define _texeclpe _TCHAR_OF(_execlpe, _wexeclpe)
#define _texecv _TCHAR_OF(_execv, _wexecv)
#define _texecve _TCHAR_OF(_execve, _wexecve)
#define _texecvp _TCHAR_OF(_execvp, _wexecvp)
#define _texecvpe _TCHAR_OF(_execvpe, _wexecvpe)
#define _tspawnl _TCHAR_OF(_spawnl, _wspawnl)
#define _tspawnle _TCHAR_OF(_spawnle, _wspawnle)
#define _tspawnlp _TCHAR_OF(_spawnlp, _wspawnlp)
#define _tspawnlpe _TCHAR_OF(_spawnlpe, _wspawnlpe)
#define _tspawnv _TCHAR_OF(_spawnv, _wspawnv)
#define _tspawnve _TCHAR_OF(_spawnve, _wspawnve)
#define _tspawnvp _TCHAR_OF(_spawnvp, _wspawnvp)
#define _tspawnvpe _TCHAR_OF(_spawnvpe, _wspawnvpe)
#define _tperror _TCHAR_OF(perror, _wperror)
#define _tsetlocale _TCHAR_OF(setlocale, _wsetlocale)

/* ---- streams */

#define _tprintf _TCHAR_OF(printf, wprintf)
#define _ftprintf _TCHAR_OF(fprintf, fwprintf)
#define _stprintf _TCHAR_OF(sprintf, swprintf)
#define _sntprintf _TCHAR_OF(_snprintf, _snwprintf)
#define _vtprintf _TCHAR_OF(vprintf, vwprintf)
#define _vftprintf _TCHAR_OF(vfprintf, vfwprintf)
#define _vstprintf _TCHAR_OF(vsprintf, vswprintf)
#define _vsntprintf _TCHAR_OF(_vsnprintf, _vsnwprintf)
#define _tscanf _TCHAR_OF(scanf, wscanf)
#define _ftscanf _TCHAR_OF(fscanf, fwscanf)
#define _stscanf _TCHAR_OF(sscanf, swscanf)
#define _fgettc _TCHAR_OF(fgetc, fgetwc)
#define _fgettchar _TCHAR_OF(_fgetchar, _fgetwchar)
#define _fgetts _TCHAR_OF(fgets, fgetws)
#define _fputtc _TCHAR_OF(fputc, fputwc)
#define _fputtchar _TCHAR_OF(_fputchar, _fputwchar)
#define _fputts _TCHAR_OF(fputs, fputws)
#define _gettc _TCHAR_OF(getc, getwc)
#define _gettchar _TCHAR_OF(getchar, getwchar)
#define _getts _TCHAR_OF(gets, _getws)
#define _puttc _TCHAR_OF(putc, putwc)
#define _puttchar _TCHAR_OF(putchar, putwchar)
#define _putts _TCHAR_OF(puts, _putws)
#define _ungettc _TCHAR_OF(ungetc, ungetwc)
#define _tfopen _TCHAR_OF(fopen, _wfopen)
#define _tfsopen _TCHAR_OF(_fsopen, _wfsopen)
#define _tfreopen _TCHAR_OF(freopen, _wfreopen)
#define _tfdopen _TCHAR_OF(_fdopen, _wfdopen)
#define _tpopen _TCHAR_OF(_popen, _wpopen)

/* ---- files and folders */

#define _topen _TCHAR_OF(_open, _wopen)
#define _tsopen _TCHAR_OF(_sopen, _wsopen)
#define _tcreat _TCHAR_OF(_creat, _wcreat)
#define _taccess _TCHAR_OF(_access, _waccess)
#define _tchmod _TCHAR_OF(_chmod, _wchmod)
#define _tstat _TCHAR_OF(_stat, _wstat)
#define _tutime _TCHAR_OF(_utime, _wutime)
#define _tremove _TCHAR_OF(remove, _wremove)
#define _tunlink _TCHAR_OF(_unlink, _wunlink)
#define _trename _TCHAR_OF(rename, _wrename)
#define _tfinddata_t _TCHAR_OF(_finddata_t, _wfinddata_t)
#define _tfindfirst _TCHAR_OF(_findfirst, _wfindfirst)
#define _tfindnext _TCHAR_OF(_findnext, _wfindnext)
#define _tmktemp _TCHAR_OF(_mktemp, _wmktemp)
#define _ttempnam _TCHAR_OF(_tempnam, _wtempnam)
#define _ttmpnam _TCHAR_OF(tmpnam, _wtmpnam)
#define _tchdir _TCHAR_OF(_chdir, _wchdir)
#define _tgetcwd _TCHAR_OF(_getcwd, _wgetcwd)
#define _tgetdcwd _TCHAR_OF(_getdcwd, _wgetdcwd)
#define _tmkdir _TCHAR_OF(_mkdir, _wmkdir)
#define _trmdir _TCHAR_OF(_rmdir, _wrmdir)
#define _tfullpath _TCHAR_OF(_fullpath, _wfullpath)
#define _tmakepath _TCHAR_OF(_makepath, _wmakepath)
#define _tsplitpath _TCHAR_OF(_splitpath, _wsplitpath)
#define _tsearchenv _TCHAR_OF(_searchenv, _wsearchenv)

/* ---- times and numbers */

#define _tasctime _TCHAR_OF(asctime, _wasctime)
#define _tctime _TCHAR_OF(ctime, _wctime)
#define _tcsftime _TCHAR_OF(strftime, wcsftime)
#define _tstrdate _TCHAR_OF(_strdate, _wstrdate)
#define _tstrtime _TCHAR_OF(_strtime, _wstrtime)
#define _tcstod _TCHAR_OF(strtod, wcstod)
#define _tcstol _TCHAR_OF(strtol, wcstol)
#define _tcstoul _TCHAR_OF(strtoul, wcstoul)
#define _ttoi _TCHAR_OF(atoi, _wtoi)
#define _ttol _TCHAR_OF(atol, _wtol)
#define _itot _TCHAR_OF(_itoa, _itow)
#define _ltot _TCHAR_OF(_ltoa, _ltow)
#define _ultot _TCHAR_OF(_ultoa, _ultow)

/* ---- kinds of characters */

#define _istalnum _TCHAR_KIND(isalnum, _ismbcalnum, iswalnum)
#define _istalpha _TCHAR_KIND(isalpha, _ismbcalpha, iswalpha)
#define _istdigit _TCHAR_KIND(isdigit, _ismbcdigit, iswdigit)
#define _istgraph _TCHAR_KIND(isgraph, _ismbcgraph, iswgraph)
#define _istlower _TCHAR_KIND(islower, _ismbclower, iswlower)
#define _istprint _TCHAR_KIND(isprint, _ismbcprint, iswprint)
#define _istpunct _TCHAR_KIND(ispunct, _ismbcpunct, iswpunct)
#define _istspace _TCHAR_KIND(isspace, _ismbcspace, iswspace)
#define _istupper _TCHAR_KIND(isupper, _ismbcupper, iswupper)
#define _totlower _TCHAR_KIND(tolower, _mbctolower, towlower)
#define _totupper _TCHAR_KIND(toupper, _mbctoupper, towupper)
#define _istascii _TCHAR_OF(__isascii, iswascii)
#define _istcntrl _TCHAR_OF(iscntrl, iswcntrl)
#define _istxdigit _TCHAR_OF(isxdigit, iswxdigit)
#ifndef _LIB_16
#if defined(_MBCS) && !defined(_UNICODE)
#define _istlegal _ismbclegal
#define _istlead _ismbblead
#define _istleadbyte isleadbyte
#else
#define _istlegal(c) (1)
#define _istlead(c) (0)
#define _istleadbyte(c) (0)
#endif
#endif

/* ---- texts. With "nc" the number is one of characters, without the c one of bytes. */

#define _tcslen _TCHAR_OF(strlen, wcslen)
#define _tcscpy _TCHAR_OF(strcpy, wcscpy)
#define _tcscat _TCHAR_OF(strcat, wcscat)
#define _tcsdup _TCHAR_OF(_strdup, _wcsdup)
#define _tcsxfrm _TCHAR_OF(strxfrm, wcsxfrm)

#ifndef _LIB_16
#if defined(_MBCS) && !defined(_UNICODE)
#ifndef _MB_MAP_DIRECT
/* As those of mbstring.h, for texts of plain char. */
char *_LIB_CALL _tcschr(const char *in, unsigned int c);
char *_LIB_CALL _tcsrchr(const char *in, int c);
char *_LIB_CALL _tcsstr(const char *in, const char *what);
size_t _LIB_CALL _tcsspn(const char *in, const char *any);
size_t _LIB_CALL _tcscspn(const char *in, const char *any);
char *_LIB_CALL _tcspbrk(const char *in, const char *any);
char *_LIB_CALL _tcstok(char *in, const char *between);
int _LIB_CALL _tcscmp(const char *a, const char *b);
int _LIB_CALL _tcsicmp(const char *a, const char *b);
int _LIB_CALL _tcsncmp(const char *a, const char *b, size_t bytes);
int _LIB_CALL _tcsnccmp(const char *a, const char *b, size_t characters);
int _LIB_CALL _tcsnicmp(const char *a, const char *b, size_t bytes);
int _LIB_CALL _tcsncicmp(const char *a, const char *b, size_t characters);
int _LIB_CALL _tcscoll(const char *a, const char *b);
int _LIB_CALL _tcsicoll(const char *a, const char *b);
int _LIB_CALL _tcsncoll(const char *a, const char *b, size_t bytes);
int _LIB_CALL _tcsnccoll(const char *a, const char *b, size_t characters);
int _LIB_CALL _tcsnicoll(const char *a, const char *b, size_t bytes);
int _LIB_CALL _tcsncicoll(const char *a, const char *b, size_t characters);
char *_LIB_CALL _tcsncat(char *to, const char *from, size_t bytes);
char *_LIB_CALL _tcsnccat(char *to, const char *from, size_t characters);
char *_LIB_CALL _tcsncpy(char *to, const char *from, size_t bytes);
char *_LIB_CALL _tcsnccpy(char *to, const char *from, size_t characters);
char *_LIB_CALL _tcsset(char *text, unsigned int c);
char *_LIB_CALL _tcsnset(char *text, unsigned int c, size_t bytes);
char *_LIB_CALL _tcsncset(char *text, unsigned int c, size_t characters);
char *_LIB_CALL _tcsrev(char *text);
char *_LIB_CALL _tcslwr(char *text);
char *_LIB_CALL _tcsupr(char *text);
size_t _LIB_CALL _tcsclen(const char *text);
char *_LIB_CALL _tcsspnp(const char *in, const char *any);
size_t _LIB_CALL _tcsnbcnt(const char *text, size_t characters);
size_t _LIB_CALL _tcsnccnt(const char *text, size_t bytes);
unsigned int _LIB_CALL _tcsnextc(const char *text);
char *_LIB_CALL _tcsinc(const char *at);
char *_LIB_CALL _tcsninc(const char *at, size_t characters);
char *_LIB_CALL _tcsdec(const char *start, const char *at);
size_t _LIB_CALL _tclen(const char *c);
void _LIB_CALL _tccpy(char *to, const char *from);
#endif
#else
/* From character to character: those of one byte or one wide character each. */
#ifdef _UNICODE
#define _TCHAR_EACH(name) _wcs##name
#else
#define _TCHAR_EACH(name) _str##name
#endif
__inline _TCHAR *_LIB_CALL _TCHAR_EACH(inc)(const _TCHAR *at) { return (_TCHAR *)at + 1; }
__inline _TCHAR *_LIB_CALL _TCHAR_EACH(ninc)(const _TCHAR *at, size_t characters) { return (_TCHAR *)at + characters; }
__inline _TCHAR *_LIB_CALL _TCHAR_EACH(dec)(const _TCHAR *start, const _TCHAR *at) {
    start = at - 1;
    return (_TCHAR *)start;
}
__inline unsigned int _LIB_CALL _TCHAR_EACH(nextc)(const _TCHAR *text) { return (unsigned int)*text; }
__inline size_t _LIB_CALL _TCHAR_EACH(ncnt)(const _TCHAR *text, size_t count) {
    size_t length = 0;
    while (length < count && text[length] != 0) ++length;
    return length;
}
__inline _TCHAR *_LIB_CALL _TCHAR_EACH(spnp)(const _TCHAR *in, const _TCHAR *any) {
    in += _TCHAR_OF(strspn, wcsspn)(in, any);
    return *in != 0 ? (_TCHAR *)in : 0;
}
__inline size_t _LIB_CALL _tclen(const _TCHAR *c) { return (size_t)(c + 1 - c); }
__inline void _LIB_CALL _tccpy(_TCHAR *to, const _TCHAR *from) { *to = *from; }
__inline int _LIB_CALL _tccmp(const _TCHAR *a, const _TCHAR *b) { return (int)(_TUCHAR)*a - (int)(_TUCHAR)*b; }
#undef _TCHAR_EACH
#endif
#endif

#define _tcschr _TCHAR_TEXT(strchr, _tcschr, _mbschr, wcschr)
#define _tcsrchr _TCHAR_TEXT(strrchr, _tcsrchr, _mbsrchr, wcsrchr)
#define _tcsstr _TCHAR_TEXT(strstr, _tcsstr, _mbsstr, wcsstr)
#define _tcsspn _TCHAR_TEXT(strspn, _tcsspn, _mbsspn, wcsspn)
#define _tcscspn _TCHAR_TEXT(strcspn, _tcscspn, _mbscspn, wcscspn)
#define _tcspbrk _TCHAR_TEXT(strpbrk, _tcspbrk, _mbspbrk, wcspbrk)
#define _tcstok _TCHAR_TEXT(strtok, _tcstok, _mbstok, wcstok)
#define _tcscmp _TCHAR_TEXT(strcmp, _tcscmp, _mbscmp, wcscmp)
#define _tcsicmp _TCHAR_TEXT(_stricmp, _tcsicmp, _mbsicmp, _wcsicmp)
#define _tcsncmp _TCHAR_TEXT(strncmp, _tcsncmp, _mbsnbcmp, wcsncmp)
#define _tcsnccmp _TCHAR_TEXT(strncmp, _tcsnccmp, _mbsncmp, wcsncmp)
#define _tcsnicmp _TCHAR_TEXT(_strnicmp, _tcsnicmp, _mbsnbicmp, _wcsnicmp)
#define _tcsncicmp _TCHAR_TEXT(_strnicmp, _tcsncicmp, _mbsnicmp, _wcsnicmp)
#define _tcscoll _TCHAR_TEXT(strcoll, _tcscoll, _mbscoll, wcscoll)
#define _tcsicoll _TCHAR_TEXT(_stricoll, _tcsicoll, _mbsicoll, _wcsicoll)
#define _tcsncoll _TCHAR_TEXT(_strncoll, _tcsncoll, _mbsnbcoll, _wcsncoll)
#define _tcsnccoll _TCHAR_TEXT(_strncoll, _tcsnccoll, _mbsncoll, _wcsncoll)
#define _tcsnicoll _TCHAR_TEXT(_strnicoll, _tcsnicoll, _mbsnbicoll, _wcsnicoll)
#define _tcsncicoll _TCHAR_TEXT(_strnicoll, _tcsncicoll, _mbsnicoll, _wcsnicoll)
#define _tcsncat _TCHAR_TEXT(strncat, _tcsncat, _mbsnbcat, wcsncat)
#define _tcsnccat _TCHAR_TEXT(strncat, _tcsnccat, _mbsncat, wcsncat)
#define _tcsncpy _TCHAR_TEXT(strncpy, _tcsncpy, _mbsnbcpy, wcsncpy)
#define _tcsnccpy _TCHAR_TEXT(strncpy, _tcsnccpy, _mbsncpy, wcsncpy)
#define _tcsset _TCHAR_TEXT(_strset, _tcsset, _mbsset, _wcsset)
#define _tcsnset _TCHAR_TEXT(_strnset, _tcsnset, _mbsnbset, _wcsnset)
#define _tcsncset _TCHAR_TEXT(_strnset, _tcsncset, _mbsnset, _wcsnset)
#define _tcsrev _TCHAR_TEXT(_strrev, _tcsrev, _mbsrev, _wcsrev)
#define _tcslwr _TCHAR_TEXT(_strlwr, _tcslwr, _mbslwr, _wcslwr)
#define _tcsupr _TCHAR_TEXT(_strupr, _tcsupr, _mbsupr, _wcsupr)
#define _tcsclen _TCHAR_TEXT(strlen, _tcsclen, _mbslen, wcslen)
#ifndef _LIB_16
#define _tcsspnp _TCHAR_TEXT(_strspnp, _tcsspnp, _mbsspnp, _wcsspnp)
#define _tcsnbcnt _TCHAR_TEXT(_strncnt, _tcsnbcnt, _mbsnbcnt, _wcsncnt)
#define _tcsnccnt _TCHAR_TEXT(_strncnt, _tcsnccnt, _mbsnccnt, _wcsncnt)
#define _tcsnextc _TCHAR_TEXT(_strnextc, _tcsnextc, _mbsnextc, _wcsnextc)
#define _tcsinc _TCHAR_TEXT(_strinc, _tcsinc, _mbsinc, _wcsinc)
#define _tcsninc _TCHAR_TEXT(_strninc, _tcsninc, _mbsninc, _wcsninc)
#define _tcsdec _TCHAR_TEXT(_strdec, _tcsdec, _mbsdec, _wcsdec)
#if defined(_MBCS) && !defined(_UNICODE)
#ifdef _MB_MAP_DIRECT
#define _tclen _mbclen
#define _tccpy _mbccpy
#endif
#define _tccmp(a, b) _tcsnccmp(a, b, 1)
#endif
#endif

/* The same for texts that a far pointer leads to. */
#ifdef _LIB_16
#define _ftcscat _fstrcat
#define _ftcschr _fstrchr
#define _ftcscmp _fstrcmp
#define _ftcscpy _fstrcpy
#define _ftcscspn _fstrcspn
#define _ftcslen _fstrlen
#define _ftcsncat _fstrncat
#define _ftcsncmp _fstrncmp
#define _ftcsncpy _fstrncpy
#define _ftcspbrk _fstrpbrk
#define _ftcsrchr _fstrrchr
#define _ftcsspn _fstrspn
#define _ftcsstr _fstrstr
#define _ftcstok _fstrtok
#define _ftcsdup _fstrdup
#define _ftcsicmp _fstricmp
#define _ftcsnicmp _fstrnicmp
#define _ftcsnset _fstrnset
#define _ftcsrev _fstrrev
#define _ftcsset _fstrset
#define _ftcslwr _fstrlwr
#define _ftcsupr _fstrupr
#else
#define _ftcscat _tcscat
#define _ftcscpy _tcscpy
#define _ftcslen _tcslen
#define _ftcsdup _tcsdup
#define _ftcschr _tcschr
#define _ftcsrchr _tcsrchr
#define _ftcsstr _tcsstr
#define _ftcsspn _tcsspn
#define _ftcscspn _tcscspn
#define _ftcspbrk _tcspbrk
#define _ftcstok _tcstok
#define _ftcscmp _tcscmp
#define _ftcsicmp _tcsicmp
#define _ftcsncmp _tcsncmp
#define _ftcsnccmp _tcsnccmp
#define _ftcsnicmp _tcsnicmp
#define _ftcsncicmp _tcsncicmp
#define _ftcscoll _tcscoll
#define _ftcsicoll _tcsicoll
#define _ftcsncoll _tcsncoll
#define _ftcsnccoll _tcsnccoll
#define _ftcsnicoll _tcsnicoll
#define _ftcsncicoll _tcsncicoll
#define _ftcsncat _tcsncat
#define _ftcsnccat _tcsnccat
#define _ftcsncpy _tcsncpy
#define _ftcsnccpy _tcsnccpy
#define _ftcsset _tcsset
#define _ftcsnset _tcsnset
#define _ftcsncset _tcsncset
#define _ftcsrev _tcsrev
#define _ftcslwr _tcslwr
#define _ftcsupr _tcsupr
#define _ftcsclen _tcsclen
#define _ftcsspnp _tcsspnp
#define _ftcsnbcnt _tcsnbcnt
#define _ftcsnccnt _tcsnccnt
#define _ftcsnextc _tcsnextc
#define _ftcsinc _tcsinc
#define _ftcsninc _tcsninc
#define _ftcsdec _tcsdec
#endif

#ifdef __cplusplus
}
#endif

#endif
