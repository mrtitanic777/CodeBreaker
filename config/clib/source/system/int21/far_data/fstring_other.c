/* _fstrdup _fstrrev _fstrset _fstrnset: a text copied to the far heap, turned round, filled */
#define _strdup _fstrdup
#define _strrev _fstrrev
#define _strset _fstrset
#define _strnset _fstrnset
#define strlen _fstrlen
#define strcpy _fstrcpy
#define malloc _lib_far_block
#include "../../../string/string_other.c"
