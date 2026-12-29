#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define STR(x) #x
#define CAT(a, b) a##b
#define N 5
#if defined(M_I86) && _MSC_VER >= 800 && !defined(NOT)
#define KIND 1
#else
#define KIND 2
#endif
int results[70]; int at;
enum color { RED, GREEN = 5, BLUE }; typedef struct node { struct node *next; int v; } NODE; typedef int (*OP)(int, int);
typedef unsigned char BYTE; typedef unsigned long DWORD; volatile int port; NODE nodes[4];
int _far results2[3]; long lv = -5L; unsigned long ulv = 3000000000UL;
void keep(int v) { results[at++] = v; }
int add(a, b) int a; int b; { return a + b; }
int old(c, l, u) char c; long l; unsigned char u; { return (int)(c + l + u); }
int mul(int a, int b) { return a * b; }
int _pascal pas(int a, long b, char c) { return a * 100 + (int)b * 10 + c; }
int _fastcall fast(int a, int b, int c, int d) { return a * 8 + b * 4 + c * 2 + d; }
int _cdecl many(int n, ...) { int *p = &n + 1, s = 0; while (n--) s += *p++; return s; }
OP ops[] = { add, mul };
int go(int n) { int s = 0; again: s += n; if (--n > 0) goto again; if (s > 100) goto out; s = -s; out: return s; }
int nest(int a, int b) { switch (a) { case 0: switch (b) { case 1: return 11; default: break; } b += 3; case 1: b++; break; case 1000: b = 2; break; case -1: b = 3; } return b; }
char *skip(char *s) { while (*s == ' ' || *s == '\t') ++s; return s; }
int copy(char *d, const char *s) { int n = 0; while ((*d++ = *s++) != 0) n++; return n; }
int same(char _far *a, char _far *b) { while (*a && *a == *b) { a++; b++; } return *a - *b; }
int sort(int *v, int n) { int i, j, t, moves = 0; for (i = 0; i < n - 1; i++) for (j = i + 1; j < n; j++) if (v[i] > v[j]) { t = v[i]; v[i] = v[j]; v[j] = t; moves++; } return moves; }
static char buffer[20]; static int numbers[6] = { 9, 4, 7, 1, 8, 2 };
int hash(const char *s) { DWORD h = 5381; while (*s) h = h * 33 ^ (BYTE)*s++; return (int)(h ^ h >> 16); }
void _far start(void) {
    int i, j; NODE *p; long l; unsigned long ul; unsigned u; char c; BYTE b; static int seen[3]; int _far *f = results2;
    keep(MAX(3, 4)); keep(STR(a b)[2]); keep(CAT(1, 2)); keep(KIND); keep(BLUE); keep(sizeof(NODE)); keep(sizeof "abcd"); keep(__LINE__ > 5);
    keep(add(2, 3)); keep(old(-1, 300L, 200)); keep(ops[1](6, 7)); keep(pas(1, 2L, 3)); keep(fast(1, 2, 3, 4)); keep(many(3, 10, 20, 30)); keep(go(5)); keep(go(20));
    keep(nest(0, 1)); keep(nest(0, 2)); keep(nest(1000, 5)); keep(nest(-1, 5)); keep(nest(7, 5));
    for (i = 0; i < 4; i++) { nodes[i].v = i * i; nodes[i].next = i < 3 ? &nodes[i + 1] : 0; }
    for (j = 0, p = nodes; p; p = p->next) j += p->v; keep(j);
    keep(*skip("  \tx")); keep(copy(buffer, "hello")); keep(buffer[4]); keep(same(buffer, "help")); keep(sort(numbers, 6)); keep(numbers[0] * 10 + numbers[5]); keep(hash("CodeBreaker"));
    l = lv; l *= 1000; keep((int)(l / 7)); keep((int)(l % 7)); l <<= 3; keep((int)(l >> 5)); l -= 1; keep((int)l); l = -l; keep((int)(l >> 16)); ul = ulv; keep((int)(ul / 1000)); keep((int)(ul >> 20)); keep(ul > 5); keep(lv < 0); keep((int)(ul % 77));
    u = 60000u; keep(u > 5); keep((int)(u / 9)); u += 10000; keep(u); keep(-1 < 0u); keep((u ^ 0x55) & ~3); c = 'a'; c += 200; keep(c); b = 250; b += 10; keep(b); keep(b++ + ++b); keep(b); b <<= 7; keep(b); i = 7; i /= 2; i %= 2; keep(i); i -= 9; i >>= 1; keep(i);
    port = 3; port++; keep(port); keep(&nodes[3] - &nodes[1]); f[1] = 9; f[1] *= 3; keep(*(f + 1)); keep(!i); keep(!!i); keep(i && !j || port == 4); keep((i = 3, i + 1)); seen[1]--; keep(seen[1]); j = 0; do { if (j == 3) break; } while (++j < 10); keep(j);
    { int _far *q = f; q += 2; *q = 12; keep(results2[2]); keep((int)(q - f)); } keep(~i); keep(+c); keep(i ? 2 : 3L > 2);
}
