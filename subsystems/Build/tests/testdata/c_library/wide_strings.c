/* 32 bits: texts of wide characters, their kinds, and numbers from them and to them. With an argument also all 65,536 characters, and what Microsoft's does otherwise or stops in. */
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* a text, what is not ASCII in base 16 */
static void show(const wchar_t *text) {
    if (text == 0) {
        printf(" null");
        return;
    }
    printf(" [");
    for (; *text != 0; ++text) printf(*text >= ' ' && *text < 127 ? "%c" : "<%x>", *text);
    printf("]");
}
static int sign(int n) { return n < 0 ? -1 : n > 0; }
static void place(const wchar_t *in, const wchar_t *at) { printf(at == 0 ? " none" : " %d", at - in); }

static const wchar_t *const some[] = {L"", L"a", L"A", L"b", L"ab", L"aB", L"abc", L"_", L"\x00e9", L"\x00c9", L"\x0101", L"\x0100", L"\x7fff", L"\x8000", L"\xffff", L"a\x0141"};
#define SOME (sizeof some / sizeof *some)

static void compared(void) {
    int i, k, n;
    for (i = 0; i < SOME; ++i) {
        show(some[i]);
        printf(":");
        for (k = 0; k < SOME; ++k) {
            const wchar_t *const a = some[i], *const b = some[k];
            printf(" %d%d%d%d%d%d", sign(wcscmp(a, b)), sign(wcscoll(a, b)), sign(_wcsicmp(a, b)), sign(_wcsicoll(a, b)), sign(_wcsncoll(a, b, 1)), sign(_wcsnicoll(a, b, 1)));
            for (n = 0; n < 4; ++n) printf(",%d%d", sign(wcsncmp(a, b, n)), sign(_wcsnicmp(a, b, n)));
        }
        printf("\n");
    }
}

static void looked_for(int is_ours) {
    static const wchar_t in[] = L"one, two;three \x0101z o";
    static const wchar_t *const any[] = {L"", L" ", L",;", L"xyz\x0101", L"ono, ", L"two", L"three \x0101", L"o", L"oo", L"one, two;three \x0101z o"};
    static const wchar_t letters[] = {'o', 'e', 0x101, 'q', 0, 0x6f6f};
    int i;
    for (i = 0; i < sizeof letters / sizeof *letters; ++i) place(in, wcschr(in, letters[i])), place(in, wcsrchr(in, letters[i]));
    printf("\n");
    for (i = 0; i < sizeof any / sizeof *any; ++i) {
        wchar_t copy[40], *word;
        place(in, wcsstr(in, any[i])), place(in, wcspbrk(in, any[i]));
        printf(" %u %u:", wcsspn(in, any[i]), wcscspn(in, any[i]));
        wcscpy(copy, in);
        for (word = wcstok(copy, any[i]); word != 0; word = wcstok(0, any[i])) show(word);
        printf("\n");
    }
    place(some[0], wcsstr(some[0], L"a")), place(some[0], wcschr(some[0], 0));
    if (is_ours) place(some[0], wcsstr(some[0], L""));
    printf(" %u %u\n", wcslen(L""), wcslen(in));
}

static void made(void) {
    wchar_t to[20], *copy;
    int n;
    for (n = 0; n < 8; ++n) {
        int i;
        for (i = 0; i < 20; ++i) to[i] = 'x';
        to[19] = 0;
        printf(" %d", wcsncpy(to, L"ab\x0101" L"cd", n) == to), show(to);
        wcscpy(to, L"12"), wcsncat(to, L"ab\x0101" L"cd", n), show(to);
        for (i = 0; i < 20; ++i) to[i] = 'x';
        to[19] = 0;
        printf(" %u", wcsxfrm(to, L"b\x0101" L"cd", n)), show(to);
        wcscpy(to, L"abcd"), show(_wcsnset(to, 0x101, n));
        printf("\n");
    }
    show(wcscat(wcscpy(to, L"to"), L"get\x0101her")), show(_wcsset(to, '*')), show(_wcsset(to + 9, '*'));
    copy = _wcsdup(L"a \x0101 copy"), show(copy), show(_wcsrev(copy)), show(_wcsrev(wcscpy(to, L""))), show(_wcsrev(wcscpy(to, L"abcd")));
    free(copy);
    show(_wcsupr(wcscpy(to, L"az{`@AZ[\x00e9\x00ff\x00b5\x0101\x03b1\x0430"))), show(_wcslwr(wcscpy(to, L"az{`@AZ[\x00c9\x00d7\x00de\x0100\x0391\x0410")));
    printf("\n");
}

