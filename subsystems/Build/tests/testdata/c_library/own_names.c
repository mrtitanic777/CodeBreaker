/* A program with functions of its own by names that the library has too: older names, and some standard ones. */
#include "show.h"

int open(int a) { return a + 1; }
int read(int a) { return a + 2; }
int eof(void) { return 3; }
char strdup(char c) { return (char)(c + 1); }
char *itoa(void) { return "mine"; }

/* A heap that gives from one block and never takes anything back; and a move that leans on memcpy. */
static char room[4000];
static unsigned used, given_back;
void *malloc(unsigned size) {
    void *block = room + used;
    used += (size + 7) & ~7u;
    return block;
}
void free(void *block) { given_back += block != 0; }

void *memcpy(void *to, const void *from, unsigned count);
#ifdef _MSC_VER
#pragma function(memcpy)
#endif
void *memmove(void *to, const void *from, unsigned count) {
    char between[100];
    memcpy(between, from, count);
    return memcpy(to, between, count);
}

char *_strdup(const char *text);
int _open(const char *path, int how, ...);
int _read(int file, void *to, unsigned count);

int main(void) {
    char line_[] = "abcdef", c = 0, *copy;
    int f;
    number(used);                               /* what comes before main leaves the program's heap alone */
    copy = _strdup("copied");
    bytes(copy, 7);
    number(copy == room);
    free(copy);
    number(given_back);
    memmove(line_ + 1, line_, 4);
    text(line_);
    number(open(1));
    number(read(1));
    number(eof());
    number(strdup('a'));
    text(itoa());
    f = _open("own_names.c", 0);
    number(_read(f, &c, 1));
    number(c);
    line();
    return 0;
}
