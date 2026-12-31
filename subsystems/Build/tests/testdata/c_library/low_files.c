/* io.h: every way to open, texts with CR, LF and ^Z in every place, appending, places, sizes, two numbers for one file. */
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include "show.h"

#define NAME "cb_low.tmp"
#define OTHER "cb_low2.tmp"

static void result(long v) {
    number(v);
    if (v < 0) {
        text("!");
        number(errno);
    }
    errno = 0;
}

static void write_file(const char *name, const void *from, unsigned count) {
    int f = _open(name, _O_CREAT | _O_TRUNC | _O_WRONLY | _O_BINARY, 0600);
    if (count != 0) _write(f, from, count);
    _close(f);
}

/* The file as it is on the disk. */
static void show_file(const char *name) {
    char room[100];
    int n, f = _open(name, _O_RDONLY | _O_BINARY);
    if (f < 0) {
        text(" none");
        return;
    }
    n = _read(f, room, sizeof(room));
    bytes(room, n < 0 ? 0 : n);
    _close(f);
}

static void ways(void) {
    static const int access[] = {_O_RDONLY, _O_WRONLY, _O_RDWR, 3};
    static const int more[] = {0, _O_CREAT, _O_TRUNC, _O_CREAT | _O_TRUNC, _O_CREAT | _O_EXCL, _O_APPEND, _O_APPEND | _O_CREAT};
    unsigned i, j, there;
    for (there = 0; there < 2; ++there)
        for (i = 0; i < 4; ++i)
            for (j = 0; j < 7; ++j) {
                char room[10];
                int f;
                _chmod(NAME, 0600);
                remove(NAME);
                if (there) write_file(NAME, "12345", 5);
                f = _open(NAME, access[i] | more[j] | _O_BINARY, 0600);
                result(f < 0 ? f : 0);
                if (f < 0) continue;
                result(_read(f, room, 2));
                result(_write(f, "xyz", 3));
                result(_tell(f));
                result(_close(f));
                show_file(NAME);
            }
    line();
}

/* Every text of up to four of these characters, read in pieces of 1, 2, 3 and 9. */
static void texts(void) {
    static const char some[] = {'a', '\r', '\n', 0x1a};
    unsigned length, which, i, piece;
    for (length = 0; length <= 4; ++length)
        for (which = 0; which < 1u << 2 * length; ++which) {
            char room[10];
            for (i = 0; i < length; ++i) room[i] = some[which >> 2 * i & 3];
            write_file(NAME, room, length);
            bytes(room, length);
            for (piece = 1; piece < 12; piece += piece == 3 ? 6 : 1) {
                int f = _open(NAME, _O_RDONLY | _O_TEXT), n;
                text(" ");
                do {
                    n = _read(f, room, piece);
                    if (n >= 0) bytes(room, n);
                    else result(n);
                } while (n > 0);
                number(_tell(f));
                number(_eof(f));
                result(_read(f, room, 1));
                _close(f);
            }
            i = _open(NAME, _O_RDWR | _O_TEXT);
            result(_tell(i));
            result(_filelength(i));
            _close(i);
            line();
        }
}

static void written(void) {
    static const char lines[] = "\na\r\n\n\x1a" "b\n";
    char big[1500];
    int f, i;
    f = _open(NAME, _O_CREAT | _O_TRUNC | _O_RDWR | _O_TEXT, 0600);
    result(_write(f, lines, sizeof(lines) - 1));
    result(_tell(f));
    result(_lseek(f, 2, 0));
    result(_write(f, "\n", 1));
    result(_lseek(f, -3, 2));
    result(_lseek(f, -1, 1));
    result(_lseek(f, -100, 1));
    result(_lseek(f, 0, 7));
    result(_setmode(f, _O_BINARY) == _O_TEXT);
    result(_setmode(f, _O_TEXT) == _O_BINARY);
    result(_setmode(f, 5));
    _close(f);
    show_file(NAME);
    line();
    memset(big, '\n', sizeof(big));
    f = _open(NAME, _O_CREAT | _O_TRUNC | _O_RDWR | _O_TEXT, 0600);
    result(_write(f, big, sizeof(big)));
    result(_filelength(f));
    result(_chsize(f, 10));
    result(_filelength(f));
    result(_tell(f));
    result(_chsize(f, 3010));
    result(_filelength(f));
    result(_lseek(f, 9, 0));
    result(_read(f, big, 5));
    bytes(big, 5);
    result(_commit(f));
    _close(f);
    line();

    write_file(NAME, "12345", 5);
    f = _open(NAME, _O_WRONLY | _O_APPEND | _O_BINARY);
    i = _open(NAME, _O_WRONLY | _O_BINARY);
    result(_write(i, "ab", 2));
    result(_write(f, "cd", 2));
    result(_lseek(f, 0, 0));
    result(_write(f, "ef", 2));
    result(_write(i, "gh", 2));
    result(_close(i));
    i = _dup(f);
    result(_lseek(i, 1, 0));
    result(_tell(f));
    result(_close(f));
    result(_write(i, "ij", 2));
    f = _open(OTHER, _O_CREAT | _O_TRUNC | _O_WRONLY | _O_BINARY, 0600);
    result(_dup2(i, f));
    result(_write(f, "kl", 2));
    result(_close(f));
    result(_close(i));
    show_file(NAME);
    show_file(OTHER);
    line();
}

static void wrong(void) {
    char c;
    result(_open("no_such\\file", _O_RDONLY));
    result(_open("no_such", _O_RDONLY));
    result(_open(".", _O_RDONLY));
    result(_open("", _O_RDONLY));
    result(_read(99, &c, 1));
    result(_write(-1, &c, 1));
    result(_lseek(99, 0, 0));
    result(_close(99));
    result(_dup(99));
    result(_isatty(99));
    result(_filelength(99));
    result(_eof(99));
    result(_setmode(99, _O_TEXT));
    result(_chsize(99, 1));
    result(_creat(NAME, 0400));
    result(_close(3));
    result(_open(NAME, _O_WRONLY));
    result(_chmod(NAME, 0600));
    line();
}

int main(void) {
    ways();
    texts();
    written();
    wrong();
    result(remove(NAME));
    result(remove(OTHER));
    result(remove(OTHER));
    line();
    return 0;
}
