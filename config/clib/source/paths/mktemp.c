/* _mktemp: a file name that is not in use yet */
#include <io.h>
#include <string.h>
#include "../character.h"
#include "../library.h"

/* The six X at its end become a letter and the number of this program. Null: there are none, or all letters are in use. */
character *__cdecl NAMED(_mktemp, _wmktemp)(character *name) {
    ADDRESSED unsigned attributes;
    const size_t length = STR(len)(name);
    unsigned number = (unsigned)_sys_number();
    character *const letter = name + length - 6;
    character *digit;
    if (length < 6 || STR(cmp)(letter, TEXT("XXXXXX")) != 0) return 0;
    for (digit = letter + 5; digit != letter; --digit) {
        *digit = (character)('0' + number % 10);
        number /= 10;
    }
    for (*letter = 'a'; *letter <= 'z'; ++*letter)
        if (SYS(attributes)(name, &attributes) != 0) return name;
    return 0;
}
