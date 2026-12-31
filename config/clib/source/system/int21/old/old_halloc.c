/* halloc: an older name of _halloc */
#include <malloc.h>

void __huge *__cdecl halloc(long count, size_t size) { return _halloc(count, size); }
