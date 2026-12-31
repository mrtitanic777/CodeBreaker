/* 16 bits: far texts and blocks, and the two heaps, in every memory model. */
#ifdef _WINDOWS
#include <windows.h>
#endif
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* What is said is shown line by line. */
static char line[400];
static void say(const char *format, ...) {
    size_t length;
    va_list more;
    va_start(more, format);
    vsprintf(line + strlen(line), format, more);
    va_end(more);
    length = strlen(line);
    if (length == 0 || line[length - 1] != '\n') return;
    line[length - 1] = 0;
#ifdef _WINDOWS
    MessageBox(0, line, "far", 0);
#else
    puts(line);
#endif
    line[0] = 0;
}

static char __far there[60] = "there";
static char __far *put(const char __far *text) { return _fstrcpy(there, text); }
static int at(const char __far *found, const char __far *in) { return found == 0 ? -1 : (int)(found - in); }
#ifdef _WINDOWS
#define _nheapchk() _HEAPOK             /* (1.52c has none for Windows) */
#endif

static int sign(int n) { return n < 0 ? -1 : n > 0; }

static void texts(void) {
    char __far *word;
    say("%Fs %u|", put("One, two; three"), _fstrlen(there));
    say("%Fs|", _fstrcat(there, " four"));
    say("%Fs|", _fstrncat(there, "abcdef", 3));
    say("%Fs|", _fstrncpy(put("xxxxxxxx"), "ab", 4));
    say("%d %d\n", there[3], there[4]);
    put("One, two; three");
    say("%d %d %d %d %d %d\n", at(_fstrchr(there, 't'), there), at(_fstrchr(there, 'z'), there), at(_fstrrchr(there, 't'), there), at(_fstrchr(there, 0), there),
           at(_fstrstr(there, "two"), there), at(_fstrstr(there, "tree"), there));
    say("%d %u %u\n", at(_fstrpbrk(there, ";,"), there), _fstrspn(there, "enO"), _fstrcspn(there, " "));
    say("%d %d %d %d %d %d\n", sign(_fstrcmp("ab", "abc")), sign(_fstrcmp("b", "abc")), sign(_fstrncmp("abx", "aby", 2)), sign(_fstricmp("ABC", "abd")), sign(_fstricmp("ABC", "abc")),
           sign(_fstrnicmp("ABx", "aby", 3)));
    for (word = _fstrtok(there, ",; "); word != 0; word = _fstrtok(0, ",; ")) say("[%Fs]", word);
    say("%Fs|", _fstrupr(put("aBc")));
    say("%Fs|", _fstrlwr(there));
    say("%Fs|", _fstrrev(put("abcde")));
    say("%Fs|", _fstrnset(there, 'x', 2));
    say("%Fs\n", _fstrset(there, '*'));
}

static void blocks(void) {
    static char __far other[20];
    _fmemset(there, 'q', 10);
    there[10] = 0;
    say("%Fs %Fs|", there, (char __far *)_fmemcpy(other, there, 11));
    put("0123456789");
    _fmemmove(there + 2, there, 6);
    say("%Fs|", there);
    say("%d %d %d", at(_fmemchr(there, '3', 20), there), sign(_fmemcmp("abc", "abd", 3)), _fmemicmp("ABC", "abc", 3));
    say(" %d", at(_fmemccpy(other, "abcdef", 'c', 6), other));
    other[3] = 0;
    say(" %Fs\n", other);
}

static void heaps(void) {
    char __far *f = _fmalloc(100), __far *g;
    char __near *n = _nmalloc(100), __near *m;     /* (n is given to printf as char *: where data is far, it takes a far pointer for %Ns, too) */
    char __huge *h;
    long i, sum = 0;
    say("%d %d %u %u ", f != 0, n != 0, _fmsize(f), _nmsize(n));
    _fstrcpy(f, "far text");
    _fstrcpy(n, "near text");
    f = _frealloc(f, 30000);
    n = _nrealloc(n, 500);
    say("%Fs %Ns %u %u ", f, (char *)n, _fmsize(f), _nmsize(n));
    g = _fcalloc(20, 30);
    m = _ncalloc(20, 3);
    for (i = 0; i < 600; ++i) sum += g[(int)i];
    for (i = 0; i < 60; ++i) sum += m[(int)i];
    say("%ld %d %d ", sum, _fheapchk(), _nheapchk());
    say("%Fs %Ns %d %d\n", _fstrdup("copied"), (char *)_nstrdup("near copy"), _fexpand(g, 700) == g, _nexpand(m, 40) == m);
    _ffree(f);
    _nfree(n);
    _ffree(0);
    _nfree(0);
    say("%d %d ", _fheapmin(), _nheapmin());
    h = _halloc(100000L, 1);
    for (i = 0; i < 100000L; ++i) {
        sum += h[i];
        h[i] = (char)(i % 101);
    }
    for (i = 0; i < 100000L; i += 7) sum += h[i];
    say("%d %ld", h != 0, sum);
    _hfree(h);
    h = _halloc(3000L, 30);
    say(" %d", (unsigned)(unsigned long)h);
    _hfree(h);
    say(" %d %d\n", _halloc(6000L, 30) == 0, _halloc(200000L, 8) == 0);
}

static int all(void) {
    texts();
    blocks();
    heaps();
    return 7;
}

#ifdef _WINDOWS
int PASCAL WinMain(HINSTANCE me, HINSTANCE before, LPSTR words, int show) { return all(); }
#else
int main(void) { return all(); }
#endif
