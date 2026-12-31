/* _amsg_exit: the end of a program that cannot go on */
#include <stdlib.h>
#include <string.h>
#include "../library.h"

/* (the libraries for 16 bits write the first words otherwise than those for 32) */
#ifdef _LIB_16
#define HEAD "\r\nrun-time error R60"
#else
#define HEAD "\r\nruntime error R60"
#endif

static const struct {
    int number;
    const char *text;
} messages[] = {
#ifdef _LIB_16
    {0, "stack overflow"},
    {2, "floating-point support not loaded"},
#else
    {2, "floating point not loaded"},
#endif
    {8, "not enough space for arguments"},
    {9, "not enough space for environment"},
    {10, "abnormal program termination"},
#ifdef _SYS_HAS_THREADS
    {16, "not enough space for thread data"},
#endif
    {25, "pure virtual function call"},
};

void __cdecl _amsg_exit(int number) {
    ADDRESSED char text[80] = HEAD;             /* (used once at most) */
    char *at = text + strlen(text);
    int i;
    *at++ = (char)('0' + number / 10 % 10);
    *at++ = (char)('0' + number % 10);
    strcpy(at, "\r\n");
    for (i = 0; i < (int)(sizeof(messages) / sizeof(messages[0])); ++i)
        if (messages[i].number == number) {
            strcat(at, "- ");
            strcat(at, messages[i].text);
            strcat(at, "\r\n");
        }
    _sys_say(text);
    _exit(255);
}
