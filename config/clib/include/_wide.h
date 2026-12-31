/* _wide.h -- wide characters in 32 bits: what wchar.h shares with the headers of the narrow ones. Each of them takes the part it asks for. */

#include <stddef.h>

#if !defined(_LIB_16) && !defined(_WINT_T_DEFINED)
#define _WINT_T_DEFINED
#define _WCTYPE_T_DEFINED
typedef unsigned short wint_t;          /* a wide character, or WEOF */
typedef unsigned short wctype_t;        /* kinds of them */
#define WEOF ((wint_t)0xffff)
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(_LIB_16) && defined(_WIDE_KINDS) && !defined(_WCTYPE_DEFINED)
#define _WCTYPE_DEFINED
int _LIB_CALL iswalpha(wint_t c);
int _LIB_CALL iswupper(wint_t c);
int _LIB_CALL iswlower(wint_t c);
int _LIB_CALL iswdigit(wint_t c);
int _LIB_CALL iswxdigit(wint_t c);
int _LIB_CALL iswspace(wint_t c);
int _LIB_CALL iswpunct(wint_t c);
int _LIB_CALL iswalnum(wint_t c);
int _LIB_CALL iswprint(wint_t c);
int _LIB_CALL iswgraph(wint_t c);
int _LIB_CALL iswcntrl(wint_t c);
int _LIB_CALL iswascii(wint_t c);
int _LIB_CALL iswctype(wint_t c, wctype_t kinds);       /* is it of one of these kinds (ctype.h) */
int _LIB_CALL is_wctype(wint_t c, wctype_t kinds);
int _LIB_CALL isleadbyte(int c);
wchar_t _LIB_CALL towupper(wchar_t c);
wchar_t _LIB_CALL towlower(wchar_t c);
#endif

#if !defined(_LIB_16) && defined(_WIDE_TEXTS) && !defined(_WSTRING_DEFINED)
#define _WSTRING_DEFINED
size_t _LIB_CALL wcslen(const wchar_t *text);
wchar_t *_LIB_CALL wcscpy(wchar_t *to, const wchar_t *from);
wchar_t *_LIB_CALL wcsncpy(wchar_t *to, const wchar_t *from, size_t count);
wchar_t *_LIB_CALL wcscat(wchar_t *to, const wchar_t *from);
wchar_t *_LIB_CALL wcsncat(wchar_t *to, const wchar_t *from, size_t count);
int _LIB_CALL wcscmp(const wchar_t *a, const wchar_t *b);
int _LIB_CALL wcsncmp(const wchar_t *a, const wchar_t *b, size_t count);
int _LIB_CALL wcscoll(const wchar_t *a, const wchar_t *b);
size_t _LIB_CALL wcsxfrm(wchar_t *to, const wchar_t *from, size_t count);
wchar_t *_LIB_CALL wcschr(const wchar_t *in, wchar_t c);
wchar_t *_LIB_CALL wcsrchr(const wchar_t *in, wchar_t c);
wchar_t *_LIB_CALL wcsstr(const wchar_t *in, const wchar_t *text);
#define wcswcs wcsstr
wchar_t *_LIB_CALL wcspbrk(const wchar_t *in, const wchar_t *any);
size_t _LIB_CALL wcsspn(const wchar_t *in, const wchar_t *any);
size_t _LIB_CALL wcscspn(const wchar_t *in, const wchar_t *any);
wchar_t *_LIB_CALL wcstok(wchar_t *in, const wchar_t *between);
int _LIB_CALL _wcsicmp(const wchar_t *a, const wchar_t *b);            /* a letter is the same small and large */
int _LIB_CALL _wcsnicmp(const wchar_t *a, const wchar_t *b, size_t count);
int _LIB_CALL _wcsncoll(const wchar_t *a, const wchar_t *b, size_t count);
int _LIB_CALL _wcsicoll(const wchar_t *a, const wchar_t *b);
int _LIB_CALL _wcsnicoll(const wchar_t *a, const wchar_t *b, size_t count);
wchar_t *_LIB_CALL _wcsdup(const wchar_t *text);
wchar_t *_LIB_CALL _wcslwr(wchar_t *text);
wchar_t *_LIB_CALL _wcsupr(wchar_t *text);
wchar_t *_LIB_CALL _wcsrev(wchar_t *text);
wchar_t *_LIB_CALL _wcsset(wchar_t *text, wchar_t c);
wchar_t *_LIB_CALL _wcsnset(wchar_t *text, wchar_t c, size_t count);
#if !__STDC__                           /* the older names */
int _LIB_CALL wcsicmp(const wchar_t *a, const wchar_t *b);
int _LIB_CALL wcsnicmp(const wchar_t *a, const wchar_t *b, size_t count);
int _LIB_CALL wcsicoll(const wchar_t *a, const wchar_t *b);
wchar_t *_LIB_CALL wcsdup(const wchar_t *text);
wchar_t *_LIB_CALL wcslwr(wchar_t *text);
wchar_t *_LIB_CALL wcsupr(wchar_t *text);
wchar_t *_LIB_CALL wcsrev(wchar_t *text);
wchar_t *_LIB_CALL wcsset(wchar_t *text, wchar_t c);
wchar_t *_LIB_CALL wcsnset(wchar_t *text, wchar_t c, size_t count);
#endif
#endif

