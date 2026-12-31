/* _fmemicmp _fmemccpy: _memicmp and _memccpy for far pointers */
#define _memicmp _fmemicmp
#define _memccpy _fmemccpy
#include "letters.h"
#include "../../../memory/memory_other.c"
