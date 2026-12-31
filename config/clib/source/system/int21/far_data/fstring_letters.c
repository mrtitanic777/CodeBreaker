/* _fstricmp _fstrnicmp _fstrlwr _fstrupr: small and large letters, for far pointers */
#define _stricmp _fstricmp
#define _strcmpi _fstrcmpi
#define _strnicmp _fstrnicmp
#define _strlwr _fstrlwr
#define _strupr _fstrupr
#include "letters.h"
#include "../../../string/string_letters.c"
