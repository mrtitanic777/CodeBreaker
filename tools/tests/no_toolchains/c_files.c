/* Files with the C library that CodeBreaker brings: written, read by lines and by places, changed and removed. For the DLL of the library (/MD), too, it is linked in. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void leaving(void) { puts("leaving"); }

int main(void)
{
    char name[L_tmpnam + 4], line[64];
    long second;
    int number, words = 0;
    FILE *f;

    atexit(leaving);
    sprintf(name, "%s", "c_files.txt");
    f = fopen(name, "w");
    if (f == NULL) {
        perror(name);
        return 1;
    }
    for (number = 1; number <= 3; number++)
        fprintf(f, "line %d of %s\n", number, name);
    fclose(f);

    f = fopen(name, "r+");
    fgets(line, sizeof line, f);
    second = ftell(f);
    while (fscanf(f, "%s", line) == 1)
        words++;
    printf("%ld bytes to the second line, %d words behind it, end %d\n", second, words, feof(f) != 0);
    fseek(f, second, SEEK_SET);
    fputs("LINE", f);
    rewind(f);
    while (fgets(line, sizeof line, f) != NULL)
        printf("%s", line);
    fclose(f);
    printf("removed %d\n", remove(name));
    f = fopen(name, "r");
    printf("%d %s\n", f == NULL, strerror(errno));
    exit(0);
    return 1;
}
