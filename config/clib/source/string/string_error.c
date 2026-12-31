/* _strerror _sys_errlist _sys_nerr: errno in words */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "../library.h"

static char none[] = "Unknown error";
/* (one more than there are: that of all other numbers) */
char *_LIB_NEAR _sys_errlist[] = {
#ifdef _LIB_16                          /* (these are fewer in the libraries for 16 bits, and the rest is empty) */
    "Error 0", "", "No such file or directory", "", "", "", "", "Arg list too long", "Exec format error", "Bad file number", "", "",
    "Not enough memory", "Permission denied", "", "", "", "File exists", "Cross-device link", "", "", "", "Invalid argument", "",
    "Too many open files", "", "", "", "No space left on device", "", "", "", "", "Math argument", "Result too large", "",
    "Resource deadlock would occur",
#else
    "No error", "Operation not permitted", "No such file or directory", "No such process", "Interrupted function call",
    "Input/output error", "No such device or address", "Arg list too long", "Exec format error", "Bad file descriptor",
    "No child processes", "Resource temporarily unavailable", "Not enough space", "Permission denied", "Bad address",
    none, "Resource device", "File exists", "Improper link", "No such device", "Not a directory", "Is a directory",
    "Invalid argument", "Too many open files in system", "Too many open files", "Inappropriate I/O control operation",
    none, "File too large", "No space left on device", "Invalid seek", "Read-only file system", "Too many links",
    "Broken pipe", "Domain error", "Result too large", none, "Resource deadlock avoided", none, "Filename too long",
    "No locks available", "Function not implemented", "Directory not empty", "Illegal byte sequence",
#endif
    none
};
#define KNOWN ((int)(sizeof(_sys_errlist) / sizeof(_sys_errlist[0])) - 1)
int _LIB_NEAR _sys_nerr = KNOWN;

/* "before: the last error", and the end of the line. */
char *__cdecl _strerror(const char *before) {
    const int last = errno;
    const char *error = _sys_errlist[last < 0 || last > KNOWN ? KNOWN : last];
#ifdef _SYS_HAS_THREADS
    char *text = _sys_thread()->message;
#else
    static char text[MESSAGE_SIZE];
#endif
    text[0] = 0;
    if (before != 0 && *before != 0) {
        strncat(text, before, MESSAGE_SIZE - strlen(error) - 4);
        strcat(text, ": ");
    }
    strcat(text, error);
    return strcat(text, "\n");
}
