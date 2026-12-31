/* _sys_start _sys_program_type _sys_is_searched: another program, or one in the place of this */
#include <stdlib.h>
#include <string.h>
#include "../int21/int21.h"
#include "child.h"

/* This program's memory is given back but for its first few hundred bytes, and the other one started from there with what stands at 80h. (replace.asm) */
void __far __cdecl _dos_replace(unsigned prefix, unsigned environment, const char __far *path);

const char *__cdecl _sys_program_type(int i) { return i == 0 ? ".com" : i == 1 ? ".exe" : 0; }

int __cdecl _sys_is_searched(const char *name) { return strpbrk(name, "\\/:") == 0; }

/* Is it one, as far as its first bytes say? Afterwards there is no way back. */
static int looks_wrong(const char *path) {
    unsigned header[4];
    long file;
    size_t count;
    int error = _sys_open(path, SYS_READ, 0, 0, &file);
    if (error != 0) return error;
    error = _sys_read(file, header, sizeof(header), &count);
    if (error == 0) {
        long size;
        error = _sys_seek(file, 0, 2, &size);
        if (error == 0) {
            const int has_header = count == sizeof(header) && (header[0] == 0x5a4d || header[0] == 0x4d5a);
            if (has_header ? ((long)header[2] - (header[1] != 0)) * 512 + header[1] > size : size > 0xfe00L) error = 11;
        }
    }
    _sys_close(file);
    return error;
}

/* The variables at the end of the memory, so that what is free before them is one piece. */
static unsigned environment_at_the_end(const char *const *variables) {
    unsigned before, segment;
    const int can = _int21_short(0x5800, 0, 0, 0, &before) == 0;
    if (can) _int21_short(0x5801, 2, 0, 0, 0);
    segment = _dos_environment(variables);
    if (can) _int21_short(0x5801, before, 0, 0, 0);
    return segment;
}

/* All that DOS has given this program is free again, but for the program itself and the other one's variables. (Before each block stand 16 bytes: M, or Z
   for the last one; whose it is; its size.) */
static void give_memory_back(unsigned kept) {
    unsigned at = _psp - 1;
    for (;;) {
        const char __far *const head = FAR_POINTER(at, 0);
        const unsigned owner = *(const unsigned __far *)(head + 1), size = *(const unsigned __far *)(head + 3);
        const int is_last = head[0] != 'M';
        if (is_last && head[0] != 'Z') return;
        if (owner == _psp && at + 1 != _psp && at + 1 != kept) {
            struct registers r = {0};
            r.ax = 0x4900;
            r.es = at + 1;
            _int21(&r);
        }
        if (is_last) return;
        at += size + 1;
    }
}

int __cdecl _sys_start(const char *path, const char *const *words, const char *const *variables, int how, int *result) {
    char line[MOST_IN_A_LINE + 1];
    size_t length = 0;
    unsigned environment;
    int error;
    char __far *to;
    if (how != SYS_WAITS && how != SYS_REPLACED) return 87;
    line[0] = 0;
    if (words[0] != 0)
        while (*++words != 0) {
            const size_t more = strlen(*words);
            if (more >= MOST_IN_A_LINE || length + 1 + more >= MOST_IN_A_LINE) return 10;
            line[length++] = ' ';
            strcpy(line + length, *words);
            length += more;
        }
    if (how == SYS_WAITS) return _dos_child(path, line, variables, result);
    if (_osmajor < 3) return 1;
    error = looks_wrong(path);
    if (error != 0) return error;
    environment = environment_at_the_end(variables);
    if (environment == 0) return 8;
    _lib_end_last();
    to = FAR_POINTER(_psp, 0x80);
    *to++ = (char)length;
    strcpy(line + length, "\r");
    for (length = 0; line[length] != 0; ++length) to[length] = line[length];
    give_memory_back(environment);
    _dos_replace(_psp, environment, path);
    return 0;
}
