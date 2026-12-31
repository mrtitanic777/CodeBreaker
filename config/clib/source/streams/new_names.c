/* _lib_new_name _lib_free_name _lib_number_name _tempnam: names for files that are not there */
#include <errno.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include "streams.h"
#include "names.h"

/* As long as there is such a file, the next number. */
static long last;
char *__cdecl _lib_number_name(char *to) {
    unsigned long number;
    size_t n = 0;
    static long lock;
    _sys_lock(&lock);
    if (last == 0) last = (long)(_sys_ticks() & 0xffffffUL) + 1;
    number = (unsigned long)last++;
    _sys_unlock(&lock);
    do to[n++] = "0123456789abcdefghijklmnopqrstuvwxyz"[number % 36]; while ((number /= 36) != 0 && n < 7);
    to[n] = 0;
    return to;
}

static int is_folder(const char *path) {
    ADDRESSED unsigned attributes;
    return path != 0 && *path != 0 && _sys_attributes(path, &attributes) == 0 && (attributes & SYS_FOLDER);
}

/* TMP goes first, then `folder`, then TEMP, then the folder in use. */
char *__cdecl _lib_new_name(const char *folder, const char *begins) {
    const char *place = getenv("TMP");
    char *path;
    size_t length;
    int i;
    if (!is_folder(place)) place = folder;
    if (!is_folder(place)) place = getenv("TEMP");
    if (!is_folder(place)) place = ".";
    if (begins == 0) begins = "";
    path = malloc(strlen(place) + strlen(begins) + 12);
    if (path == 0) return 0;
    strcpy(path, place);
    length = strlen(path);
    if (path[length - 1] != '\\' && path[length - 1] != '/') path[length++] = '\\';
    strcpy(path + length, begins);
    length += strlen(begins);
    for (i = 0; i < TMP_MAX; ++i) {
        const int error = errno;
        _lib_number_name(path + length);
        if (_access(path, 0) != 0) {
            errno = error;
            return path;
        }
    }
    free(path);
    return 0;
}

void __cdecl _lib_free_name(char *name) { free(name); }

char *__cdecl _tempnam(const char *folder, const char *begins) { return _lib_new_name(folder, begins); }
