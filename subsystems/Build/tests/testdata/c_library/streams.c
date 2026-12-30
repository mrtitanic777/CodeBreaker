/* Files as streams: texts and bytes, reading, writing and both, places, buffers, characters put back, the end and errors. */
#include <errno.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NAME "cb_stream.tmp"

static void put(const char *bytes, int count) {
    FILE *f = fopen(NAME, "wb");
    fwrite(bytes, 1, count, f);
    fclose(f);
}

static void show(void) {
    FILE *f = fopen(NAME, "rb");
    int c, n = 0;
    if (f == 0) {
        printf("none\n");
        return;
    }
    printf("[");
    while ((c = getc(f)) != EOF && n++ < 60) printf(c >= ' ' && c < 127 ? "%c" : "<%d>", c);
    printf("]\n");
    fclose(f);
}

static void modes(void) {
    static const char *const all[] = {"r", "w", "a", "r+", "w+", "a+", "rb", "wb+", "w+b", "r+t", "x", "", "rw", "a+b", "rt+"};
    int i, there;
    for (there = 0; there < 2; ++there)
        for (i = 0; i < 15; ++i) {
            FILE *f;
            remove(NAME);
            if (there) put("12\r\n45", 6);
            errno = 0;
            f = fopen(NAME, all[i]);
            printf("%s %d:", all[i], there);
            if (f == 0) {
                printf("no %d\n", errno);
                continue;
            }
            printf(" %ld", ftell(f));
            printf(" %d", getc(f));
            printf(" %d%d", feof(f) != 0, ferror(f) != 0);
            clearerr(f);
            printf(" %d", fseek(f, 1, SEEK_SET));
            printf(" %d", fputs("x\ny", f));
            printf(" %d", ferror(f) != 0);
            clearerr(f);
            printf(" %ld", ftell(f));
            rewind(f);
            printf(" %d", getc(f));
            printf(" %d ", fclose(f));
            show();
        }
}

/* Where the stream is after each character, and whether one gets back there. */
static void places(void) {
    static const char text[] = "one\r\ntwo\r\n\r\nx\r\n";
    char line[20];
    int mode, i, c;
    for (mode = 0; mode < 2; ++mode) {
        long at[30];
        int is[30], n = 0, bad = 0;
        FILE *f;
        put(text, sizeof(text) - 1);
        f = fopen(NAME, mode ? "rb" : "r");
        do {
            at[n] = ftell(f);
            is[n] = getc(f);
            printf("%ld:%d ", at[n], is[n]);
        } while (is[n++] != EOF);
        printf("%ld\n", ftell(f));
        for (i = n; i-- > 0;) {
            fseek(f, at[i], SEEK_SET);
            bad += getc(f) != is[i];
        }
        printf("%d ", bad);
        printf("%d ", fseek(f, -3, SEEK_END));
        printf("%ld ", ftell(f));
        printf("%d ", fseek(f, -2, SEEK_CUR));
        printf("%ld ", ftell(f));
        printf("%d ", fseek(f, -200, SEEK_CUR));
        printf("%ld ", ftell(f));
        printf("%d ", fseek(f, 0, 9));
        rewind(f);
        while (fgets(line, 4, f) != 0) {
            for (i = 0; line[i] != 0; ++i) printf(line[i] < ' ' ? "<%d>" : "%c", line[i]);
            printf("|%ld ", ftell(f));
        }
        printf("%d %d\n", feof(f) != 0, ferror(f));
        rewind(f);
        c = getc(f);
        printf("%d ", ungetc('q', f));
        printf("%ld ", mode ? ftell(f) : 0L);
        printf("%d ", getc(f));
        printf("%d ", ungetc(EOF, f));
        printf("%d ", getc(f));
        fseek(f, 0, SEEK_END);
        getc(f);
        printf("%d ", feof(f) != 0);
        printf("%d ", ungetc('z', f));
        printf("%d ", feof(f));
        printf("%d ", getc(f));
        printf("%d\n", getc(f));
        fclose(f);
    }
}

static void both_ways(void) {
    FILE *f;
    char to[20];
    put("abcdefghij", 10);
    f = fopen(NAME, "r+b");
    printf("%d ", (int)fread(to, 3, 1, f));
    fseek(f, 0, SEEK_CUR);
    printf("%d ", fputc('X', f));
    fflush(f);
    printf("%d ", getc(f));
    printf("%d ", putc('Y', f));                    /* not without fseek between: an error */
    printf("%d ", ferror(f) != 0);
    clearerr(f);
    fseek(f, 0, SEEK_END);
    fprintf(f, "%s-%d", "end", 5);
    rewind(f);
    memset(to, 0, 20);
    printf("%d ", (int)fread(to, 4, 5, f));
    printf("%s ", to);
    printf("%d ", feof(f) != 0);
    fputs("more", f);                               /* at the end one may write on */
    printf("%d ", ferror(f));
    printf("%d\n", fclose(f));
    show();
    f = fopen(NAME, "a+");
    rewind(f);
    printf("%c", getc(f));
    fseek(f, 2, SEEK_SET);
    fputs("app\n", f);
    printf(" %ld", ftell(f));
    fclose(f);
    printf(" ");
    show();
}

