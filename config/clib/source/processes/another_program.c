/* _lib_start _lib_start_listed: another program is started */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "../program/variables.h"
#include "start.h"

/* 0, or the error, 2 when it is not there. */
static int start(int mode, const char *path, const char *const *words, const char *const *variables, int *result) {
    ADDRESSED unsigned attributes;
    const size_t length = strlen(path);
    const char *end = path + length, *type;
    char *name;
    int i, error = 2;
    while (end != path && *end != '.' && *end != '\\' && *end != '/' && *end != ':') --end;
    if (*end == '.' && length != 0) {
        error = _sys_attributes(path, &attributes);
        return error != 0 ? error : _sys_start(path, words, variables, mode, result);
    }
    name = _sys_allocate(length + 5, 0);
    if (name == 0) return 8;
    strcpy(name, path);
    for (i = 0; error == 2 && (type = _sys_program_type(i)) != 0; ++i) {
        strcpy(name + length, type);
        if (_sys_attributes(name, &attributes) == 0) error = _sys_start(name, words, variables, mode, result);
    }
    _sys_release(name);
    return error;
}

static int search(int mode, const char *path, const char *const *words, const char *const *variables, int *result) {
    const char *const value = _environ[_lib_variable("PATH", 4)];
    ADDRESSED const char *folders;
    int error = 2;
    size_t size;
    char *name;
    if (value == 0 || !_sys_is_searched(path)) return error;
    folders = value + 5;
    size = strlen(folders) + strlen(path) + 2;
    name = _sys_allocate(size, 0);
    if (name == 0) return 8;
    while (error == 2 && _lib_in_folder(&folders, path, name, size)) {
        error = start(mode, name, words, variables, result);
        if (error == 3) error = 2;      /* (a folder that is not there) */
    }
    _sys_release(name);
    return error;
}

int __cdecl _lib_start(int mode, const char *path, const char *const *words, const char *const *variables, int searched) {
    ADDRESSED int result;
    int error;
    result = 0;
    error = start(mode, path, words, variables, &result);
    if (error == 2 && searched) error = search(mode, path, words, variables, &result);
    if (error == 0) return result;
    _lib_failed(error);
    return -1;
}

int __cdecl _lib_start_listed(int mode, const char *path, const char *word, va_list more, int has_variables, int searched) {
    const char **words = 0;
    const char *const *variables = 0;
    int count = 0, room = 0, result;
    for (;; word = va_arg(more, const char *)) {
        if (count == room) {
            const char **larger = _sys_allocate((room + 16) * sizeof(char *), 0);
            if (larger != 0 && words != 0) memcpy(larger, words, count * sizeof(char *));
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
    if (has_variables) variables = va_arg(more, const char *const *);
    result = _lib_start(mode, path, words, variables, searched);
    _sys_release(words);
    return result;
}
