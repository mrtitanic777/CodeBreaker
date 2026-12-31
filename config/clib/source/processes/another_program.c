/* _lib_start _lib_start_listed: another program is started */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "../program/variables.h"
#include "start.h"

/* 0, or the error, 2 when it is not there. */
static int start(int mode, const character *path, const character *const *words, const character *const *variables, int *result) {
    ADDRESSED unsigned attributes;
    const size_t length = STR(len)(path);
    const character *end = path + length, *type;
    character *name;
    int i, error = 2;
    while (end != path && *end != '.' && *end != '\\' && *end != '/' && *end != ':') --end;
    if (*end == '.' && length != 0) {
        error = SYS(attributes)(path, &attributes);
        return error != 0 ? error : SYS(start)(path, words, variables, mode, result);
    }
    name = _sys_allocate((length + 5) * sizeof(character), 0);
    if (name == 0) return 8;
    STR(cpy)(name, path);
    for (i = 0; error == 2 && (type = SYS(program_type)(i)) != 0; ++i) {
        STR(cpy)(name + length, type);
        if (SYS(attributes)(name, &attributes) == 0) error = SYS(start)(name, words, variables, mode, result);
    }
    _sys_release(name);
    return error;
}

static int search(int mode, const character *path, const character *const *words, const character *const *variables, int *result) {
    const int at = LIB(variable)(TEXT("PATH"), 4);
    const character *const value = NAMED(_environ, _wenviron)[at];
    ADDRESSED const character *folders;
    int error = 2;
    size_t size;
    character *name;
    if (value == 0 || !SYS(is_searched)(path)) return error;
    folders = value + 5;
    size = STR(len)(folders) + STR(len)(path) + 2;
    name = _sys_allocate(size * sizeof(character), 0);
    if (name == 0) return 8;
    while (error == 2 && LIB(in_folder)(&folders, path, name, size)) {
        error = start(mode, name, words, variables, result);
        if (error == 3) error = 2;      /* (a folder that is not there) */
    }
    _sys_release(name);
    return error;
}

int __cdecl LIB(start)(int mode, const character *path, const character *const *words, const character *const *variables, int searched) {
    ADDRESSED int result;
    int error;
    result = 0;
    error = start(mode, path, words, variables, &result);
    if (error == 2 && searched) error = search(mode, path, words, variables, &result);
    if (error == 0) return result;
    _lib_failed(error);
    return -1;
}

int __cdecl LIB(start_listed)(int mode, const character *path, const character *word, va_list more, int has_variables, int searched) {
    const character **words = 0;
    const character *const *variables = 0;
    int count = 0, room = 0, result;
    for (;; word = va_arg(more, const character *)) {
        if (count == room) {
            const character **larger = _sys_allocate((room + 16) * sizeof(character *), 0);
            if (larger != 0 && words != 0) memcpy(larger, words, count * sizeof(character *));
            if (words != 0) _sys_release(words);
            if (larger == 0) {
                errno = ENOMEM;
                return -1;
            }
            words = larger;
            room += 16;
        }
        words[count++] = word;
        if (word == 0) break;
    }
    if (has_variables) variables = va_arg(more, const character *const *);
    result = LIB(start)(mode, path, words, variables, searched);
    _sys_release(words);
    return result;
}
