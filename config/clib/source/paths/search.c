/* _lib_in_folder: a name in one after the other of the folders that a variable lists */
#include <string.h>
#include "../library.h"

int __cdecl _lib_in_folder(const char **folders, const char *name, char *to, size_t size) {
    const char *from = *folders;
    size_t length = 0;
    while (*from == ';') ++from;
    if (*from == 0) return 0;
    for (; *from != 0 && *from != ';'; ++from)
        if (length < size) to[length++] = *from;
    *folders = from;
    if (length < size && to[length - 1] != '\\' && to[length - 1] != '/') to[length++] = '\\';
    if (strlen(name) >= size - length) *to = 0;         /* (such a path is longer than any) */
    else strcpy(to + length, name);
    return 1;
}
