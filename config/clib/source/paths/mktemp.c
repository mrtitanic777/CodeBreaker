/* _mktemp: a file name that is not in use yet */
#include <io.h>
#include <string.h>
#include "../library.h"

/* The six X at its end become a letter and the number of this program. Null: there are none, or all letters are in use. */
char *__cdecl _mktemp(char *name) {
    ADDRESSED unsigned attributes;
    const size_t length = strlen(name);
    unsigned number = (unsigned)_sys_number();
    char *const letter = name + length - 6;
    char *digit;
    if (length < 6 || strcmp(letter, "XXXXXX") != 0) return 0;
    for (digit = letter + 5; digit != letter; --digit) {
        *digit = (char)('0' + number % 10);
        number /= 10;
    }
    for (*letter = 'a'; *letter <= 'z'; ++*letter)
        if (_sys_attributes(name, &attributes) != 0) return name;
    return 0;
}
