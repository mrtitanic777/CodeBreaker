#define keep_float(x) keep((int)((x) * 1000))
int results[150]; int at;
typedef __int64 I64; typedef unsigned __int64 U64;
struct small { short a, b; }; struct pair { int a, b; }; struct big { int v[5]; double d; char c; }; struct odd { char c[3]; };
struct flags { unsigned a : 3, b : 7; int c : 5; unsigned d : 17; };
double table[3] = { 1.5, -2.25, 1e3 }; float single = 0.1f; I64 wide = 0x123456789ABCDEFi64; U64 uwide = 0xFFFFFFFFFFFFFFF0ui64; struct big given = { { 1, 2, 3 }, 2.5, 'x' }; long double ld = 3.25L;
extern int _exception_code(void); extern void *_exception_info(void); extern int _abnormal_termination(void); void *_alloca(unsigned); double sqrt(double), sin(double), fabs(double), atan2(double, double), pow(double, double); double _cdecl floor(double);
void *_cdecl memcpy(void *, const void *, unsigned); volatile int vol = 4; volatile double vd = 2; int *nothing;
__declspec(thread) int own_of_thread = 11;
void keep(int v) { results[at++] = v; }
void keep64(I64 v) { keep((int)v); keep((int)(v >> 32)); }
struct small make_small(int a) { struct small s; s.a = (short)a; s.b = (short)(a + 1); return s; }
struct pair make_pair(int a) { struct pair p = { 0 }; p.a = a; p.b = a * 2; return p; }
struct big make_big(int a) { struct big b; b = given; b.v[4] = a; b.d *= a; return b; }
struct odd make_odd(void) { struct odd o = { { 7, 8, 9 } }; return o; }
int take(struct big b, struct odd o, int z) { return b.v[4] + (int)b.d + o.c[2] + z; }
double _cdecl sum(int n, ...) { double s = 0; char *p = (char *)(&n + 1); while (n--) { s += *(double *)p; p += 8; } return s; }
float half(float f) { return f / 2; }
double old_float(f, c) float f; char c; { return f + c; }
I64 mix(I64 a, int b, U64 c) { return a * b + (I64)(c / 3) - (a % 1000) + (a << 5) + (a >> 7); }
int tries(int n) {
    int r = 0;
    __try { __try { if (n == 1) *nothing = 3; r += 1; if (n == 2) goto out; if (n == 4) __leave; r += 2; } __finally { r += 10; if (_abnormal_termination()) r += 100; } r += 1000; if (n == 3) return r; }
    __except (_exception_code() == 0xC0000005 ? 1 : 0) { r += 10000; if (_exception_code() == 0xC0000005) r += 5; }
    return r;
out: return -r;
}
int loops(void) { int i, s = 0; for (i = 0; i < 5; i++) { __try { if (i == 2) continue; if (i == 4) break; s += i; } __finally { s += 10; } } return s; }
int longs(I64 v) { switch (v) { case 0x100000001i64: return 1; case 1: return 2; case -1: return 3; } return 0; }
int assigned(struct flags *f, int v) { return (f->b = v) + (f->c += 3) + f->a++ + --f->d; }
void start(void) {
    struct big b, many[3]; struct flags fl = { 1, 2, -3, 70000 }; double d; float f; I64 l; U64 u; int i; char *p; int zero[30] = { 1 }; char text[40] = "hello"; struct pair pp; double *dp; unsigned un = 3000000000u;
    d = table[0] * table[1] + table[2]; keep_float(d); keep_float(single); f = single; f += 1; f *= 1.5; keep_float(f); keep_float(half(3)); keep_float(old_float(1.5f, 2)); keep_float(sum(3, 1.5, 2.5f, 4.0));
    keep(d > 3); keep(d < f); keep(d == d); keep(!d); keep(d && f); keep(f != 0.1); i = (int)-2.75; keep(i); keep((unsigned)3e9); keep((unsigned char)250.9); d = i; keep_float(d); d = un; keep((int)(d / 1000)); f = (float)16777217; keep((int)f);
    keep_float(sqrt(2.0)); keep_float(sin(1.0)); keep_float(fabs(-3.5)); keep_float(atan2(1, 2)); keep_float(pow(2, 0.5)); keep_float(floor(-1.5)); keep_float(ld * 2); d = 5; d++; --d; keep_float(d++); keep_float(d); d /= 4; keep_float(-d); i = 7; i *= 1.5; keep(i);
    l = wide; keep64(l); keep64(l * 3); keep64(l / 1000); keep64(l % 1000); keep64(-l); keep64(~l); l += 5; l <<= 4; keep64(l); l >>= 9; keep64(l); u = uwide; keep64(u / 10); keep64(u % 10); keep64(u >> 60); keep(u > 5); keep(l < wide); keep(l == l); d = (double)l; keep((int)(d / 1e9)); l = (I64)-1e12; keep64(l); d = (double)u; keep((int)(d / 1e15)); keep64(mix(wide, 7, uwide)); keep(!l); keep(l ? 1 : 2); l = -1; keep(longs(l)); keep(longs(1)); keep(longs(0x100000001i64)); l++; keep64(l--); keep64(l); i = 3; i += wide; keep(i);
    keep(make_small(5).b); keep(make_pair(6).b); pp = make_pair(4); keep(pp.a); b = make_big(3); keep(b.v[4]); keep_float(b.d); keep(take(make_big(8), make_odd(), 100)); many[1] = b; many[2] = many[1]; keep(many[2].v[2]); b = i ? many[1] : given; keep(b.c); keep((many[0] = b).v[1]);
    keep(assigned(&fl, 300)); keep(fl.b); keep(fl.c); keep(fl.a); keep(fl.d); for (i = 0; i < 4; i++) keep(tries(i + 1)); keep(loops());
    keep(zero[0] + zero[29]); keep(text[4]); keep(text[39]); p = _alloca(100); memcpy(p, "abcdef", 7); keep(p[3]); vol; vol += 2; keep(vol); vd = vd + 1; keep_float(vd); keep(own_of_thread); own_of_thread += 4; keep(own_of_thread); dp = &table[1]; keep_float(*dp++ + 1); keep(sizeof(struct big) * 100 + sizeof(struct odd));
}