/* The characters that are of a kind. */
static void kinds(int most) {
    static const wctype_t all[] = {_UPPER, _LOWER, _DIGIT, _SPACE, _PUNCT, _CONTROL, _BLANK, _HEX, _LEADBYTE, _ALPHA, 0x100, 0xffff};
    int i;
    for (i = 0; i < 24; ++i) {
        int c, before = 0;
        printf("%d:", i);
        for (c = 0; c <= most; ++c) {
            const wint_t w = (wint_t)c;
            const int is = 0 != (i < 12 ? iswctype(w, all[i]) : i == 12 ? iswalpha(w) : i == 13 ? iswupper(w) : i == 14 ? iswlower(w) : i == 15 ? iswdigit(w) : i == 16 ? iswxdigit(w) : i == 17 ? iswspace(w) :
                i == 18 ? iswpunct(w) : i == 19 ? iswalnum(w) : i == 20 ? iswprint(w) : i == 21 ? iswgraph(w) : i == 22 ? iswcntrl(w) : iswascii(w));
            if (is != before) printf(is ? " %x" : "-%x", is ? c : c - 1);
            before = is;
        }
        printf(before ? "-\n" : "\n");
    }
    for (i = 0; i <= most; ++i) {
        const wchar_t w = (wchar_t)i;
        if (towupper(w) != w || towlower(w) != w) printf(" %x:%x:%x", i, towupper(w), towlower(w));
    }
    printf("\n%d %d %d", iswctype(WEOF, 0xffff), iswalpha(WEOF), is_wctype('A', _UPPER));
    for (i = 0; i < 256; ++i)
        if (isleadbyte(i)) printf(" %x", i);
    printf(" %x %x\n", towupper(WEOF), towlower(WEOF));
}

static void numbers(int is_ours) {
    static const wchar_t *const all[] = {L"0", L"  12", L"\t-7x", L"+5", L"0x1f", L"0x", L"017", L"019", L"zz", L"", L"-", L"2147483647", L"2147483648", L"-2147483648", L"-2147483649", L"4294967295", L"4294967296",
        L"-4294967295", L"99999999999999999999", L"1\x0661", L"\x0661", L"\x00a0" L"3", L"12\x0131"};
    static const wchar_t *const doubles[] = {L"1.5", L"  -2.25e2x", L".5", L".", L"1e", L"1e+", L"1d3", L"1e400", L"-1e400", L"1e-400", L"abc", L"", L"0.1", L"123456789012345678", L"\x00a0" L"3", L"3.\x0661"};
    static const int bases[] = {0, 10, 16, 8, 2, 36, 1, 37};
    static wchar_t text[1001];
    int i, k;
    for (i = 0; i < sizeof all / sizeof *all; ++i) {
        if (i == 5 && !is_ours) continue;             /* 0x */
        show(all[i]);
        printf(" %d %ld:", _wtoi(all[i]), _wtol(all[i]));
        for (k = 0; k < sizeof bases / sizeof *bases; ++k) {
            wchar_t *end = 0;
            long n;
            errno = 0;
            n = wcstol(all[i], &end, bases[k]);
            printf(" %ld", n), end != 0 ? place(all[i], end) : (void)printf(" kept"), printf(" %d", errno);
            errno = 0, end = 0;
            n = (long)wcstoul(all[i], &end, bases[k]);
            if (is_ours || errno == 0 || *all[i] != '-') printf(" %lu", n);
            end != 0 ? place(all[i], end) : (void)printf(" kept"), printf(" %d,", errno);
        }
        printf(" %ld\n", wcstol(all[i], 0, 0));
    }
    for (i = 0; i < (int)(sizeof doubles / sizeof *doubles) - !is_ours; ++i) {
        wchar_t *end;
        double d;
        errno = 0;
        d = wcstod(doubles[i], &end);
        show(doubles[i]), printf(" %.17g", d), place(doubles[i], end), printf(" %d %g\n", errno, wcstod(doubles[i], 0));
    }
    for (i = 0; i < 400; ++i) text[i] = '1';
    text[400] = 'e', text[401] = '-', text[402] = '3', text[403] = '9', text[404] = '5';
    if (is_ours) {                      /* (Microsoft's stops in it: its room is too small) */
        wchar_t *end;
        const double d = wcstod(text, &end);
        printf("%.10g", d), place(text, end);
        /* the middle between 1 and the next double, and that with something more far behind */
        wcscpy(text, L"1.00000000000000011102230246251565404236316680908203125");
        for (i = wcslen(text); i < 1000; ++i) text[i] = '0';
        text[1000] = 0;
        printf(" %.17g", wcstod(text, &end)), place(text, end);
        text[999] = '1';
        printf(" %.17g", wcstod(text, &end)), place(text, end), printf("\n");
    }
    for (i = 0; i < 5; ++i) {
        static const long n[] = {0, 1, -1, LONG_MAX, LONG_MIN};
        for (k = 0; k < 5; ++k) {
            static const int by[] = {10, 2, 8, 16, 36};
            wchar_t to[40];
            if (by[k] == 2 && n[i] != 0 && n[i] != 1 && !is_ours) continue;       /* (too small there as well) */
            show(_itow((int)n[i], to, by[k])), show(_ltow(n[i], to, by[k])), show(_ultow(n[i], to, by[k]));
        }
        printf("\n");
    }
}

int main(int argc, char **argv) {
    compared();
    looked_for(argc > 1);
    made();
    kinds(argc > 1 ? 0xffff : 0xff);
    numbers(argc > 1);
    return 0;
}
