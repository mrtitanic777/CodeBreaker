/* switches: /AM /G2s /Oxs; /AL /G2s /Ox; /AS /G0s /Oxs; /AH /G2s /Oxs; /AMw /G3s /Oxs */
/* Huge pointers whose offsets run over, and pointers based on a segment, a pointer and themselves. */
unsigned results[64];
int n;
void put(unsigned v) { results[n++] = v; }
void putl(unsigned long v) { put((unsigned)v); put((unsigned)(v >> 16)); }
int _far block[8];
int _far *far_at = block;
int _huge *hp;
char _huge *moved(char _huge *p, long by) { return p + by; }
char _huge *back(char _huge *p, long by) { return p - by; }
int _huge *element(int _huge *p, long i) { return &p[i]; }
long read(long _huge *p, long i) { return p[i]; }
int less(char _huge *p, char _huge *q) { return (p < q) + 2 * (p <= q) + 4 * (p == q); }
long apart(char _huge *p, char _huge *q) { return p - q; }
long apart2(int _huge *p, int _huge *q) { return p - q; }
char _huge *step(char _huge **p) { return (*p)++; }
char _huge *steps(char _huge **p) { *p += 40000L; return --*p; }
#pragma warning(disable:4759)
int _based((_segment)far_at) *near_block;
int in_block(int i) { near_block = (int _based((_segment)far_at) *)(unsigned)(int _far *)block; return near_block[i]; }
_segment held;
int by_segment(int _based(held) *p) { return *p + p[1]; }
int by_void(_segment s, int _based(void) *p) { return *(s:>p); }
void _far start(void)
{
    char _huge *p = (char _huge *)0x5000FFF0L, _huge *q;
    int i;
    for (i = 0; i < 8; ++i) block[i] = i * 11 + 1;
    putl((unsigned long)moved(p, 5L)); putl((unsigned long)moved(p, 0x20L)); putl((unsigned long)moved(p, 0x23456L)); putl((unsigned long)back(moved(p, 0x23456L), 0x23456L));
    putl((unsigned long)element((int _huge *)p, 0x9000L)); q = moved(p, 0x10010L);
    put(less(p, q)); put(less(q, p)); put(less(p, p)); putl(apart(q, p)); putl(apart(p, q)); putl(apart2((int _huge *)q, (int _huge *)p));
    q = p; for (i = 0; i < 20; ++i) step(&q); putl((unsigned long)q); putl((unsigned long)steps(&q)); putl((unsigned long)step(&q));
    hp = (int _huge *)block; put(*hp++); put(*++hp); put(hp[2]); put(*(hp + 3L)); put((unsigned)read((long _huge *)block, 1L));
    put(in_block(3)); held = (_segment)block; put(by_segment((int _based(held) *)(unsigned)(int _far *)&block[4]));
    put(by_void((_segment)block, (int _based(void) *)(unsigned)(int _far *)&block[6]));
}
