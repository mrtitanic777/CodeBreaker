/* string.h -- texts that end with 0, and blocks of bytes. */
#ifndef _INC_STRING
#define _INC_STRING

#include <stddef.h>
#define _WIDE_TEXTS
#include <_wide.h>

#ifdef __cplusplus
extern "C" {
#endif

void *_LIB_CALL memcpy(void *to, const void *from, size_t count);
void *_LIB_CALL memmove(void *to, const void *from, size_t count);      /* the two may overlap */
void *_LIB_CALL memset(void *to, int byte, size_t count);
int _LIB_CALL memcmp(const void *a, const void *b, size_t count);
void *_LIB_CALL memchr(const void *in, int byte, size_t count);

size_t _LIB_CALL strlen(const char *text);
char *_LIB_CALL strcpy(char *to, const char *from);
char *_LIB_CALL strncpy(char *to, const char *from, size_t count);
char *_LIB_CALL strcat(char *to, const char *from);
char *_LIB_CALL strncat(char *to, const char *from, size_t count);
int _LIB_CALL strcmp(const char *a, const char *b);
int _LIB_CALL strncmp(const char *a, const char *b, size_t count);
int _LIB_CALL strcoll(const char *a, const char *b);
size_t _LIB_CALL strxfrm(char *to, const char *from, size_t count);

char *_LIB_CALL strchr(const char *in, int c);
char *_LIB_CALL strrchr(const char *in, int c);
char *_LIB_CALL strstr(const char *in, const char *text);
char *_LIB_CALL strpbrk(const char *in, const char *any);
size_t _LIB_CALL strspn(const char *in, const char *any);
size_t _LIB_CALL strcspn(const char *in, const char *any);
char *_LIB_CALL strtok(char *in, const char *between);

char *_LIB_CALL strerror(int error);
char *_LIB_CALL _strerror(const char *before);

/* ---- not in standard C */

int _LIB_CALL _stricmp(const char *a, const char *b);                   /* a letter is the same small and large */
int _LIB_CALL _strcmpi(const char *a, const char *b);
int _LIB_CALL _strnicmp(const char *a, const char *b, size_t count);
#ifndef _LIB_16
int _LIB_CALL _strncoll(const char *a, const char *b, size_t count);
int _LIB_CALL _stricoll(const char *a, const char *b);
int _LIB_CALL _strnicoll(const char *a, const char *b, size_t count);
#ifndef _NLSCMPERROR
#define _NLSCMPERROR 2147483647             /* what these give for what cannot be compared (as those of mbstring.h) */
#endif
#endif
int _LIB_CALL _memicmp(const void *a, const void *b, unsigned int count);
void *_LIB_CALL _memccpy(void *to, const void *from, int last, unsigned int count);
char *_LIB_CALL _strdup(const char *text);
char *_LIB_CALL _strlwr(char *text);
char *_LIB_CALL _strupr(char *text);
char *_LIB_CALL _strrev(char *text);
char *_LIB_CALL _strset(char *text, int c);
char *_LIB_CALL _strnset(char *text, int c, size_t count);

#ifdef _LIB_16
void __cdecl _movedata(unsigned int from_segment, unsigned int from, unsigned int to_segment, unsigned int to, unsigned int count);
/* The same with far pointers. In every memory model they are far functions, too. */
void __far *__far __cdecl _fmemcpy(void __far *to, const void __far *from, size_t count);
void __far *__far __cdecl _fmemmove(void __far *to, const void __far *from, size_t count);
void __far *__far __cdecl _fmemset(void __far *to, int byte, size_t count);
int __far __cdecl _fmemcmp(const void __far *a, const void __far *b, size_t count);
int __far __cdecl _fmemicmp(const void __far *a, const void __far *b, unsigned int count);
void __far *__far __cdecl _fmemchr(const void __far *in, int byte, size_t count);
void __far *__far __cdecl _fmemccpy(void __far *to, const void __far *from, int last, unsigned int count);
size_t __far __cdecl _fstrlen(const char __far *text);
char __far *__far __cdecl _fstrcpy(char __far *to, const char __far *from);
char __far *__far __cdecl _fstrncpy(char __far *to, const char __far *from, size_t count);
char __far *__far __cdecl _fstrcat(char __far *to, const char __far *from);
char __far *__far __cdecl _fstrncat(char __far *to, const char __far *from, size_t count);
int __far __cdecl _fstrcmp(const char __far *a, const char __far *b);
int __far __cdecl _fstrncmp(const char __far *a, const char __far *b, size_t count);
int __far __cdecl _fstricmp(const char __far *a, const char __far *b);
int __far __cdecl _fstrnicmp(const char __far *a, const char __far *b, size_t count);
char __far *__far __cdecl _fstrchr(const char __far *in, int c);
char __far *__far __cdecl _fstrrchr(const char __far *in, int c);
char __far *__far __cdecl _fstrstr(const char __far *in, const char __far *text);
char __far *__far __cdecl _fstrpbrk(const char __far *in, const char __far *any);
size_t __far __cdecl _fstrspn(const char __far *in, const char __far *any);
size_t __far __cdecl _fstrcspn(const char __far *in, const char __far *any);
char __far *__far __cdecl _fstrtok(char __far *in, const char __far *between);
char __far *__far __cdecl _fstrlwr(char __far *text);
char __far *__far __cdecl _fstrupr(char __far *text);
char __far *__far __cdecl _fstrrev(char __far *text);
char __far *__far __cdecl _fstrset(char __far *text, int c);
char __far *__far __cdecl _fstrnset(char __far *text, int c, size_t count);
char __far *__far __cdecl _fstrdup(const char __far *text);
char __near *__far __cdecl _nstrdup(const char __far *text);
#endif

#if !__STDC__                           /* the older names */
#ifdef _LIB_16
void __cdecl movedata(unsigned int from_segment, unsigned int from, unsigned int to_segment, unsigned int to, unsigned int count);
#endif
int _LIB_CALL stricmp(const char *a, const char *b);
int _LIB_CALL strcmpi(const char *a, const char *b);
int _LIB_CALL strnicmp(const char *a, const char *b, size_t count);
int _LIB_CALL memicmp(const void *a, const void *b, unsigned int count);
void *_LIB_CALL memccpy(void *to, const void *from, int last, unsigned int count);
char *_LIB_CALL strdup(const char *text);
char *_LIB_CALL strlwr(char *text);
char *_LIB_CALL strupr(char *text);
char *_LIB_CALL strrev(char *text);
char *_LIB_CALL strset(char *text, int c);
char *_LIB_CALL strnset(char *text, int c, size_t count);
#endif

#ifdef __cplusplus
}
#endif

#endif