#if !defined(_LIB_16) && defined(_WIDE_NUMBERS) && !defined(_WSTDLIB_DEFINED)
#define _WSTDLIB_DEFINED
long _LIB_CALL wcstol(const wchar_t *text, wchar_t **end, int base);
unsigned long _LIB_CALL wcstoul(const wchar_t *text, wchar_t **end, int base);
double _LIB_CALL wcstod(const wchar_t *text, wchar_t **end);
int _LIB_CALL _wtoi(const wchar_t *text);
long _LIB_CALL _wtol(const wchar_t *text);
wchar_t *_LIB_CALL _itow(int number, wchar_t *to, int base);
wchar_t *_LIB_CALL _ltow(long number, wchar_t *to, int base);
wchar_t *_LIB_CALL _ultow(unsigned long number, wchar_t *to, int base);
#endif

#if !defined(_LIB_16) && defined(_WIDE_STREAMS) && defined(_INC_STDIO) && !defined(_WSTDIO_DEFINED)
#define _WSTDIO_DEFINED
/* In a file of text a wide character is one byte, in a binary one it is two. */
wint_t _LIB_CALL fgetwc(FILE *stream);
wint_t _LIB_CALL getwc(FILE *stream);
wint_t _LIB_CALL getwchar(void);
wint_t _LIB_CALL ungetwc(wint_t c, FILE *stream);
wint_t _LIB_CALL fputwc(wint_t c, FILE *stream);
wint_t _LIB_CALL putwc(wint_t c, FILE *stream);
wint_t _LIB_CALL putwchar(wint_t c);
wchar_t *_LIB_CALL fgetws(wchar_t *to, int size, FILE *stream);
int _LIB_CALL fputws(const wchar_t *text, FILE *stream);
int _LIB_CALL wprintf(const wchar_t *format, ...);      /* %s and %c are wide here, %S and %C narrow */
int _LIB_CALL fwprintf(FILE *stream, const wchar_t *format, ...);
int _LIB_CALL swprintf(wchar_t *to, const wchar_t *format, ...);
int _LIB_CALL vwprintf(const wchar_t *format, va_list more);
int _LIB_CALL vfwprintf(FILE *stream, const wchar_t *format, va_list more);
int _LIB_CALL vswprintf(wchar_t *to, const wchar_t *format, va_list more);
int _LIB_CALL wscanf(const wchar_t *format, ...);
int _LIB_CALL fwscanf(FILE *stream, const wchar_t *format, ...);
int _LIB_CALL swscanf(const wchar_t *from, const wchar_t *format, ...);
int _LIB_CALL _snwprintf(wchar_t *to, size_t size, const wchar_t *format, ...);
int _LIB_CALL _vsnwprintf(wchar_t *to, size_t size, const wchar_t *format, va_list more);
wchar_t *_LIB_CALL _getws(wchar_t *to);
int _LIB_CALL _putws(const wchar_t *text);
wint_t _LIB_CALL _fgetwchar(void);
wint_t _LIB_CALL _fputwchar(wint_t c);
#endif

