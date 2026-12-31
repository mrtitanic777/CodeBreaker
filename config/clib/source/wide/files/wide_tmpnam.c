/* _wtmpnam: a name for a file that is not there */
#include <errno.h>
#include <stdio.h>
#include <wchar.h>
#include "../../library.h"
#include "../../streams/names.h"

/* In the first folder of the drive in use, as tmpnam. */
wchar_t *__cdecl _wtmpnam(wchar_t *to) {
    static wchar_t name[L_tmpnam];
    int i;
    if (to == 0) to = name;
    for (i = 0; i < TMP_MAX; ++i) {
        const int error = errno;
        char number[8];
        int n;
        to[0] = '\\';
        to[1] = 's';
        _lib_number_name(number);
        for (n = 0; number[n] != 0; ++n) to[2 + n] = number[n];
        to[2 + n] = 0;
        if (_waccess(to, 0) != 0) {
            errno = error;
            return to;
        }
    }
    return 0;
}
