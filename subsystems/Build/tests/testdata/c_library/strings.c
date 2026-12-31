/* string.h, ctype.h and the heap: every pair of some odd texts, every count, every character. */
#include <ctype.h>
#include <errno.h>
#include <io.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include "show.h"

static const char *const texts[] = {"", "a", "b", "A", "ab", "aB", "abc", "abcabd", "bc", "\x80", "\xff" "a", "a\x80", "zz top", "ZZ TOP", "[", "_", " \t,;"};
#define COUNT (sizeof(texts) / sizeof(texts[0]))

static int sign(int v) { return v < 0 ? -1 : v > 0; }

/* Where a pointer leads: the distance, -1 for null. */
static void place(const char *from, const char *found) { number(found == 0 ? -1L : (long)(found - from)); }

static void compared(void) {
    unsigned i, j, n;
    for (i = 0; i < COUNT; ++i) {
        for (j = 0; j < COUNT; ++j) {
            const char *a = texts[i], *b = texts[j];
            char room[40];
            number(strcmp(a, b));
            number(sign(_stricmp(a, b)));
            number(sign(strcoll(a, b)));
            place(a, strstr(a, b));
            place(a, strpbrk(a, b));
            number((long)strspn(a, b));
            number((long)strcspn(a, b));
            for (n = 0; n < 4; ++n) {
                number(sign(strncmp(a, b, n)));
                number(sign(_strnicmp(a, b, n)));
                memset(room, '#', sizeof(room));
                strcpy(room, a);
                strncat(room, b, n);
                bytes(room, 12);
                strncpy(room, b, n);
                bytes(room, 9);
            }
            strcat(strcpy(room, a), b);
            bytes(room, strlen(room) + 1);
        }
        line();
    }
}

static void searched(void) {
    static const char in[] = "a\x80" "b\0ca";
    int c;
    unsigned n;
    for (c = -2; c < 300; ++c) {
        place(in, strchr(in, c));
        place(in, strrchr(in, c));
        place(in, memchr(in, c, sizeof(in)));
    }
    line();
    for (n = 0; n < sizeof(in); ++n) {
        place(in, memchr(in, 'a', n));
        number(sign(memcmp(in, "a\x80" "b\0cb", n)));
        number(sign(memcmp("a\x80" "b\0cb", in, n)));
    }
    line();
}

/* Overlaps in both directions, and what stands around a block stays. */
static void moved(void) {
    unsigned from, to, n;
    for (from = 0; from < 6; ++from)
        for (to = 0; to < 6; ++to)
            for (n = 0; n < 11; ++n) {
                char block[20];
                unsigned i;
                for (i = 0; i < sizeof(block); ++i) block[i] = (char)('a' + i);
                if (memmove(block + to, block + from, n) != block + to) text("?");
                bytes(block, sizeof(block));
                memset(block + to, 0x100 + '=', n);
                bytes(block, sizeof(block));
            }
    line();
}

static void words(const char *from, const char *between, const char *then) {
    char room[40], *word;
    strcpy(room, from);
    text(" :");
    for (word = strtok(room, between); word != 0; word = strtok(0, then)) bytes(word, strlen(word));
    number(strtok(0, then) == 0);
}

static void changed(void) {
    char room[300];
    int c;
    for (c = 1; c < 256; ++c) room[c - 1] = (char)c;
    room[255] = 0;
    bytes(_strupr(room), 255);
    line();
    for (c = 1; c < 256; ++c) room[c - 1] = (char)c;
    bytes(_strlwr(room), 255);
    line();
    bytes(_strrev(strcpy(room, "abcd")), 5);
    bytes(_strrev(strcpy(room, "abc")), 4);
    bytes(_strrev(strcpy(room, "")), 1);
    bytes(_strset(strcpy(room, "abcd"), 'x'), 5);
    bytes(_strnset(strcpy(room, "abcd"), 'y', 2), 5);
    bytes(_strnset(strcpy(room, "abcd"), 'y', 9), 5);
    number((long)strxfrm(room, "xyz", 10));
    bytes(room, 4);
    place(room, _memccpy(room, "12345", '3', 5));
    place(room, _memccpy(room, "12345", '9', 5));
    number(sign(_memicmp("abC", "ABd", 3)));
    number(_memicmp("abC", "ABd", 2));
    line();
    words("a b  c", " ", " ");
    words(",,a,b;c,d", ",", ",;");
    words("", ",", ",");
    words(",,,", ",", ",");
    words("abc", "", "");
    line();
}

static void characters(void) {
    int c;
    for (c = -1; c < 256; ++c) {
        number((isalpha(c) != 0) + 2 * (isupper(c) != 0) + 4 * (islower(c) != 0) + 8 * (isdigit(c) != 0) + 16 * (isxdigit(c) != 0) + 32 * (isspace(c) != 0));
        number((ispunct(c) != 0) + 2 * (isalnum(c) != 0) + 4 * (isprint(c) != 0) + 8 * (isgraph(c) != 0) + 16 * (iscntrl(c) != 0));
        number((__isascii(c) != 0) + 2 * (__iscsym(c) != 0) + 4 * (__iscsymf(c) != 0));
        number(toupper(c));
        number(tolower(c));
        number(__toascii(c));
    }
    line();
}

static void errors(void) {
    int i;
    for (i = -1; i < 45; ++i) {
        text(strerror(i));
        line();
    }
    errno = ENOENT;
    text(_strerror("before"));
    text(_strerror(0));
    text(_strerror(""));
}

static void heap(void) {
    static char *blocks[60];
    unsigned i, j, bad = 0;
    for (i = 0; i < 60; ++i) {
        blocks[i] = malloc(i * 7);
        if (blocks[i] == 0 || _msize(blocks[i]) < i * 7) ++bad;
        memset(blocks[i], (int)i, i * 7);
    }
    for (i = 0; i < 60; i += 2) {
        blocks[i] = realloc(blocks[i], i * 13 + 1);
        for (j = 0; j < i * 7; ++j) bad += blocks[i][j] != (char)i;
    }
    for (i = 1; i < 60; i += 2) free(blocks[i]);
    for (i = 1; i < 60; i += 2) {
        blocks[i] = calloc(i, 3);
        for (j = 0; j < i * 3; ++j) bad += blocks[i][j] != 0;
        memset(blocks[i], 1, i * 3);
    }
    for (i = 0; i < 60; i += 2)
        for (j = 0; j < i * 7; ++j) bad += blocks[i][j] != (char)i;
    number(bad);
    number(_heapchk() == _HEAPOK);
    number(_expand(blocks[59], 10) == blocks[59]);
    for (i = 0; i < 60; ++i) free(blocks[i]);
    free(0);
    number(realloc(malloc(3), 0) == 0);
    number(realloc(0, 5) != 0);
    number(_heapmin());
    errno = 0;
    number(malloc((size_t)-40) == 0);
    number(errno);
    blocks[0] = _strdup("a copy");
    text(blocks[0]);
    line();
}

int main(void) {
    compared();
    searched();
    moved();
    changed();
    characters();
    errors();
    heap();
    return 0;
}
