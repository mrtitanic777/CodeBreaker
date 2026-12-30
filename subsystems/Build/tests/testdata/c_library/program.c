/* Sorting, wide characters, the environment, paths and commands of the system. */
#include <direct.h>
#include <errno.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include "show.h"

static void code(void) {
    number(errno);
    errno = 0;
}
static void show(const char *t) {
    if (t == 0) text(" null");
    else bytes(t, strlen(t));
}

static int __cdecl by_number(const void *a, const void *b) {
    const short x = *(const short *)a, y = *(const short *)b;
    return x < y ? -1 : x > y;
}
static int __cdecl by_text(const void *a, const void *b) { return strcmp(a, b); }

static void sorted(void) {
    static short many[3000];
    char words[7][5] = {"pear", "fig", "date", "kiwi", "plum", "lime", "nut"};
    int count, i, bad = 0;
    for (count = 0; count < 3000; count += count < 40 ? 1 : 977) {
        long sum = 0;
        for (i = 0; i < count; ++i) sum += many[i] = (short)(rand() % (count % 3 ? 30000 : 5));
        qsort(many, count, sizeof(many[0]), by_number);
        for (i = 0; i < count; ++i) {
            const short *found = bsearch(&many[i], many, count, sizeof(many[0]), by_number);
            sum -= many[i];
            bad += (i > 0 && many[i - 1] > many[i]) || found == 0 || *found != many[i];
        }
        bad += sum != 0;
        many[count] = -1;
        bad += bsearch(&many[count], many, count, sizeof(many[0]), by_number) != 0;
    }
    number(bad);
    qsort(words, 7, 5, by_text);
    for (i = 0; i < 7; ++i) show(words[i]);
    line();
}

static void wide(void) {
    wchar_t to[10];
    char back[10];
    int i;
    for (i = 0; i < 10; ++i) to[i] = 7;
    number(mbtowc(to, "\xe4", 1));
    number(to[0]);
    number(mbtowc(to, "", 1));
    number(mbtowc(to, "a", 0));
    number(mbtowc(0, "a", 1));
    number(mblen("ab", 2));
    number(mblen("", 1));
    number(mblen(0, 1));
    number(mblen("a", 0));
    number(mbstowcs(to, "abc", 10));
    for (i = 0; i < 5; ++i) number(to[i]);
    number(mbstowcs(to, "xyz", 2));
    for (i = 0; i < 4; ++i) number(to[i]);
    number(mbstowcs(0, "xyz", 0));
    memset(back, '-', 10);
    to[0] = 'p'; to[1] = 0xe4; to[2] = 'q'; to[3] = 0;
    number(wcstombs(back, to, 10));
    bytes(back, 6);
    number(wcstombs(back, to, 1));
    bytes(back, 6);
    number(wcstombs(0, to, 0));
    number(wctomb(back, L'z'));
    bytes(back, 2);
    number(wctomb(0, L'z'));
    number(wctomb(back, 0));
    number(MB_CUR_MAX);
    code();
    line();
}

static void environment(void) {
    char *old;
    number(_putenv("CB_ONE=1"));
    show(getenv("CB_ONE"));
    show(getenv("cb_one"));
    show(getenv("CB_ON"));
    show(getenv("CB_ONE="));
    show(getenv(""));
    old = getenv("CB_ONE");
    number(_putenv("cb_One=two=2"));
    show(getenv("CB_ONE"));
    number(_putenv("CB_TWO=x y"));
    number(system("echo [%CB_ONE%] [%CB_TWO%]"));
    number(_putenv("CB_ONE="));
    show(getenv("CB_ONE"));
    show(getenv("CB_TWO"));
    number(_putenv("CB_ONE="));
    number(_putenv("CB_NO"));
    number(_putenv("CB_TWO="));
    number(system("echo [%CB_TWO%]"));
    number(system("exit 7"));
    number(system("no_such_command 2>nul"));
    number(system(0) != 0);
    line();
}

static void parts(void) {
    static const char *const paths[] = {"", "c:\\a\\b.txt", "a.b.c", "\\x\\", "x/y.z/w", "d:name", "..", ".x", "c:", "\\\\srv\\sh\\f.e", "a\\.b", "dir.ext\\file"};
    char drive[_MAX_DRIVE], folder[_MAX_DIR], name[_MAX_FNAME], extension[_MAX_EXT], all[_MAX_PATH];
    int i;
    for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        _splitpath(paths[i], drive, folder, name, extension);
        show(paths[i]);
        text(" ->");
        show(drive);
        show(folder);
        show(name);
        show(extension);
        _makepath(all, drive, folder, name, extension);
        show(all);
        line();
    }
    _splitpath("c:\\a\\b.txt", 0, 0, name, 0);
    show(name);
    _makepath(all, "c", "a", "b", "c");
    show(all);
    _makepath(all, "d:\\", "a/", "b.", ".c");
    show(all);
    _makepath(all, 0, 0, 0, 0);
    show(all);
    _makepath(all, "", "", "b", "");
    show(all);
    line();
}

static void full(void) {
    static const char *const paths[] = {"c:\\", "c:\\a\\..\\b", "c:\\a\\.\\b\\", "c:/a/b", "c:\\..\\x", "c:\\a\\b\\..\\..\\..", "\\\\srv\\sh\\a\\..\\b", "c:\\a b\\c.d", "c:\\a\\b\\."};
    static const char *const here[] = {"x", ".", "..\\y", "", ".\\z\\..", "x\\"};
    char all[_MAX_PATH], *made, at[_MAX_PATH];
    int i;
    size_t length;
    for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) show(_fullpath(all, paths[i], sizeof(all)));
    line();
    number(_mkdir("cb_full"));
    number(_mkdir("cb_full"));
    code();
    number(_chdir("cb_full"));
    number(_getcwd(at, sizeof(at)) == at);
    length = strlen(at);
    show(at + length - 8);
    at[length - 8] = 0;                         /* the folder above: it is another on each computer */
    for (i = 0; i < sizeof(here) / sizeof(here[0]); ++i) {
        made = _fullpath(0, here[i], 0);
        number(made != 0 && strncmp(made, at, length - 8) == 0);
        show(made == 0 ? 0 : made + length - 8);
        free(made);
    }
    number(_getcwd(all, 3) == 0);
    code();
    number(_fullpath(all, "c:\\abc", 6) == 0);
    code();
    number(_fullpath(all, "c:\\abc", 7) == all);
    made = _getcwd(0, 0);
    number(made != 0 && strlen(made) == length);
    free(made);
    number(_getdrive() == (at[0] & ~0x20) - 'A' + 1);
    number(_chdrive(_getdrive()));
    number(_chdir("no_such"));
    code();
    number(_rmdir("no_such"));
    code();
    number(_chdir(".."));
    number(_access("cb_full", 0));
    number(_rmdir("cb_full"));
    number(_access("cb_full", 0));
    code();
    line();
}

int main(int argc, char **argv) {
    if (argc > 1) abort();
    sorted();
    wide();
    environment();
    parts();
    full();
    return 0;
}
