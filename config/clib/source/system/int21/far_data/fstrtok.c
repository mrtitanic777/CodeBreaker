/* _fstrtok: strtok for far pointers, with a text of its own */
static char __far *next_word;
#define NEXT_WORD next_word
#define strtok _fstrtok
#include "../../../string/strtok.c"
