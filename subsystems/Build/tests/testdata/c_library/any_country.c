/* What many programs begin with. */
#include <locale.h>
#include <stdio.h>

int main(void) {
    printf("%s ", setlocale(LC_ALL, ""));
    printf("%s %s\n", setlocale(LC_CTYPE, ""), setlocale(LC_ALL, 0));
    return 0;
}
