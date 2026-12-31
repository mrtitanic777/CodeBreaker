/* _strncoll _stricoll _strnicoll: as strcoll, for a part of the texts, and without a difference between large and small letters */
#include <string.h>

/* (the country is always "C") */
int __cdecl _strncoll(const char *a, const char *b, size_t count) { return strncmp(a, b, count); }
int __cdecl _stricoll(const char *a, const char *b) { return _stricmp(a, b); }
int __cdecl _strnicoll(const char *a, const char *b, size_t count) { return _strnicmp(a, b, count); }
