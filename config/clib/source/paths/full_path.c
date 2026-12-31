/* _fullpath: a path from its drive on */
#include <ctype.h>
#include <direct.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "../library.h"

/* The folder in use and the path behind it. */
#ifdef _LIB_16
#define ROOM (_MAX_PATH + 2)
#else
#define ROOM (2 * _MAX_PATH + 2)
#endif

#define IS_SLASH(c) ((c) == '/' || (c) == '\\')

/* `size` counts the 0. Null for `to`: a block from malloc. */
char *__cdecl _fullpath(char *to, const char *path, size_t size) {
    LARGE char all[ROOM];
    size_t root, length;
    int drive = 0;
    if (path == 0 || *path == 0) return _getcwd(to, (int)size);
    if (IS_SLASH(path[0]) && IS_SLASH(path[1])) {
        /* \\server\share stays */
        int slashes = 0;
        for (root = 0; path[root] != 0 && root < _MAX_PATH; ++root) {
            if (IS_SLASH(path[root]) && ++slashes == 4) break;
            all[root] = (char)(IS_SLASH(path[root]) ? '\\' : path[root]);
        }
        length = root;
        path += root;
    } else {
        if (path[1] == ':') {
            drive = toupper((unsigned char)path[0]) - 'A' + 1;
            path += 2;
        }
        length = _sys_folder(drive, all, _MAX_PATH);
        if (length == 0 || length > _MAX_PATH) {
            _doserrno = 15;
            errno = EACCES;
            return 0;
        }
        --length;
        root = 2;
        if (drive != 0) all[0] = path[-2];           /* (small or large, as it was given) */
        if (IS_SLASH(*path)) length = root;
        else if (all[length - 1] == '\\') --length;
    }
    /* one part after the other; ".." takes the last away */
    while (*path != 0) {
        size_t n = 0;
        while (IS_SLASH(*path)) ++path;
        while (path[n] != 0 && !IS_SLASH(path[n])) ++n;
        if (n == 2 && path[0] == '.' && path[1] == '.') {
            if (length == root) return 0;           /* (there is nothing above the first folder) */
            while (all[--length] != '\\') {}
        } else if (n != 0 && !(n == 1 && path[0] == '.')) {
            if (length + n + 1 >= sizeof(all) - 1) {
                errno = ERANGE;
                return 0;
            }
            all[length++] = '\\';
            memcpy(all + length, path, n);
            length += n;
        }
        path += n;
    }
    if (length == root) all[length++] = '\\';
    all[length] = 0;
    if (to == 0) {
        if (size <= length) size = length + 1;
        to = malloc(size);
        if (to == 0) {
            errno = ENOMEM;
            return 0;
        }
    } else if (size <= length) {
        errno = ERANGE;
        return 0;
    }
    return strcpy(to, all);
}
