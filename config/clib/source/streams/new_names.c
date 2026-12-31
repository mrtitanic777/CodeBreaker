/* _lib_new_name _lib_free_name _tempnam: names for files that are not there */
#include <errno.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include "../character.h"
#include "streams.h"
#include "names.h"

static int is_folder(const character *path) {
    ADDRESSED unsigned attributes;
    return path != 0 && *path != 0 && SYS(attributes)(path, &attributes) == 0 && (attributes & SYS_FOLDER);
}

/* TMP goes first, then `folder`, then TEMP, then the folder in use. */
character *__cdecl LIB(new_name)(const character *folder, const character *begins) {
    const character *place = NAMED(getenv, _wgetenv)(TEXT("TMP"));
    ADDRESSED char number[8];
    character *path;
    size_t length;
    int i;
    if (!is_folder(place)) place = folder;
    if (!is_folder(place)) place = NAMED(getenv, _wgetenv)(TEXT("TEMP"));
    if (!is_folder(place)) place = TEXT(".");
    if (begins == 0) begins = TEXT("");
    path = malloc((STR(len)(place) + STR(len)(begins) + 12) * sizeof(character));
    if (path == 0) return 0;
    STR(cpy)(path, place);
    length = STR(len)(path);
    if (path[length - 1] != '\\' && path[length - 1] != '/') path[length++] = '\\';
    STR(cpy)(path + length, begins);
    length += STR(len)(begins);
    for (i = 0; i < TMP_MAX; ++i) {
        const int error = errno;
        int n;
        _lib_number_name(number);
        for (n = 0; number[n] != 0; ++n) path[length + n] = number[n];
        path[length + n] = 0;
        if (NAMED(_access, _waccess)(path, 0) != 0) {
            errno = error;
            return path;
        }
    }
    free(path);
    return 0;
}

#ifndef WIDE_TEXT
void __cdecl _lib_free_name(char *name) { free(name); }
#endif

character *__cdecl NAMED(_tempnam, _wtempnam)(const character *folder, const character *begins) { return LIB(new_name)(folder, begins); }
