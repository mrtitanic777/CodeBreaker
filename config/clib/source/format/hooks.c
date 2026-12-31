/* _lib_format_double _lib_scan_double: printf and scanf without floating point */
#include "format.h"

void (__cdecl *_lib_format_double)(struct sink *sink, const struct conversion *c, double value) = 0;
double (__cdecl *_lib_scan_double)(const char *text, const char **end, int *range) = 0;
