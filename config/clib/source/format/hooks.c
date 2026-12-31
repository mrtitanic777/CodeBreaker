/* _lib_format_double _lib_scan_double _lib_scan_room: printf and scanf without floating point */
#include "format.h"

void (__cdecl *_lib_format_double)(struct sink *sink, const struct conversion *c, va_list *more) = 0;
void (__cdecl *_lib_scan_double)(const char *text, char size, void _LIB_FAR *to) = 0;
char *_lib_scan_room = 0;
