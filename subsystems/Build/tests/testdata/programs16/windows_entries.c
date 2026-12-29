/* switches: /AM /G2s /Oxs /GA; /AM /G2s /Ox /GA /GEf; /AMw /G2s /Oxs /GD; /AM /G2 /Oxs /GA /GEm; /AS /G2s /Oxs /GA /GEr; /AMw /G2s /Oxs /GD /GEfm; /AMw /G2s /Ox /GD /GEa; /AM /G2s /Oxs /GA /GEs; /AM /G2s /Oxs /GW; /AM /G2 /Oxs /Gq; /AMu /G2s /Oxs; /AMw /G2 /Oxs /Gw; /AM /G0s /Oxs /GA /GEfm; /Alnw /G2s /Oxs; /Asfd /G2s /Ox; /Alfu /G2s /Ox */
/* How functions begin and end for Windows: exported ones, all far ones, with marked frames, with DS from AX, SS or the data group. */
unsigned results[60];
int n;
int g = 3;
long total = 70000L;
void _far put(unsigned v) { results[n++] = v; }
int _far _pascal _export with_variables(int a) { char b[4]; b[a] = (char)(g + a); g++; return b[a] * 2 + g; }
long _far _pascal _export with_long(long a, int b) { total += a; return total - b; }
int _far _pascal _export _loadds with_both(int a) { return g + a; }
int _far plain(int a, int b) { int i, s = 0; for (i = a; i < b; i++) s += i * g; return s; }
int _far leaf(void) { return 3; }
void _far _export nothing(void) { }
void _far _export changes(int _far *p, int by) { int i; for (i = 0; i < 3; i++) p[i] += by; g -= by; }
static int _near inner(int a) { int t[3]; t[0] = a; t[1] = g; t[2] = a - g; return plain(t[0], t[1] + 9) + t[2]; }
int _fastcall _near in_registers(int a, int b) { return a * g - b; }
int _far far_in_registers(int a, int b) { return a * g + b; }
int _far _export early(int a) { if (a == 0) return 1; if (g > 100) return 2; put(a); switch (a) { case 1: return 5; case 2: put(77); return 9; } return a + g; }
int _far _export recursive(int a) { return a < 2 ? a : recursive(a - 1) + recursive(a - 2); }
void _far start(void)
{
    static int three[3] = { 1, 2, 3 };
    long r;
    put(with_variables(2)); r = with_long(80000L, 5); put((unsigned)r); put((unsigned)(r >> 16)); put(with_both(6)); put(plain(1, 5)); put(leaf());
    nothing(); changes(three, 1); put(three[0] * 100 + three[1] * 10 + three[2]); put(g); put(inner(4)); put(in_registers(7, 2)); put(far_in_registers(7, 2));
    put(early(0)); put(early(1)); put(early(2)); put(early(30)); put(recursive(9)); put((unsigned)total);
}
