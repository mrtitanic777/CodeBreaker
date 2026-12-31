/* 16 bits: the versions, the arguments, the environment, and a heap that takes what there is. */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv, char **env) {
    char *blocks[20];
    long sum = 0;
    int i, k;
    printf("%x %d %d %d %d\n", _osver, _osmajor, _osminor, _osmode, _cpumode);
    for (i = 0; i < argc; ++i) printf("[%s]\n", argv[i]);
    while (*env != 0) printf("%s\n", *env++);
    printf("%Fs\n", _pgmptr);
    for (i = 0; i < 20; ++i) {
        blocks[i] = malloc(700 * (i % 5 + 1));
        if (blocks[i] == 0) return 1;
        memset(blocks[i], i, 700 * (i % 5 + 1));
    }
    for (i = 0; i < 20; i += 2) free(blocks[i]);
    for (i = 1; i < 20; i += 2) blocks[i] = realloc(blocks[i], 4000);
    for (i = 1; i < 20; i += 2)
        for (k = 0; k < 700; ++k) sum += blocks[i][k];
    printf("%ld\n", sum);
    return argc;
}
