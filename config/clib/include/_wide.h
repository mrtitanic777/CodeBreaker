/* _wide.h -- wide characters in 32 bits: what wchar.h shares with the headers of the narrow ones. Each of them takes the part it asks for. */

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

#ifdef __cplusplus
}
#endif
