/* switches: /AM /G2s /Oxs; /AL /G2 /Oxs; /AS /G0s /Ox; /AH /G2s /Oxs; /AMw /G3s /Oxs; /AM /G2s /Od */
/* Huge pointers moved by numbers: small ones have the carry tell whether the segment changes, large ones the shift. */
unsigned results[110];
int n;
void put(unsigned v) { results[n++] = v; }
void putl(unsigned long v) { put((unsigned)v); put((unsigned)(v >> 16)); }
void puth(char _huge *p) { putl((unsigned long)p); }
struct wide { int a[3]; long b; };
char _huge *p;
char _huge *volatile sure;
int _far block[16];
char _huge *up1(char _huge *q) { return q + 1; }
char _huge *up_most(char _huge *q) { return q + 0x7FFF; }
char _huge *up_more(char _huge *q) { return q + 0x8000L; }
char _huge *down1(char _huge *q) { return q - 1; }
char _huge *down_most(char _huge *q) { return q - 0x7FFF - 1; }
char _huge *down_more(char _huge *q) { return q - 0x8001L; }
struct wide _huge *next(struct wide _huge *q) { return q + 3; }
long of_element(struct wide _huge *q) { return q[1].b + q[-1].a[2]; }
void through(char _huge **q) { ++*q; *q += 2; *q -= 5; --*q; }
char _huge *taken(char _huge **q) { char _huge *r = (*q)++; put((unsigned)(r == *q)); return (*q)--; }
int sum(int _huge *q, int count) { int s = 0; while (count--) s += *q++; return s; }
int sum_back(int _huge *q, int count) { int s = 0; while (count--) s = s * 3 + *--q; return s; }
void copy(char _huge *to, char _huge *from) { while (*to++ = *from++) ; }
char _huge *both(char _huge *q, int i) { return q + i + 1; }
int flags_kept(char _huge *q, int a, int b) { int c = a < b; q += 2; return (unsigned)(unsigned long)q == 0 ? c : c + 2; }
void _far start(void)
{
    static char text[] = "steps";
    char _far *t = (char _far *)block;
    int i;
    char _huge *q = (char _huge *)0x5000FFFFL;
    puth(up1(q)); puth(up1(q - 1)); puth(up_most(q)); puth(up_most((char _huge *)0x50008000L)); puth(up_most((char _huge *)0x50008001L));
    puth(up_more(q)); puth(up_more((char _huge *)0x50007FFFL)); puth(up_more((char _huge *)0x50008000L));
    q = (char _huge *)0x50000000L;
    puth(down1(q)); puth(down1(q + 1)); puth(down_most(q)); puth(down_most((char _huge *)0x50008000L)); puth(down_most((char _huge *)0x50007FFFL));
    puth(down_more((char _huge *)0x50008000L)); puth(down_more((char _huge *)0x50008001L));
    puth((char _huge *)next((struct wide _huge *)0x5000FFE1L)); puth((char _huge *)next((struct wide _huge *)0x5000FFE2L));
    p = (char _huge *)0x5000FFFFL; ++p; puth(p); p--; puth(p); p += 2; puth(p); p -= 2; puth(p); puth(p++); puth(p--); puth(p);
    sure = (char _huge *)0x5000FFFFL; ++sure; puth(sure); puth(sure--); puth(sure);
    q = (char _huge *)0x5000FFFEL; through(&q); puth(q); q = (char _huge *)0x5000FFFFL; puth(taken(&q)); puth(q); puth(both(q, -1)); puth(both(q, 1));
    for (i = 0; i < 16; ++i) block[i] = i * 7 + 1;
    put((unsigned)of_element((struct wide _huge *)&block[6])); put(sum((int _huge *)block, 5)); put(sum_back((int _huge *)&block[6], 4));
    put(flags_kept((char _huge *)0x5000FFFEL, 1, 2)); put(flags_kept((char _huge *)0x5000FFFDL, 1, 2)); put(flags_kept((char _huge *)0x5000FFFEL, 2, 1));
    copy((char _huge *)t, (char _huge *)(char _far *)text); for (i = 0; i < 6; ++i) put(t[i]);
}
