/* A program that computes with whole numbers alone: it needs no coprocessor. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    char *text = malloc(200);
    int a = 0;
    long b = 0;
    strcpy(text, "ab");
    sscanf("12 345678", "%d %ld", &a, &b);
    printf("%s %d %ld %x\n", text, a, b, 255);
    text = realloc(text, 900);
    free(text);
    return 7;
}