#if !defined(_LIB_16) && defined(_WIDE_STREAMS) && defined(_INC_STDIO) && !defined(_WSTDIOP_DEFINED)
#define _WSTDIOP_DEFINED
FILE *_LIB_CALL _wfopen(const wchar_t *path, const wchar_t *mode);
FILE *_LIB_CALL _wfsopen(const wchar_t *path, const wchar_t *mode, int share);
FILE *_LIB_CALL _wfreopen(const wchar_t *path, const wchar_t *mode, FILE *stream);
FILE *_LIB_CALL _wfdopen(int file, const wchar_t *mode);
FILE *_LIB_CALL _wpopen(const wchar_t *command, const wchar_t *mode);
wchar_t *_LIB_CALL _wtempnam(const wchar_t *folder, const wchar_t *begins);
wchar_t *_LIB_CALL _wtmpnam(wchar_t *to);
#ifndef _WPERROR_DEFINED
#define _WPERROR_DEFINED
void _LIB_CALL _wperror(const wchar_t *before);
#endif
#ifndef _WREMOVE_DEFINED
#define _WREMOVE_DEFINED
int _LIB_CALL _wremove(const wchar_t *path);
#endif
#endif

#if !defined(_LIB_16) && defined(_WIDE_NUMBERS) && !defined(_WSTDLIBP_DEFINED)
#define _WSTDLIBP_DEFINED
wchar_t *_LIB_CALL _wgetenv(const wchar_t *name);
int _LIB_CALL _wputenv(const wchar_t *text);            /* L"NAME=value"; the narrow environment gets it, too */
int _LIB_CALL _wsystem(const wchar_t *command);
wchar_t *_LIB_CALL _wfullpath(wchar_t *to, const wchar_t *path, size_t size);
void _LIB_CALL _wmakepath(wchar_t *path, const wchar_t *drive, const wchar_t *folder, const wchar_t *name, const wchar_t *extension);
void _LIB_CALL _wsplitpath(const wchar_t *path, wchar_t *drive, wchar_t *folder, wchar_t *name, wchar_t *extension);
void _LIB_CALL _wsearchenv(const wchar_t *name, const wchar_t *variable, wchar_t *path);
#ifndef _WPERROR_DEFINED
#define _WPERROR_DEFINED
void _LIB_CALL _wperror(const wchar_t *before);
#endif
#endif

#if !defined(_LIB_16) && defined(_WIDE_FILES) && !defined(_WIO_DEFINED)
#define _WIO_DEFINED
#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
typedef long time_t;
#endif
#ifndef _FSIZE_T_DEFINED
#define _FSIZE_T_DEFINED
typedef unsigned long _fsize_t;
#endif
#ifndef _WFINDDATA_T_DEFINED
#define _WFINDDATA_T_DEFINED
struct _wfinddata_t {
    unsigned attrib;
    time_t time_create;                 /* -1: not known */
    time_t time_access;
    time_t time_write;
    _fsize_t size;
    wchar_t name[260];
};
#endif
int _LIB_CALL _wopen(const wchar_t *path, int how, ...);
int _LIB_CALL _wsopen(const wchar_t *path, int how, int share, ...);
int _LIB_CALL _wcreat(const wchar_t *path, int may);
int _LIB_CALL _waccess(const wchar_t *path, int how);
int _LIB_CALL _wchmod(const wchar_t *path, int may);
int _LIB_CALL _wunlink(const wchar_t *path);
int _LIB_CALL _wrename(const wchar_t *from, const wchar_t *to);
long _LIB_CALL _wfindfirst(const wchar_t *path, struct _wfinddata_t *found);
int _LIB_CALL _wfindnext(long search, struct _wfinddata_t *found);
wchar_t *_LIB_CALL _wmktemp(wchar_t *name);
#ifndef _WREMOVE_DEFINED
#define _WREMOVE_DEFINED
int _LIB_CALL _wremove(const wchar_t *path);
#endif
#endif

