/* tchar.h: the same program for texts of one byte a character, of one or two (_MBCS, or with DIRECT also _MB_MAP_DIRECT) and wide ones (_UNICODE). */
#ifdef DIRECT
#define _MBCS
#define _MB_MAP_DIRECT
#endif
#include <conio.h>
#include <direct.h>
#include <io.h>
#include <locale.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <ctype.h>
#ifdef _UNICODE
#include <wchar.h>
#endif
#ifdef _MBCS
#include <mbctype.h>
#endif
#include <tchar.h>

#ifdef DIRECT
typedef _TXCHAR character;              /* the texts of the direct functions are of unsigned char */
#else
typedef _TCHAR character;
#endif
#define X(t) ((const character *)_T(t))

static void show(const character *t) {
    printf(" [");
    if (t == 0) printf("null");
    else for (; *t != 0; ++t) printf((unsigned)*t > ' ' && (unsigned)*t < 127 ? "%c" : "<%x>", (unsigned)*t & 0xFF);
    printf("]");
}
static void place(const character *t, const character *in) {
    if (t == 0) printf(" -");
    else printf(" %d", t - in);
}
static int sign(int v) { return v < 0 ? -1 : v > 0; }

static void texts(void) {
#ifdef _UNICODE
    static const character word[] = {'a', 'b', 0x83, 0x5C, 'C', 'a', 'b', 0};      /* (cl takes the \x83 of a wide text through the code page) */
#else
    static const character word[] = "ab\x83\x5c" "Cab";
#endif
    character b[40];
    character *t;
    int i;
    place(_tcschr(word, 'C'), word);
    place(_tcschr(word, '\\'), word);
    place(_tcsrchr(word, 'a'), word);
    place(_tcsstr(word, X("Ca")), word);
    place(_tcspbrk(word, X("C\\")), word);
    place(_tcsspnp(word, X("ab")), word);
    printf(" %d %d %d %d %d %d\n", _tcsspn(word, X("ab")), _tcscspn(word, X("C\\")), _tcsclen(word), _tcsnbcnt(word, 3), _tcsnccnt(word, 4), _tcslen((const _TCHAR *)word));
    printf("%d %d %d %d %d %d", sign(_tcscmp(word, X("abC"))), sign(_tcsicmp(X("ABC"), X("abc"))), sign(_tcsncmp(word, X("abC"), 2)), sign(_tcsnccmp(word, X("abC"), 3)), sign(_tcsnicmp(X("ABC"), X("abd"), 2)), sign(_tcsncicmp(X("ABC"), X("abd"), 3)));
    printf(" %d %d %d %d %d %d\n", sign(_tcscoll(X("abc"), X("abd"))), sign(_tcsicoll(X("ABC"), X("abc"))), sign(_tcsncoll(X("abc"), X("abd"), 2)), sign(_tcsnccoll(X("abc"), X("abd"), 3)), sign(_tcsnicoll(X("ABC"), X("abd"), 2)), sign(_tcsncicoll(X("ABC"), X("abd"), 3)));
    _tcscpy((_TCHAR *)b, (const _TCHAR *)X("ab"));
    show(_tcsncat(b, word + 2, 3));
    show(_tcsnccat(b, word + 2, 2));
    show(_tcslwr(b));
    show(_tcsupr(b));
    show(_tcsrev(b));
    show(_tcsnset(b, 'x', 2));
    show(_tcsncset(b, 'y', 1));
    show(_tcsset(b, 'z'));
    _tcscat((_TCHAR *)b, (const _TCHAR *)X("!"));
    show(b);
    memset(b, 0, sizeof(b));
    show(_tcsncpy(b, word, 3));
    memset(b, 0, sizeof(b));
    show(_tcsnccpy(b, word, 3));
    _tccpy(b, word + 2);
    show(b);
    printf("\n%d %d %x", _tclen(word), _tclen(word + 2), (unsigned)_tcsnextc(word + 2) & 0xFFFF);
    place(_tcsinc(word + 2), word);
    place(_tcsninc(word, 3), word);
    place(_tcsdec(word, word + 4), word);
    printf(" %d %d", sign(_tccmp(X("ab"), X("ac"))), sign(_tccmp(X("b"), X("a"))));
    for (i = 0; i < 2; ++i) {
        _tcscpy((_TCHAR *)b, (const _TCHAR *)word);
        for (t = _tcstok(b, i ? X("C") : X("\\b")); t != 0; t = _tcstok(0, X("b"))) show(t);
    }
    printf("\n");
}

