/* _splitpath _makepath: a path and its parts */
#include <stdlib.h>
#include <string.h>
#include "../character.h"

/* At most `most` characters of it, the 0 counted. */
static void copy(character *to, const character *from, size_t length, size_t most) {
    if (to == 0) return;
    if (length > most - 1) length = most - 1;
    memcpy(to, from, length * sizeof(character));
    to[length] = 0;
}

void __cdecl NAMED(_splitpath, _wsplitpath)(const character *path, character *drive, character *folder, character *name, character *extension) {
    const character *at, *behind_folder, *dot = 0;
    const int has_drive = path[0] != 0 && path[1] == ':';
    copy(drive, path, has_drive ? 2 : 0, _MAX_DRIVE);
    if (has_drive) path += 2;
    behind_folder = path;
    for (at = path; *at != 0; ++at) {
        if (*at == '/' || *at == '\\') {
            behind_folder = at + 1;
            dot = 0;
        } else if (*at == '.') {
            dot = at;
        }
    }
    if (dot == 0) dot = at;
    copy(folder, path, behind_folder - path, _MAX_DIR);
    copy(name, behind_folder, dot - behind_folder, _MAX_FNAME);
    copy(extension, dot, at - dot, _MAX_EXT);
}

/* Any part may be null or empty. */
void __cdecl NAMED(_makepath, _wmakepath)(character *path, const character *drive, const character *folder, const character *name, const character *extension) {
    if (drive != 0 && *drive != 0) {
        *path++ = *drive;
        *path++ = ':';
    }
    if (folder != 0 && *folder != 0) {
        while (*folder != 0) *path++ = *folder++;
        if (path[-1] != '/' && path[-1] != '\\') *path++ = '\\';
    }
    if (name != 0)
        while (*name != 0) *path++ = *name++;
    if (extension != 0 && *extension != 0) {
        if (*extension != '.') *path++ = '.';
        while (*extension != 0) *path++ = *extension++;
    }
    *path = 0;
}
