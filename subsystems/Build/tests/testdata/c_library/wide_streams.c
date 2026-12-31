/* 32 bits: wide characters of streams. In a file of text each is one byte, in a binary file two. With an argument also what Microsoft's does otherwise. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int is_ours;

static void bytes_of(const char *path) {
    FILE *const f = fopen(path, "rb");
    int c;
    while ((c = getc(f)) != EOF) printf(" %02x", c);
    printf("\n");
    fclose(f);
}

static void show(const wchar_t *text) {
    printf(" [");
    for (; *text != 0; ++text) printf(*text > ' ' && *text < 127 ? "%c" : "<%x>", *text);
    printf("]");
}

static void both_ways(const char *writes, const char *reads) {
    const int is_binary = writes[1] == 'b';
    FILE *f = fopen("wide.txt", writes);
    wchar_t text[30];
    int i, n = 0, a = 0, b = 0;
    double d = 0;
    printf("%s:", writes);
    printf(" %x %x %x %x", fputwc('a', f), putwc(0xe9, f), fputwc('\n', f), fputwc((wint_t)(is_binary ? 0x101 : 'b'), f));
    printf(" %d %d", fputws(L"line of text\n", f), fputws(L"", f));
    printf(" %d", fwprintf(f, L"%d %s %S %.2f\n", -5, L"wide", "narrow", 2.5));
    printf(" %d\n", fwprintf(f, L"%200d|\n", 7));
    if (is_binary) printf(" %d\n", fputws(L"\x3b1\xff0a\n", f));
    fclose(f), bytes_of("wide.txt");

    f = fopen("wide.txt", reads);
    printf(" %x", fgetwc(f)), printf(" %x", ungetwc('Z', f)), printf(" %x", getwc(f)), printf(" %x", getwc(f)), printf(" %x", ungetwc(WEOF, f));
    printf(" %x", ungetwc((wint_t)(is_binary ? 0x7071 : 'q'), f)), printf(" %x\n", fgetwc(f));
    for (i = 0; i < 2 && fgetws(text, 9, f) != 0; ++i) show(text);
    printf("\n");
    n = fwscanf(f, L"%d %s %*S %lf", &a, text, &d), printf(" %d %d %g", n, a, d), show(text);
    n = fwscanf(f, L"%d|%n", &a, &b), printf(" %d %d %d", n, a, b);
    for (i = 0; fgetws(text, 30, f) != 0; ++i) show(text);
    printf(" %x %d %d\n", fgetwc(f), feof(f) != 0, ferror(f));
    fclose(f);
}

/* Characters that stand across the end of a buffer, also at odd places. */
static void long_file(int odd) {
    FILE *f = fopen("long.bin", "wb");
    int i, wrong = 0;
    if (odd) putc('x', f);
    for (i = 0; i < 9000; ++i) fputwc((wchar_t)(i * 7 + 1), f);
    fclose(f);
    f = fopen("long.bin", "rb");
    if (odd) getc(f);
    for (i = 0; i < 9000; ++i) {
        const wint_t c = fgetwc(f);
        if (c != (wchar_t)(i * 7 + 1)) ++wrong;
        if (i % 3 == 0 && (ungetwc(c, f) != c || fgetwc(f) != c)) ++wrong;
    }
    printf("%d wrong, %x at the end, at %ld\n", wrong, fgetwc(f), ftell(f));
    fclose(f);
}

static void what_ours_says(void) {
    FILE *f = fopen("none.txt", "w");
    wchar_t text[20];
    int n = 0;
    errno = 0;
    n = fputwc(0x101, f), printf("%x %d,", n, errno), errno = 0;
    n = fputws(L"ab\x101" L"c", f), printf(" %d %d,", n, errno), errno = 0;
    n = fwprintf(f, L"<%s>", L"\x3b1"), printf(" %d %d %d\n", n, errno, ferror(f)), errno = 0;
    fclose(f), bytes_of("none.txt");
    f = fopen("none.txt", "r");
    printf("%x", fgetwc(f)), n = ungetwc(0x101, f), printf(" %x %d\n", n, errno);
    fclose(f);
    f = fopen("odd.bin", "wb"), fputs("abc", f), fclose(f);
    f = fopen("odd.bin", "rb");
    printf("%x", fgetwc(f)), printf(" %x", fgetwc(f)), printf(" %d\n", feof(f) != 0);
    fclose(f);
    f = fopen("empty.txt", "w+");
    n = fwscanf(f, L"%s", text), printf("%d\n", n);
    fclose(f);
}

int main(int argc, char **argv) {
    wchar_t line[40];
    int a = 0, n;
    is_ours = argc > 1;
    both_ways("w", "r");
    both_ways("wb", "rb");
    long_file(0);
    fflush(stdout);
    show(_getws(line)), printf(" %x", getwchar()), printf(" %x", _fgetwchar());
    n = wscanf(L"%d%*c", &a), printf(" %d %d", n, a), show(_getws(line)), printf(" %d %x\n", _getws(line) == 0, getwchar());
    printf("%d\n", wprintf(L"%s %d\n", L"out", 5)), printf("%d\n", _putws(L"a line")), printf("%x %x %x\n", putwchar('p'), _fputwchar('q'), putwc('r', stdout));
    if (is_ours) long_file(1), what_ours_says();
    return 0;
}
