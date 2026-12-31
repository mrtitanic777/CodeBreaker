/* _amsg_exit: the end of a program that cannot go on */
#include <stdlib.h>
#include <string.h>
#include "../library.h"

static const struct {
    int number;
    const char *text;
} messages[] = {
    {2, "floating point not loaded"},
    {8, "not enough space for arguments"},
    {9, "not enough space for environment"},
    {10, "abnormal program termination"},
    {16, "not enough space for thread data"},
    {25, "pure virtual function call"},
};

void __cdecl _amsg_exit(int number) {
    char text[80] = "\r\nruntime error R60";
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
