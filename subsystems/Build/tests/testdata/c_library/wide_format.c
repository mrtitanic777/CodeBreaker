/* 32 bits: printf and scanf for wide characters, to memory and from it. With an argument also what Microsoft's does otherwise. */
#include <errno.h>
#include <float.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int is_ours;

static void show(const wchar_t *text) {
    printf("[");
    for (; *text != 0; ++text) printf(*text >= ' ' && *text < 127 ? "%c" : "<%x>", *text);
    printf("]");
}

static void made(const wchar_t *format, ...) {
    static wchar_t to[600];
    va_list more;
    int count, i;
    for (i = 0; i < 600; ++i) to[i] = 'x';
    va_start(more, format);
    count = vswprintf(to, format, more);
    va_end(more);
    show(format), printf(" %d ", count), show(to), printf("\n");
}

static void cut(size_t size, const wchar_t *format, ...) {
    wchar_t to[12];
    va_list more;
    int count, i;
    for (i = 0; i < 11; ++i) to[i] = 'x';
    to[11] = 0;
    va_start(more, format);
    count = _vsnwprintf(to, size, format, more);
    va_end(more);
    printf("%u %d ", size, count), show(to), printf("\n");
}

static void printed(void) {
    static const wchar_t *const flags[] = {L"", L"-", L"0", L"+", L" ", L"#", L"-0", L"+0#"}, *const sizes[] = {L"", L"5", L"9.4", L".0", L"12.7"};
    static const wchar_t letters[] = L"diuoxXp", points[] = L"eEfgG";
    static const wchar_t wide[] = {'w', 0x101, 'd', 0xe9, 0};
    static const double doubles[] = {0, 1.5, -1234.5678, 1e-7, 1e15};
    wchar_t format[20];
    int i, k, n, count = 7;
    long long_count = 7;
    short short_count[2];
    for (i = 0; i < 8; ++i)
        for (k = 0; k < 5; ++k) {
            for (n = 0; letters[n] != 0; ++n) {
                swprintf(format, L"<%%%s%s%s%c>", flags[i], sizes[k], n % 3 == 1 ? L"l" : n % 3 == 2 ? L"h" : L"", letters[n]);
                made(format, -12345 - n), made(format, 0), made(format, 77);
            }
            for (n = 0; points[n] != 0; ++n) {
                if ((i + k + n) % 5 == 0 && (i == 5 || i == 7) && (points[n] | 0x20) == 'g' && !is_ours) continue;   /* %#g of 0 */
                swprintf(format, L"<%%%s%s%c>", flags[i], sizes[k], points[n]);
                made(format, doubles[(i + k + n) % 5]);
            }
        }
    made(L"%I64d %I64x", 0x89abcdefL, 0x1234567L, 5L, 7L), made(L"100%% \x0101 %q %", 1);
    made(L"%s|%S|%hs|%ls|%hS|%lS", wide, "narrow\xe9", "narrow\xe9", wide, "narrow", wide);
    made(L"%5s|%-5s|%05s|%.2s|%7.3s|%.0s|%5.9s", wide, wide, wide, wide, wide, wide, wide);
    made(L"%9S|%-9S|%.3S|%9.3S", "narrow", "narrow", "narrow", "narrow");
    made(L"%s|%S|%.3s|%10S", 0, 0, 0, 0);
    made(L"%c|%C|%hc|%lc|%hC|%lC", 0x101, 'b', 'c', 0x102, 'd', 0x103);
    made(L"%C|%c|%hc", 0xe9, 0xe9, 0xe9);
    made(L"%4c|%-4c|%04c|%4C|%-4C", 0x101, 'b', 'c', 'd', 'e');
    made(L"%*d|%-*d|%.*d|%*.*f", 6, 5, 6, 5, 4, 5, 9, 2, 2.345), made(L"%*d|%.*d", -6, 5, -4, 5);
    made(L"%d%n%s%ln", 12345, &count, L"abc", &long_count), printf("%d %ld\n", count, long_count);
    short_count[0] = short_count[1] = 9, made(L"abc%hn", short_count), printf("%d %d\n", short_count[0], short_count[1]);
    for (i = 0; i < 9; ++i) cut(i, L"%d %s", 12, L"a\x0101z");
    printf("%d ", _snwprintf(format, 4, L"%d", 1234567)), format[4] = 0, show(format), printf("\n");
}

