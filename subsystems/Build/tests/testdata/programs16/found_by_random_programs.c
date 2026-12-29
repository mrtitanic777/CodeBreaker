/* switches: /AM /G2s /Ox; /AL /G2s /Oxs; /AS /G3s /Ox; /AM /G2s /Od */
/* What the random programs of a kind found (build/compare/random_kinds.hpp). No variable here is without a first value: there is no segment for such ones but */
/* for the records that functions give back. */
struct Three { int a, b, c; };
struct Word { int w; };
struct Byte { char b; };
extern char _huge hb[70000L];     /* (the check of programs has both, each at the start of a segment) */
extern long _huge hl[18000];
double left = 13.375, right = -10.375;
struct Word words[2] = { { 5 }, { 7 } };
struct Byte bytes[2] = { { 3 }, { -4 } };
struct Three threes[2] = { { 1, 2, 3 }, { 4, 5, 6 } };
unsigned results[24] = { 1 };

struct Three given_back(struct Three p) { p.b += 10; return p; }

/* Two branches whose last steps on the 8087 are of the same memory, but not the same. */
double nearly_the_same(int k, double x) {
    if (k > 3) return -right;
    return left * x - x * right;
}
double nearly_the_same_too(int k, double x) {
    if (k > 3) return x + right;
    return x - right;
}

/* A record of a byte or a word is on the stack, not in a register. */
struct Word _fastcall small(char k, struct Word p) { p.w += k; return p; }
int _fastcall smaller(struct Byte p, int k, struct Word q) { return p.b * k + q.w; }

/* An element of a huge array by a number, in its second segment. */
void far_away(void) {
    hb[65540L] = 7;
    hb[4] = 9;
    hl[16385] = 0x12345678L;
    hl[1] = 3;
}

void _far start(void) {
    long i = 65540L;
    threes[1] = given_back(threes[0]);
    results[0] = threes[1].a;
    results[1] = threes[1].b;
    results[2] = threes[1].c;
    results[3] = (unsigned)(int)(nearly_the_same(5, 2.0) * 8.0);
    results[4] = (unsigned)(int)(nearly_the_same(1, 2.0) * 8.0);
    results[5] = (unsigned)(int)(nearly_the_same_too(5, 2.0) * 8.0);
    results[6] = (unsigned)(int)(nearly_the_same_too(1, 2.0) * 8.0);
    words[1] = small(2, words[0]);
    results[7] = words[1].w;
    results[8] = smaller(bytes[1], 6, words[0]);
    far_away();
    results[9] = hb[65540L];
    results[10] = hb[4];
    results[11] = hb[i];
    results[12] = (unsigned)hl[16385];
    results[13] = (unsigned)(hl[16385] >> 16);
    results[14] = (unsigned)hl[1];
}
