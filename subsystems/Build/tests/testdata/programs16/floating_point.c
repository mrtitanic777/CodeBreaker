/* switches: /AM /G2s /Oxs; /AL /G2s /Ox /FPi87; /AS /G0s /Oxs /FPi; /AM /G2s /Oxs /FPa; /AL /G3s /Ox /FPa; /AMw /G3s /Oxs; /AS /G0s /Ox /FPi87 */
/* float, double and long double: arithmetic, comparisons, conversions, arguments and results. */
unsigned results[200];
int n;
float f = 1.25f, g = -3.5f, fa[4] = { 1.0f, 2.0f, 4.0f, 8.0f };
double d = 100.75, e = -0.125, da[4] = { 0.5, 1.5, 2.5, 3.5 };
long double l = 12345.5L, m;
double _far fd; float _far ff;
int i = -7; unsigned u = 50000U; long k = -70000L; unsigned long uk = 3000000000UL; char c = -3; unsigned char uc = 200;
void put(unsigned v) { results[n++] = v; }
void putl(long v) { put((unsigned)v); put((unsigned)(v >> 16)); }
void putd(double x) { union { double d; unsigned w[4]; } a; a.d = x; put(a.w[1]); put(a.w[2]); put(a.w[3]); }
double twice(double x) { return x * 2.0; }
float half(float x) { return x / 2; }
long double more(long double x) { return x + 1; }
double _pascal psum(double x, int y, float z) { return x + y - z; }
float _pascal pf(float x) { return -x; }
long double _pascal pl(long double x) { return x * 3; }
double _fastcall qd(int a, double x, int b) { return x * a + b; }
float _fastcall qf(float x) { return x + 1; }
double chosen(int x) { return x ? d : (double)f; }
double loop(double x, double y) { double t = x; int j; for (j = 0; j < 5; j++) t = t * y + x; return t; }
double deep(double a) { return a + (a * 2 + (a * 3 + (a * 4 + (a * 5 + (a * 6 + (a * 7 + (a * 8 + (a * 9 + twice(a)))))))))  - (1 / (a + 1 / (a + 1 / (a + 1 / (a + 1 / (a + twice(a))))))); }
double many(int count, ...) { char *p = (char *)&count; double s = 0; p = (char *)(&count + 1); while (count-- > 0) { s += *(double _far *)(p = p, (char _far *)p); p += 8; } return s; }
int order(double x, double y) { return (x < y) + 2 * (x <= y) + 4 * (x > y) + 8 * (x >= y) + 16 * (x == y) + 32 * (x != y); }
int orders(float x, float y) { int r = 0; if (x < y) r = 1; if (x >= y) r += 2; if (!(x == y)) r += 4; if (x && y) r += 8; if (x || y) r += 16; if (!x) r += 32; return r; }
struct s { int a; double x; float y; } sv = { 1, 2.5, 3.5f };
struct s given(double x) { struct s r; r = sv; r.x = x; r.y = (float)x; return r; }
double (*way)(double) = twice;
void _far start(void)
{
    double t[3]; float h; long double q; struct s w; double _far *p = &t[1]; int j;
    putd(d + e); putd(d - e); putd(e - d); putd(d * f); putd(f / d); putd(d / g); putd(f - g); putd((double)(l - d)); putd(-d);
    putd(i); putd(u); putd(k); putd(uk); putd(c); putd(uc); h = (float)k; putd(h); h = (float)uk; putd(h);
    put((int)g); putl((long)d); putl((long)(d * 1000000.0)); put((unsigned)(u * 1.0)); putl((unsigned long)(double)uk); put((char)g); put((unsigned char)(double)uc);
    putd(twice(d)); putd(half(g)); putd((double)more(l)); putd(psum(d, i, f)); putd(pf(f)); putd((double)pl(l)); putd(qd(3, d, 5)); putd(qf(g)); putd(way(e));
    putd(twice(half((float)twice(d))) + psum(twice(1.5), 2, half(3))); putd(d - twice(d)); putd(d / qd(2, twice(e), 1)); putd(chosen(0)); putd(chosen(1));
    putd(loop(1.5, 0.75)); putd(deep(1.25));
    put(order(1, 2)); put(order(2, 1)); put(order(1.5, 1.5)); put(order(d, e)); put(orders(f, g)); put(orders(g, f)); put(orders(0, 0)); put(orders(f, 0));
    t[0] = d; t[1] = t[2] = f; *p += 2; p[1] -= fa[2]; t[0] *= da[i + 8]; putd(t[0]); putd(t[1]); putd(t[2]);
    putd(t[1]++); putd(++t[1]); putd(t[0]--); f += d; putd(f); f = 1.25f; i *= 1.5; put(i); i = -7; j = 10; j /= 0.3; put(j); k += 0.5; putl(k); uc += 1.9; put(uc);
    h = f; h++; putd(h); q = d; q *= q; m = q; putd((double)m); fd = 7.5; ff = 0.5f; fd = ff + fd; ff = (float)fd; putd(fd); putd(ff);
    w = given(9.25); putd(w.x + w.y); put(w.a); putd(given(2.5).x); for (j = 0; j < 4; ++j) { da[j] = fa[j] * j; fa[j] = (float)da[3 - j]; } putd(da[3]); putd(fa[1]); putd(fa[2]);
    putd(d > e ? f : g); putd((d, e)); put(d ? 1 : 2); put(e && !g); j = 0; while (d > 3.0) { d = d / 2; ++j; } put(j); putd(d); d = 100.75;
    putd(1.0 / 3.0 * u); putd(d * 0 + 1); if (d != 100.75) put(99); if (f) put(98);
}
