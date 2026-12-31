/* Texts whose characters are of one byte or of two, by a code page: mbstring.h, mbctype.h. With a second word that begins with "a" also what
   Microsoft's 2.0 does otherwise. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mbctype.h>
#include <mbstring.h>

typedef unsigned char byte;
#define B(t) ((const byte *)(t))

static int is_all;

static void show(const byte *t, int count) {
    printf(" [");
    for (; count > 0; --count, ++t)
        if (*t > ' ' && *t < 127) printf("%c", *t);
        else printf("<%02x>", *t);
    printf("]");
}
static void text(const byte *t) {
    if (t == 0) printf(" null");
    else show(t, strlen((const char *)t));
}
/* (where in `in` it is) */
static void place(const byte *t, const byte *in) {
    if (t == 0) printf(" -");
    else printf(" %d", t - in);
}
static int sign(int v) { return v == _NLSCMPERROR ? 9 : v < 0 ? -1 : v > 0; }

/* \x83\x5c has the code of \ as its second byte; \x82\x60 and \x82\x81 are a wide A and a; \xb1 is a letter of one byte; \x83 alone is half a character */
static const char *const texts[] = {"", "abc", "aBc", "\x83\x5c", "a\x83\x5c" "b", "\x83\x5c\x83\x5c", "\xb1x\xb1", "\x82\x60z\x82\x81", "\x82\x81Z\x82\x81", "\\\\", "\x5c\x83\x83", "ab\x83\x5c\x82\x60" "cd"};
static const char *const halves[] = {"\x83", "a\x83", "\x83\x5c\x83", "\x82\x60\x82"};
#define COUNT(list) ((int)(sizeof(list) / sizeof(list[0])))

typedef int (__cdecl *kind)(unsigned int);
typedef unsigned int (__cdecl *other)(unsigned int);

/* The ranges for which it says yes, or a sum of them when there are many. */
static void ranges(const char *name, kind f, long end) {
    unsigned long sum = 0;
    long c, from = 0;
    int was = 0, count = 0;
    printf("%s:", name);
    for (c = 0; c <= end; ++c) {
        const int now = c == end ? 0 : f((unsigned)c);
        if (now != was) {
            if (was != 0) {
                if (count++ < 12) printf(" %lx-%lx=%x", from, c - 1, was);
                sum = sum * 31 + from * 7 + c + was;
            }
            from = c;
            was = now;
        }
    }
    if (count > 12) printf(" ... %d ranges %08lx", count, sum);
    printf("\n");
}

static void changes(const char *name, other f, long end) {
    unsigned long sum = 0;
    long c;
    int count = 0;
    printf("%s:", name);
    for (c = 0; c < end; ++c) {
        const unsigned d = f((unsigned)c);
        if (d == (unsigned)c || (d >> 8 == 63 && !is_all)) continue;     /* (with 2.0 a letter that has no other in the page becomes a question mark and a byte) */
        if (count++ < 6) printf(" %lx:%x", c, d);
        sum = sum * 31 + c * 7 + d;
    }
    printf(" %d %08lx\n", count, sum);
}

static int __cdecl kalnum(unsigned c) { return _ismbbkalnum(c); }
static int __cdecl kprint(unsigned c) { return _ismbbkprint(c); }
static int __cdecl kpunct(unsigned c) { return _ismbbkpunct(c); }
static int __cdecl kana(unsigned c) { return _ismbbkana(c); }
static int __cdecl lead(unsigned c) { return _ismbblead(c); }
static int __cdecl trail(unsigned c) { return _ismbbtrail(c); }