static void buffers(void) {
    static char mine[64];
    int i, k;
    for (i = 0; i < 6; ++i) {
        FILE *f = fopen(NAME, "w+");
        long sum = 0;
        int c;
        switch (i) {
        case 0: break;
        case 1: printf("%d ", setvbuf(f, 0, _IONBF, 0)); break;
        case 2: printf("%d ", setvbuf(f, mine, _IOFBF, 64)); break;
        case 3: printf("%d ", setvbuf(f, 0, _IOLBF, 100)); break;
        case 4: setbuf(f, 0); break;
        case 5: printf("%d ", setvbuf(f, 0, _IOFBF, 1)); printf("%d ", setvbuf(f, 0, 77, 100)); printf("%d ", setvbuf(f, 0, _IOFBF, 3)); break;
        }
        for (k = 0; k < 3000; ++k) {
            if (k % 7 == 0) putc('\n', f);
            else if (k % 100 == 50) fprintf(f, "%d%-150s", k, "wide");
            else putc('a' + k % 26, f);
        }
        printf("%ld ", ftell(f));
        fflush(f);
        printf("%ld ", _filelength(_fileno(f)));
        rewind(f);
        while ((c = getc(f)) != EOF) sum = sum * 31 + c;
        printf("%ld ", sum);
        printf("%ld\n", ftell(f));
        fclose(f);
    }
}

static void large(void) {
    static char block[20000], back[40000];
    static const int pieces[] = {1, 7, 511, 4096, 5000, 20000};
    int i, k;
    for (i = 0; i < 20000; ++i) block[i] = (char)(i * 7 ^ i >> 8);
    for (i = 0; i < 6; ++i)
        for (k = 0; k < 6; ++k) {
            FILE *f = fopen(NAME, "wb");
            int at = 0, n;
            for (; at < 20000; at += n) {
                n = 20000 - at < pieces[i] ? 20000 - at : pieces[i];
                if (fwrite(block + at, 1, n, f) != (size_t)n) printf("?");
            }
            fclose(f);
            f = fopen(NAME, "rb");
            memset(back, 0, sizeof(back));
            for (at = 0; (n = fread(back + at, 1, pieces[k], f)) > 0; at += n) {}
            printf("%d ", at == 20000 && memcmp(block, back, 20000) == 0 && feof(f));
            fclose(f);
        }
    printf("\n");
}

static void others(void) {
    FILE *f, *many[30];
    fpos_t place;
    char *name;
    int i, n;
    f = tmpfile();
    printf("%d ", f != 0);
    if (f != 0) {
        fputs("temporary\n", f);
        rewind(f);
        printf("%d ", getc(f));
        printf("%d ", fclose(f));
    }
    name = tmpnam(0);
    printf("%d ", name != 0 && strlen(name) < L_tmpnam && _access(name, 0) != 0);
    printf("%d ", fclose(fopen(NAME, "w")));
    f = fopen(NAME, "w+");
    printf("%d ", _putw(0x01020304, f));
    fgetpos(f, &place);
    _putw(-5, f);
    rewind(f);
    printf("%x ", _getw(f));
    printf("%d ", fsetpos(f, &place));
    printf("%d ", _getw(f));
    printf("%d ", _getw(f));
    printf("%d ", feof(f) != 0);
    f = freopen(NAME, "r", f);
    printf("%d ", getc(f));
    printf("%d ", _fcloseall());
    printf("%d ", _flushall());
    for (n = 0; n < 30 && (many[n] = fopen(NAME, "r")) != 0; ++n) {}
    printf("%d ", n >= 17);
    for (i = 0; i < n; ++i) fclose(many[i]);
    f = _fdopen(_open(NAME, 2), "a");
    fputs("tail", f);
    fclose(f);
    errno = 0;
    printf("%d ", fopen("no_such\\x", "r") == 0);
    printf("%d %d\n", errno, (int)fread(&i, 0, 5, stdin));
    show();
    fflush(stdout);
    errno = 2;
    perror("perror");
    errno = 13;
    perror(0);
    fprintf(stderr, "%s %d\n", "to errors", 7);
    fflush(stderr);                                 /* (see print_exact.c) */
}

static void input(void) {
    char line[50];
    int a = 0, c;
    printf("%s|", gets(line));
    printf("%s|", fgets(line, 50, stdin));
    printf("%d ", scanf("%d", &a));
    printf("%d ", a);
    c = getchar();
    printf("%d ", c);
    printf("%d ", scanf("%d", &a));
    printf("%s ", gets(line));
    fflush(stdin);
    c = getchar();
    printf("%d %d\n", c, feof(stdin) != 0);
}

int main(void) {
    input();
    modes();
    places();
    both_ways();
    buffers();
    large();
    others();
    remove(NAME);
    printf("last");                                 /* written at the end */
    return 0;
}
