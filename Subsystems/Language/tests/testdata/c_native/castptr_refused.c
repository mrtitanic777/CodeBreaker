#include <stdio.h>

int main(void) {
    int x = 0x01020304;
    unsigned char *p = (unsigned char *)&x;
    printf("%d\n", p[0]);
    return 0;
}