static void kinds(void) {
    static const struct {
        const char *name;
        kind f;
        long end;
    } all[] = {{"kalnum", kalnum, 256}, {"kprint", kprint, 256}, {"kpunct", kpunct, 256}, {"kana", kana, 256}, {"lead", lead, 256}, {"trail", trail, 256},
               {"alnum", _ismbcalnum, 65536}, {"alpha", _ismbcalpha, 65536}, {"digit", _ismbcdigit, 65536}, {"graph", _ismbcgraph, 65536}, {"legal", _ismbclegal, 65536}, {"lower", _ismbclower, 65536},
               {"print", _ismbcprint, 65536}, {"punct", _ismbcpunct, 65536}, {"space", _ismbcspace, 65536}, {"upper", _ismbcupper, 65536}, {"hira", _ismbchira, 65536}, {"kata", _ismbckata, 65536},
               {"symbol", _ismbcsymbol, 65536}, {"l0", _ismbcl0, 65536}, {"l1", _ismbcl1, 65536}, {"l2", _ismbcl2, 65536}};
    static const struct {
        const char *name;
        other f;
    } maps[] = {{"tolower", _mbctolower}, {"toupper", _mbctoupper}, {"tohira", _mbctohira}, {"tokata", _mbctokata}, {"tombb", _mbctombb}, {"tombc", _mbbtombc}, {"jistojms", _mbcjistojms}, {"jmstojis", _mbcjmstojis}};
    int c, i;
    for (i = 0; i < COUNT(all); ++i) ranges(all[i].name, all[i].f, all[i].end);
    for (i = 0; i < COUNT(maps); ++i) changes(maps[i].name, maps[i].f, 65536);
    /* (each of these is a macro and a function) */
    for (c = i = 0; c < 256; ++c)
        i += (_ismbbalnum(c) != 0) != ((_ismbbalnum)(c) != 0) || (_ismbbalpha(c) != 0) != ((_ismbbalpha)(c) != 0) || (_ismbbgraph(c) != 0) != ((_ismbbgraph)(c) != 0) ||
             (_ismbbprint(c) != 0) != ((_ismbbprint)(c) != 0) || (_ismbbpunct(c) != 0) != ((_ismbbpunct)(c) != 0) || (_ismbblead(c) != 0) != ((_ismbblead)(c) != 0);
    printf("macros %d\n", i);
}

static void pages(void) {
    static const int numbers[] = {0, 932, 936, 949, 950, 1361, 1252, 437, 12345};
    int i, c, from, was, result;
    for (i = 0; i < COUNT(numbers); ++i) {
        result = _setmbcp(numbers[i]);
        printf("page %d: %d %d,", numbers[i], result, _getmbcp());
        for (c = -1, from = 0, was = 0; c <= 256; ++c) {
            const int now = c == 256 ? 0 : _mbctype[c + 1];
            if (now == was) continue;
            if (was != 0) printf(" %x-%x=%x", from, c - 1, was);
            from = c;
            was = now;
        }
        printf("\n");
        if (i < 5) kinds();
    }
}

/* Whether a character begins at t[at], or the text ends there: elsewhere 2.0 steps before the start or past the end. */
static int begins(const byte *t, int at) {
    int i = 0;
    while (i < at) i += _ismbblead(t[i]) && t[i + 1] != 0 ? 2 : 1;
    return i == at || is_all;
}

static void one(const byte *t) {
    const int length = strlen((const char *)t);
    byte copy[40];
    int i;
    text(t);
    printf(" len %d", _mbslen(t));
    printf(", inc");
    for (i = 0; i < length; ++i)
        if (begins(t, i)) place(_mbsinc(t + i), t);
    printf(", clen");
    for (i = 0; i <= length; ++i)
        if (begins(t, i)) printf(" %d", _mbclen(t + i));
    printf(", nextc");
    for (i = 0; i <= length; ++i)
        if (begins(t, i)) printf(" %x", _mbsnextc(t + i));
    printf(", dec");
    for (i = 0; i <= length; ++i)
        if (begins(t, i)) place(_mbsdec(t, t + i), t);
    printf(", type");
    for (i = 0; i <= length; ++i) printf(" %d", _mbsbtype(t, i));
    printf(", lead");
    for (i = 0; i < length; ++i) printf(" %d %d", _ismbslead(t, t + i), _ismbstrail(t, t + i));
    printf("\n  ccnt");
    for (i = 0; i <= length + 1; ++i) printf(" %d", _mbsnccnt(t, i));
    printf(", bcnt");
    for (i = 0; i <= length + 1; ++i) printf(" %d", _mbsnbcnt(t, i));
    printf(", ninc");
    for (i = 0; i <= length + 1; ++i) place(_mbsninc(t, i), t);
    strcpy((char *)copy, (const char *)t);
    text(_mbsrev(copy));
    strcpy((char *)copy, (const char *)t);
    text(_mbslwr(copy));
    strcpy((char *)copy, (const char *)t);
    text(_mbsupr(copy));
    strcpy((char *)copy, (const char *)t);
    text(_mbsset(copy, 'x'));
    strcpy((char *)copy, (const char *)t);
    text(_mbsset(copy, 0x835c));
    for (i = 0; i < 4; ++i) {
        strcpy((char *)copy, (const char *)t);
        text(_mbsnset(copy, 0x835c, i));
        strcpy((char *)copy, (const char *)t);
        text(_mbsnbset(copy, 0x835c, i));
        strcpy((char *)copy, (const char *)t);
        text(_mbsnset(copy, 'y', i));
        strcpy((char *)copy, (const char *)t);
        text(_mbsnbset(copy, 'x', i));
    }
    memset(copy, '#', sizeof(copy));
    _mbccpy(copy, t);
    show(copy, 3);
    printf("\n");
}

