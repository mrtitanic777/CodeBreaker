/* switches: /AM /G2s /Oxs; /AL /G3s /Ox; /AS /G0s /Oxs */
/* Switches on 4 bytes, and changes in place that take a whole value. */
unsigned results[40];
int n, calls;
void put(unsigned v) { results[n++] = v; }
int few(long x) { switch (x) { case 1: return 10; case 100000L: return 20; case -5L: return 30; } return 0; }
int many(long x) { int r = 0; switch (x) { case 0: r = 1; case 1: r += 2; break; case 70000L: r = 3; break; case -1L: r = 4; break; case 65536L: r = 5; break; case 65537L: r = 6; break; case 12: r = 7; break; case -2147483647L: r = 8; break; default: r = 9; } return r; }
int none(long x) { switch (x) { default: return 5; } }
int a[4] = { 1000, -7, 33, 5 };
int *at(int i) { ++calls; return &a[i]; }
volatile int v = 50;
volatile long lv = 100000L;
char c = 100;
void _far start(void)
{
    put(few(1)); put(few(100000L)); put(few(-5)); put(few(100001L)); put(few(65537L));
    put(many(0)); put(many(1)); put(many(70000L)); put(many(-1L)); put(many(65536L)); put(many(65537L)); put(many(12)); put(many(-2147483647L)); put(many(2)); put(none(3));
    *at(0) /= 7; put(a[0]); *at(1) %= 4; put(a[1]); *at(2) *= 3; put(a[2]); put(*at(3) *= *at(2)); put(calls);
    v *= 3; put(v); v /= 7; put(v); v %= 6; put(v); put(v++); put(++v); put(v += 5); lv /= 7; put((unsigned)lv); lv *= 3; put((unsigned)lv); put((unsigned)++lv); put((unsigned)lv--);
    c /= 3; put(c); c %= 5; put(c); c *= 100; put(c);
}
