/* _strerror _sys_errlist _sys_nerr: errno in words */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "../library.h"

static char none[] = "Unknown error";
char *_LIB_NEAR _sys_errlist[] = {
    "No error", "Operation not permitted", "No such file or directory", "No such process", "Interrupted function call",
    "Input/output error", "No such device or address", "Arg list too long", "Exec format error", "Bad file descriptor",
    "No child processes", "Resource temporarily unavailable", "Not enough space", "Permission denied", "Bad address",
    none, "Resource device", "File exists", "Improper link", "No such device", "Not a directory", "Is a directory",
    "Invalid argument", "Too many open files in system", "Too many open files", "Inappropriate I/O control operation",
    none, "File too large", "No space left on device", "Invalid seek", "Read-only file system", "Too many links",
    "Broken pipe", "Domain error", "Result too large", none, "Resource deadlock avoided", none, "Filename too long",
    "No locks available", "Function not implemented", "Directory not empty", "Illegal byte sequence",
};
#define KNOWN ((int)(sizeof(_sys_errlist) / sizeof(_sys_errlist[0])))
int _LIB_NEAR _sys_nerr = KNOWN;

/* "before: the last error", and the end of the line. */
char *__cdecl _strerror(const char *before) {
    const int last = errno;
    const char *error = _sys_errlist[last < 0 || last >= KNOWN ? 15 : last];         /* (15: unknown) */
    char *text = _sys_thread()->message;
    text[0] = 0;
    if (before != 0 && *before != 0) {
        strncat(text, before, sizeof(((struct thread *)0)->message) - strlen(error) - 4);
        strcat(text, ": ");
    }
    strcat(text, error);
    return strcat(text, "\n");
}
