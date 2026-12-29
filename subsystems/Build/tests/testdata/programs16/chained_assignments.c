/* switches: /AM /G2s /Oxs; /AM /G2s /Ox; /AM /G3s /Oxs; /AMw /G2s /Oxs; /AS /G0s /Ox; /AL /G2s /Oxs; /AMw /G3s /Oxsh; /AM /G2s /Od */
/* a = b = v: what comes next reads both, in either order; no read of one may come before what both are given. */
unsigned results[80]; int n; void _far put(unsigned v) { results[n++] = v; }
int y = 3, z = -7; long ly = 70000L; char *text = "chained";
int _far minus(int a, int b) { return a * 10 - b; }
int _far _pascal other_way(int a, int b) { return a * 10 - b; }
long _far of_longs(long a, long b) { return a * 3 - b; }
int _far chars_equal(void) { signed char a, b; a = b = (signed char)(y - 4); return a == (int)b; }
int _far chars_less(void) { signed char a, b; a = b = (signed char)(y - 4); return a <= (int)b; }
int _far chars_sum(void) { signed char a, b; a = b = (signed char)(y - 4); return a * 5 - b; }
int _far chars_cut(void) { unsigned char b; int a; a = b = (unsigned char)(z * 9); return a - b * 2; }
int _far chars_sign(void) { signed char b; int a; a = b = (signed char)(y + 200); return b * 3 - a; }
int _far ints_equal(void) { int a, b; a = b = y - 4; return b * 2 == a + a; }
int _far ints_back(void) { int a, b; a = b = y - 4; return b * 5 - a; }
int _far ints_forth(void) { int a, b; a = b = y - 4; return a * 5 - b; }
int _far ints_three(void) { int a, b, c; a = b = c = y + z; return c * 7 - b * 3 + a; }
int _far ints_call(void) { int a, b; a = b = y - 4; return minus(b * 3, a); }
int _far ints_pascal(void) { int a, b; a = b = y - 4; return other_way(b * 3, a); }
int _far ints_test(void) { int a, b; a = b = z & 6; if (b * 3 > a) return 5; return 6; }
int _far ints_place(void) { int a, b; a = b = y - 1; return text[b] * 2 - text[a]; }
int _far ints_step(void) { int a, b = z; a = b += y; return b * 4 - a; }
int _far longs_equal(void) { long a, b; a = b = ly - 4; return b * 3 == a + a + a; }
long _far longs_back(void) { long a, b; a = b = ly - 4; return b * 3 - a; }
long _far longs_forth(void) { long a, b; a = b = ly - 4; return a * 3 - b; }
long _far longs_call(void) { long a, b; a = b = ly * 2; return of_longs(b + 1, a); }
long _far longs_words(void) { long a; int b; a = b = z * 3; return b * 5L - a; }
int _far words_longs(void) { int a; long b; b = a = z * 3; return (int)(a * 5 - b); }
int _far kept(int v) { int a, b, i, sum = 0; for (i = 0; i < 4; i++) { a = b = v + i; sum += b * 3 - a; } return sum; }
void _far put_long(long v) { put((unsigned)v); put((unsigned)(v >> 16)); }
void _far start(void) {
    put(chars_equal()); put(chars_less()); put(chars_sum()); put(chars_cut()); put(chars_sign());
    put(ints_equal()); put(ints_back()); put(ints_forth()); put(ints_three()); put(ints_call()); put(ints_pascal()); put(ints_test()); put(ints_place()); put(ints_step());
    put(longs_equal()); put_long(longs_back()); put_long(longs_forth()); put_long(longs_call()); put_long(longs_words()); put(words_longs()); put(kept(11));
}
