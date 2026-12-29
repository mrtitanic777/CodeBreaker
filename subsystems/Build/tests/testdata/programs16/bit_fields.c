/* switches: /AM /G2s /Oxs; /AL /G2s /Ox; /AS /G0s /Oxs; /AMw /G3s /Oxs */
/* Bit fields read, written, changed and used as values. */
struct f { unsigned a : 3; unsigned b : 5; unsigned c : 8; int d : 4; int e : 12; unsigned char g : 2; unsigned h : 10; unsigned long k : 20; long m : 12; unsigned l : 1; unsigned w : 16; };
unsigned results[64];
int n;
struct f g = { 5, 17, 200, -3, -1000, 2, 777, 700000UL, -5, 1, 40000U };
struct f _far fg;
void put(unsigned v) { results[n++] = v; }
int calls;
struct f *next(void) { ++calls; return &g; }
void all(struct f _far *p) { put(p->a); put(p->b); put(p->c); put(p->d); put(p->e); put(p->g); put(p->h); put((unsigned)p->k); put((unsigned)(p->k >> 16)); put((int)p->m); put(p->l); put(p->w); }
int set_d(struct f *p, int x) { return p->d = x; }
unsigned old_b(struct f *p) { return p->b++; }
int minus(struct f *p) { return --p->d; }
void sums(struct f *p, int x) { p->a += x; p->b -= 3; p->c <<= 1; p->e *= x; p->k += 5; p->h /= 7; p->m |= 1; p->w ^= 0xFF; }
int truth(struct f *p) { int r = 0; if (p->l) r = 1; if (p->d < 0) r |= 2; if (!p->a) r |= 4; return r + (p->b == 14 ? 8 : 0); }
void _far start(void)
{
    struct f here;
    all(&g);
    put(set_d(&g, 7)); put(set_d(&g, 9)); put(old_b(&g)); put(minus(&g)); put(truth(&g));
    sums(&g, 3);
    all(&g);
    fg = g; fg.a = 0; fg.l = 0; fg.k = 0xFFFFFUL; fg.e = -1;
    all(&fg);
    here = g; here.d = here.d + here.a; here.b = 31; put(here.d); put(here.b); put(here.a);
    next()->a += 2; put(next()->a++); put(g.a); put(calls);
    put(truth(&g));
}
