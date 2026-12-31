/* _alloca in 16 bits: the room, what the function keeps on the stack, and arguments that wait there; and localeconv with /J (_charmax). */
#ifdef _WINDOWS
#include <windows.h>
#endif
#include <locale.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>

static int sum(const char *a, const char *b, int n) {
    int s = 0;
    while (n-- > 0) s += a[n] * 2 + b[n];
    return s;
}

/* Its variables stay in SI and DI over the calls. */
static int in_a_loop(int times, const char *text) {
    register int i;
    char *rooms[8];
    int s = 0;
    for (i = 0; i < times; ++i) {
        rooms[i] = _alloca(strlen(text) + 1 + i);
        strcpy(rooms[i], text + i);
    }
    for (i = 0; i < times; ++i) {
        printf(" %s", rooms[i]);
        s += strlen(rooms[i]);
    }
    return s;
}

/* The room is made while the arguments of another call are on the stack. */
static int in_an_argument(const char *text, int n) { return sum(strcpy(_alloca(n + 1), text), text, n); }

static int many(char *room, long a, long b, long c, int d) {
    strcpy(room, "room");
    return room[0] == 'r' && a == 0x11112222L && b == 0x33334444L && c == 0x55556666L && d == 0x7777;
}
static int behind_many(int n) { return many(_alloca(n), 0x11112222L, 0x33334444L, 0x55556666L, 0x7777); }

static int sizes(void) {
    char *a = _alloca(0), *b = _alloca(1), *c = _alloca(2), *d = _alloca(7), *e = _alloca(100);
    memset(e, 1, 100);
    return a - b >= 2 && b - c >= 2 && c - d >= 8 && d - e >= 100 && ((unsigned)b & 1) == 0 && ((unsigned)d & 1) == 0;
}

static int none(unsigned n) { return _alloca(n) == NULL; }

#ifdef _WINDOWS
int PASCAL WinMain(HINSTANCE self, HINSTANCE before, LPSTR line, int show) {
    char text[80];
    sprintf(text, "%d %d %d %d %d", in_an_argument("another text", 12), sizes(), none(60000U), none(100), behind_many(20));
    MessageBox(0, text, "room", 0);
    return 0;
}
#else
int main(int count, char **words) {
    const struct lconv *const country = localeconv();
    printf("%d\n", in_a_loop(5, "a text"));
    printf("%d\n", in_an_argument("another text", 12));
    printf("%d %d %d\n", sizes(), none(60000U), none(100));
    printf("%d %d\n", (unsigned char)country->frac_digits, (unsigned char)country->p_sep_by_space);
    if (count > 1) printf("%d %d\n", behind_many(20), none(65535U));
    return 0;
}
#endif
