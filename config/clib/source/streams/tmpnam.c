/* tmpnam: a name for a file that is not there */
#include <errno.h>
#include <io.h>
#include <stdio.h>
#include "streams.h"
#include "names.h"

/* In the first folder of the drive in use, as with Microsoft's: there is no room for a longer path in L_tmpnam. */
char *__cdecl tmpnam(char *to) {
    static char name[L_tmpnam];
    int i;
    if (to == 0) to = name;
    for (i = 0; i < TMP_MAX; ++i) {
        const int error = errno;
        to[0] = '\\';
        to[1] = 's';
        _lib_number_name(to + 2);
        if (_access(to, 0) != 0) {
            errno = error;
            return to;
        }
    }
    return 0;
}