/* One value of each kind from a text; what was not stored stays 'x'. */
static void read_one(const wchar_t *text, const wchar_t *format) {
    union {
        wchar_t wide[24];
        char narrow[48];
        unsigned number[2];
        double floating;
    } to;
    int i, count, behind = -1;
    wchar_t with_end[40];
    if (text[wcsspn(text, L" ")] == 0 && !is_ours) return;        /* (0 at the end, not EOF) */
    memset(&to, 'x', sizeof to);
    wcscpy(with_end, format), wcscat(with_end, L"%n");
    count = swscanf(text, with_end, &to, &behind);
    show(text), show(format), printf(" %d %d ", count, behind);
    for (i = 0; i < 16; ++i) printf("%02x", (unsigned char)to.narrow[i]);
    printf("\n");
}

/* a character that a narrow text cannot have; %p with 0x; the end, but for a character of the format */
static void read_ours(void) {
    static const wchar_t *const kinds[] = {L"%S", L"%hs", L"%hS", L"%C", L"%h[^ ]", L"%4hc"};
    int i;
    for (i = 0; i < sizeof kinds / sizeof *kinds; ++i) read_one(L"ab\x0101" L"c d", kinds[i]), read_one(L"\x0101" L"c d", kinds[i]);
    read_one(L"0x1fg", L"%p"), read_one(L"a", L"a%c");
}

static void scanned(void) {
    static const wchar_t *const numbers[] = {L"12 x", L" -7,", L"0x1fg", L"017", L"+5", L"", L"  ", L"x", L"\x0661", L"99999999999", L"-", L"1\x0101"};
    static const wchar_t *const how[] = {L"%d", L"%i", L"%u", L"%x", L"%o", L"%hd", L"%ld", L"%3d", L"%1d", L"%I64d"};
    static const wchar_t *const points[] = {L"1.5x", L"-2e3 ", L".5", L"1e", L"abc", L"3\x0661"};
    static const wchar_t *const texts[] = {L"ab\x0101" L"c d", L"  \xe9t\xe9 z", L"", L"a.", L"]-^x"};
    static const wchar_t *const kinds[] = {L"%s", L"%S", L"%hs", L"%ls", L"%hS", L"%lS", L"%c", L"%C", L"%hc", L"%lc", L"%3c", L"%2s", L"%2S", L"%[a-c]", L"%[^ ]", L"%[]-]", L"%h[a-c]", L"%l[a-c]", L"%[a\x0101" L"b]",
        L"%[\x00f0-\x0110" L"ab]", L"%[^\x0101]", L"%[^]a]", L"%[c-a]", L"a%c", L" %c"};
    int i, k, a = 1, b = 2, c = 3;
    for (i = 0; i < sizeof how / sizeof *how; ++i)
        for (k = 0; k < sizeof numbers / sizeof *numbers; ++k) read_one(numbers[k], how[i]);
    for (k = 0; k < sizeof points / sizeof *points; ++k) read_one(points[k], L"%f"), read_one(points[k], L"%lf"), read_one(points[k], L"%3lg");
    for (i = 0; i < sizeof kinds / sizeof *kinds; ++i)
        for (k = 0; k < sizeof texts / sizeof *texts; ++k)
            if (k != 0 || is_ours || !(wcschr(kinds[i], 'S') != 0 && wcschr(kinds[i], 'l') == 0 && kinds[i][1] != '2') && wcscmp(kinds[i], L"%hs") != 0) read_one(texts[k], kinds[i]);
    i = swscanf(L"1,2;\x0101 3", L"%d,%d;\x0101%d", &a, &b, &c), printf("%d %d %d %d\n", i, a, b, c);
    i = swscanf(L"10 20 30", L"%d%*d%d", &a, &b), printf("%d %d %d\n", i, a, b);
    i = swscanf(L"5%6", L"%d%%%d", &a, &b), printf("%d %d %d\n", i, a, b);
    i = swscanf(L"7\x3000" L"8", L"%d%d", &a, &b), printf("%d %d %d\n", i, a, b);
}

int main(int argc, char **argv) {
    is_ours = argc > 1;
    setvbuf(stdout, 0, _IONBF, 0);
    printed();
    scanned();
    if (is_ours) read_ours();
    return 0;
}