static void kinds(void) {
    _TINT c;                            /* (what the functions take: int, or a wide character) */
    int i;
    unsigned long sums[16] = {0};
    for (c = 1; c < 128; ++c) {
        sums[0] = sums[0] * 3 + (_istalnum(c) != 0);
        sums[1] = sums[1] * 3 + (_istalpha(c) != 0);
        sums[2] = sums[2] * 3 + (_istdigit(c) != 0);
        sums[3] = sums[3] * 3 + (_istgraph(c) != 0);
        sums[4] = sums[4] * 3 + (_istlower(c) != 0);
        sums[5] = sums[5] * 3 + (_istprint(c) != 0);
        sums[6] = sums[6] * 3 + (_istpunct(c) != 0);
        sums[7] = sums[7] * 3 + (_istspace(c) != 0);
        sums[8] = sums[8] * 3 + (_istupper(c) != 0);
        sums[9] = sums[9] * 3 + _totlower(c);
        sums[10] = sums[10] * 3 + _totupper(c);
        sums[11] = sums[11] * 3 + (_istcntrl(c) != 0) + (_istxdigit(c) != 0);
        sums[12] = sums[12] * 3 + (_istlead(c) != 0) + (_istascii(c) != 0);
    }
    for (i = 0; i < 13; ++i) printf(" %08lx", sums[i]);
    printf(" %d %d %d %d\n", _istlead(0x83) != 0, _istlead(0x20) != 0, _istlegal(0x835c) != 0, _istleadbyte('a') != 0);
}

static void files(void) {
    static _TCHAR name[] = _T("generic.tmp");
    _TCHAR line[80], drive[_MAX_DRIVE], folder[_MAX_DIR], file[_MAX_FNAME], type[_MAX_EXT];
    FILE *f = _tfopen(name, _T("w"));
    struct _stat about;
    struct _tfinddata_t found;
    long search;
    int i;
    _ftprintf(f, _T("%d ") _T("%s\n"), 12, _T("words"));
    _fputts(_T("second\n"), f);
    _fputtc('x', f);
    fclose(f);
    f = _tfreopen(name, _T("r"), stdin);
    _ftscanf(f, _T("%d"), &search);
    printf("%ld", search);
    _fgetts(line, 80, f);
    show((character *)line);
    _fgetts(line, 80, f);
    show((character *)line);
    _ungettc(_fgettc(f), f);
    i = _gettc(f);
    printf(" %c", i);
    i = _gettc(f) == _TEOF;
    printf(" %d %d", i, _tstat(name, &about));
    printf(" %ld", (long)about.st_size);
    search = _tfindfirst(name, &found);
    show((character *)found.name);
    printf(" %d", _tfindnext(search, &found));
    _findclose(search);
    fclose(f);
    printf(" %d %d %d\n", _taccess(name, 0), _tremove(name), _taccess(name, 0));
    _tsplitpath(_T("c:\\one\\two.txt"), drive, folder, file, type);
    _tmakepath(line, drive, folder, _T("three"), type);
    show((character *)line);
    _stprintf(line, _T("%s%d"), _T("n"), 5);
    show((character *)line);
    _sntprintf(line, 80, _T("%c%x"), 'n', 255);
    show((character *)line);
    _stscanf(_T("77"), _T("%d"), &search);
    printf(" %ld %d %ld %ld %g", search, _ttoi(_T("12")), _ttol(_T("-3")), _tcstol(_T("ff"), 0, 16), _tcstod(_T("1.5"), 0));
    show((character *)_itot(255, line, 16));
    show((character *)_ultot(8, line, 2));
    _tputenv(_T("GENERIC=yes"));
    show((character *)_tgetenv(_T("GENERIC")));
    show((character *)_tsetlocale(LC_ALL, 0));
    printf(" %d\n", _tenviron != 0);
}

int _tmain(int count, _TCHAR **words) {
    printf("%d %d %d\n", sizeof(_TCHAR), sizeof(TCHAR), count);
#ifdef _MBCS
    _setmbcp(932);
#endif
    texts();
    kinds();
    files();
    return words[1] != 0;
}
