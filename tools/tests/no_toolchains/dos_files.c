/* 16 bits, DOS. Files: written, read by lines and by bytes, one that is not there. */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    static char line[80];
    long letters = 0, lines = 0;
    int c, number = 0;
    FILE *f = fopen("sample.txt", "w");
    if (f == NULL) return 1;
    for (c = 1; c <= 100; ++c) fprintf(f, "line %d of the file\n", c);
    fclose(f);
    f = fopen("sample.txt", "r");
    while (fgets(line, sizeof line, f) != NULL) {
        ++lines;
        if (sscanf(line, "line %d", &c) == 1) number += c;
    }
    rewind(f);
    while ((c = getc(f)) != EOF) letters += isalpha(c) != 0;
    fseek(f, -9L, SEEK_END);
    fgets(line, sizeof line, f);
    fclose(f);
    printf("%ld %ld %d %s", lines, letters, number, line);
    remove("sample.txt");
    if (fopen("sample.txt", "r") == NULL) printf("%d %s\n", errno, strerror(errno));
    return 0;
}
