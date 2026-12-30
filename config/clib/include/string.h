/* string.h -- texts that end with 0, and blocks of bytes. */
#ifndef _INC_STRING
#define _INC_STRING

#include <stddef.h>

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
int _LIB_CALL _memicmp(const void *a, const void *b, unsigned int count);
void *_LIB_CALL _memccpy(void *to, const void *from, int last, unsigned int count);
char *_LIB_CALL _strdup(const char *text);
char *_LIB_CALL _strlwr(char *text);
char *_LIB_CALL _strupr(char *text);
char *_LIB_CALL _strrev(char *text);
char *_LIB_CALL _strset(char *text, int c);
char *_LIB_CALL _strnset(char *text, int c, size_t count);

#if !__STDC__                           /* the older names */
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
