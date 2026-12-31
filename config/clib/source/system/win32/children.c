/* _win32_files_for_child _sys_given_files _sys_given_file _fileinfo: the numbers of the open files, for a program that this one starts */
#include <string.h>
#include "../../files/open_files.h"
#include "child.h"

API void SYSTEM GetStartupInfoA(STARTUPINFO *info);

int _fileinfo = -1;                     /* 0: they are not told */

/* As Microsoft's libraries do it, so that either understands the other: their count, their flags, their handles. */
unsigned char *__cdecl _win32_files_for_child(int is_detached, unsigned short *size) {
    int count = MOST_FILES, i;
    unsigned char *block;
    if (_fileinfo == 0) return 0;
    while (count > 0 && !(_lib_files[count - 1].flags & IS_OPEN)) --count;
    block = _sys_allocate(sizeof(int) + count * (1 + sizeof(long)), 0);
    if (block == 0) return 0;
    memcpy(block, &count, sizeof(int));
    for (i = 0; i < count; ++i) {
        const struct open_file *const f = &_lib_files[i];
        const int is_given = (f->flags & IS_OPEN) && !(f->flags & IS_KEPT) && !(is_detached && i < 3);
        const long handle = is_given ? f->handle : -1;
        block[sizeof(int) + i] = (unsigned char)(is_given ? f->flags & ~AT_END : 0);
        memcpy(block + sizeof(int) + count + i * sizeof(long), &handle, sizeof(long));
    }
    *size = (unsigned short)(sizeof(int) + count * (1 + sizeof(long)));
    return block;
}

static const unsigned char *given;
static int count;

int __cdecl _sys_given_files(void) {
    STARTUPINFO info;
    GetStartupInfoA(&info);
    count = 0;
    given = info.lpReserved2;
    if (given == 0 || info.cbReserved2 < sizeof(int)) return 0;
    memcpy(&count, given, sizeof(int));
    if (count < 0 || count > (int)((info.cbReserved2 - sizeof(int)) / (1 + sizeof(long)))) count = 0;
    return count;
}

int __cdecl _sys_given_file(int number, long *handle) {
    if (number >= count) return 0;
    memcpy(handle, given + sizeof(int) + count + number * sizeof(long), sizeof(long));
    return *handle == -1 ? 0 : given[sizeof(int) + number];
}
