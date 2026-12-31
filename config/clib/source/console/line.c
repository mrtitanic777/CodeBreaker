/* _cgets: a line from the keyboard */
#include <conio.h>
#include "../library.h"

char *__cdecl _cgets(char *line) {
    const int length = _sys_line(line + 2, (unsigned char)line[0]);
    if (length < 0) return 0;
    line[1] = (char)length;
    return line + 2;
}
