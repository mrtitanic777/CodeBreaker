/* _lib_in_folder: a name in one after the other of the folders that a variable lists */
#include <string.h>
#include "../character.h"
#include "../library.h"

int __cdecl LIB(in_folder)(const character **folders, const character *name, character *to, size_t size) {
    const character *from = *folders;
    size_t length = 0;
    while (*from == ';') ++from;
    if (*from == 0) return 0;
    for (; *from != 0 && *from != ';'; ++from)
        if (length < size) to[length++] = *from;
    *folders = from;
    if (length < size && to[length - 1] != '\\' && to[length - 1] != '/') to[length++] = '\\';
    if (STR(len)(name) >= size - length) *to = 0;         /* (such a path is longer than any) */
    else STR(cpy)(to + length, name);
    return 1;
}