#if !defined(_LIB_16) && defined(_WIDE_FOLDERS) && !defined(_WDIRECT_DEFINED)
#define _WDIRECT_DEFINED
int _LIB_CALL _wmkdir(const wchar_t *path);
int _LIB_CALL _wrmdir(const wchar_t *path);
int _LIB_CALL _wchdir(const wchar_t *path);
wchar_t *_LIB_CALL _wgetcwd(wchar_t *to, int size);             /* `size` in characters */
wchar_t *_LIB_CALL _wgetdcwd(int drive, wchar_t *to, int size);
#endif

#if !defined(_LIB_16) && defined(_WIDE_ABOUT) && !defined(_WSTAT_DEFINED)
#define _WSTAT_DEFINED
struct _stat;
int _LIB_CALL _wstat(const wchar_t *path, struct _stat *about);
#endif

#if !defined(_LIB_16) && defined(_WIDE_COUNTRY) && !defined(_WLOCALE_DEFINED)
#define _WLOCALE_DEFINED
wchar_t *_LIB_CALL _wsetlocale(int category, const wchar_t *name);
#endif

#if !defined(_LIB_16) && defined(_WIDE_TIMES) && !defined(_WTIME_DEFINED)
#define _WTIME_DEFINED
#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
typedef long time_t;
#endif
struct tm;
wchar_t *_LIB_CALL _wasctime(const struct tm *when);
wchar_t *_LIB_CALL _wctime(const time_t *when);
size_t _LIB_CALL wcsftime(wchar_t *to, size_t size, const char *format, const struct tm *when);         /* (the format is a narrow text) */
wchar_t *_LIB_CALL _wstrdate(wchar_t *to);
wchar_t *_LIB_CALL _wstrtime(wchar_t *to);
#endif

#if !defined(_LIB_16) && defined(_WIDE_PROGRAMS) && !defined(_WPROCESS_DEFINED)
#define _WPROCESS_DEFINED
int _LIB_CALL _wspawnl(int mode, const wchar_t *path, const wchar_t *word, ...);
int _LIB_CALL _wspawnle(int mode, const wchar_t *path, const wchar_t *word, ...);
int _LIB_CALL _wspawnlp(int mode, const wchar_t *path, const wchar_t *word, ...);
int _LIB_CALL _wspawnlpe(int mode, const wchar_t *path, const wchar_t *word, ...);
int _LIB_CALL _wspawnv(int mode, const wchar_t *path, const wchar_t *const *words);
int _LIB_CALL _wspawnve(int mode, const wchar_t *path, const wchar_t *const *words, const wchar_t *const *variables);
int _LIB_CALL _wspawnvp(int mode, const wchar_t *path, const wchar_t *const *words);
int _LIB_CALL _wspawnvpe(int mode, const wchar_t *path, const wchar_t *const *words, const wchar_t *const *variables);
int _LIB_CALL _wexecl(const wchar_t *path, const wchar_t *word, ...);
int _LIB_CALL _wexecle(const wchar_t *path, const wchar_t *word, ...);
int _LIB_CALL _wexeclp(const wchar_t *path, const wchar_t *word, ...);
int _LIB_CALL _wexeclpe(const wchar_t *path, const wchar_t *word, ...);
int _LIB_CALL _wexecv(const wchar_t *path, const wchar_t *const *words);
int _LIB_CALL _wexecve(const wchar_t *path, const wchar_t *const *words, const wchar_t *const *variables);
int _LIB_CALL _wexecvp(const wchar_t *path, const wchar_t *const *words);
int _LIB_CALL _wexecvpe(const wchar_t *path, const wchar_t *const *words, const wchar_t *const *variables);
#endif

#ifdef __cplusplus
}
#endif