static void two(const byte *a, const byte *b) {
    byte copy[60];
    int i;
    text(a);
    text(b);
    printf(" cmp %d %d %d %d;", sign(_mbscmp(a, b)), sign(_mbsicmp(a, b)), sign(_mbscoll(a, b)), sign(_mbsicoll(a, b)));
    for (i = 0; i < 5; ++i) {
        printf(" %d %d %d %d %d", sign(_mbsncmp(a, b, i)), sign(_mbsnbcmp(a, b, i)), sign(_mbsnicmp(a, b, i)), sign(_mbsnbicmp(a, b, i)), sign(_mbsnbcoll(a, b, i)));
        /* (2.0 takes as many bytes of one text as of the other) */
        if (is_all || _mbsnbcnt(a, i) == _mbsnbcnt(b, i)) printf(" %d %d %d", sign(_mbsncoll(a, b, i)), sign(_mbsnicoll(a, b, i)), sign(_mbsnbicoll(a, b, i)));
    }
    printf(" spn %d %d", _mbsspn(a, b), _mbscspn(a, b));
    place(_mbsspnp(a, b), a);
    place(_mbspbrk(a, b), a);
    if (*b != 0 || is_all) place(_mbsstr(a, b), a);
    printf("\n");
    for (i = 0; i < 5; ++i) {
        memset(copy, '#', sizeof(copy));
        _mbsncpy(copy, b, i);
        show(copy, 6);
        memset(copy, '#', sizeof(copy));
        _mbsnbcpy(copy, b, i);
        show(copy, 6);
        strcpy((char *)copy, (const char *)a);
        text(_mbsncat(copy, b, i));
        strcpy((char *)copy, (const char *)a);
        text(_mbsnbcat(copy, b, i));
    }
    strcpy((char *)copy, (const char *)a);
    text(_mbscat(copy, b));
    text(_mbscpy(copy, b));
    printf("\n");
}

static void strings(void) {
    static const unsigned sought[] = {0, 'a', '\\', 'c', 0x835c, 0x8281, 0xb1, 0x83, 0x5c83};
    int i, k;
    byte copy[60], *at;
    for (i = 0; i < COUNT(texts); ++i) {
        one(B(texts[i]));
        printf("  chr");
        for (k = 0; k < COUNT(sought); ++k) {
            place(_mbschr(B(texts[i]), sought[k]), B(texts[i]));
            place(_mbsrchr(B(texts[i]), sought[k]), B(texts[i]));
        }
        printf("\n");
    }
    for (i = 0; i < COUNT(texts); ++i)
        for (k = 0; k < COUNT(texts); ++k) two(B(texts[i]), B(texts[k]));
    strcpy((char *)copy, "\x83\x5c" "a\\b\x83\x5c\\\\c");
    for (at = _mbstok(copy, B("\\")); at != 0; at = _mbstok(0, B("\\"))) text(at);
    strcpy((char *)copy, "a\x83\x5c" "b\x82\x60" "c");
    for (at = _mbstok(copy, B("\x82\x60\x83\x5c")); at != 0; at = _mbstok(0, B("\x82\x60\x83\x5c"))) text(at);
    at = _mbsdup(B("\x83\x5c"));
    text(at);
    free(at);
    printf(" %d\n", sign(_mbccmp(B("\x83\x5c" "a"), B("\x83\x5c" "b"))));
}

int main(int count, char **words) {
    int i, k;
    is_all = count > 1 && words[1][0] == 'a';
    if (count > 1 && words[1][0] == 'h') {
        _setmbcp(932);
        for (i = 0; i < COUNT(halves); ++i) one(B(halves[i]));
        for (i = 0; i < COUNT(halves); ++i)
            for (k = 0; k < 4; ++k) {
                two(B(halves[i]), B(texts[k]));
                two(B(texts[k]), B(halves[i]));
            }
        return 0;
    }
    pages();
    _setmbcp(932);
    strings();
    _setmbcp(0);
    printf("one byte each\n");
    strings();
    return 0;
}
