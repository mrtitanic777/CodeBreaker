/* switches: /AM /G2s /Oxs; /AS /G0s /Ox; /AL /G3s /Oxs; /AC /G2s /Ox; /AH /G2s /Oxs; /AMw /G2s /Oxs; /AT /G2s /Oxs; /AM /G2s /Oxs /Gt4; /AM /G2s /Od; /AL /G0s /Od */
/* Static variables of functions, with and without a first value, in blocks within blocks, of the same name, and of every size. */
unsigned results[60]; int n; void _far put(unsigned v) { results[n++] = v; }
struct pair { int a, b; };
int distance(void) { static char here[40]; static char there[40]; char *a = here, *b = there; return a < b ? b - a >= 40 : a - b >= 40; }
int apart(void) { static int here[4]; static int there[4]; int i, r = 0; for (i = 0; i < 4; i++) { here[i] = i; there[i] = 9; } for (i = 0; i < 4; i++) r += here[i]; return r; }
int kinds(void) { static int here = 0; static int there[4] = { 1, 2 }; static int c; here += 3; c += 4; return here + there[1] + c; }
int counts(void) { static int c, d; static long e; static char f; static struct pair g[3]; c++; d += 5; e += 70000L; f--; g[2].b += c; g[0].a += d; return c * 16 + d + (int)(e >> 16) + f + g[2].b + g[0].a + g[1].a; }
int blocks(int k) { static int v; { static int v; v += k; if (v > 3) { static int v; v += 100; return v; } } { static int v; v += 1000; k = v; } return v += k; }
int far_one(int k) { static int _far away[10]; static int next; away[next++] = k; return away[0] + away[next - 1]; }
static int only_here(void) { static int c; return ++c; }
int recursive(int k) { static int deepest; if (k > deepest) deepest = k; return k ? recursive(k - 1) : deepest; }
int *address(void) { static int kept; ++kept; return &kept; }
void _far start(void)
{
    int i;
    put(distance()); put(apart()); for (i = 0; i < 3; i++) { put(kinds()); put(counts()); put(blocks(i + 1)); put(far_one(i + 7)); put(only_here()); put(recursive(4 - i)); put(*address()); }
}
