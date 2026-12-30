/* switches: /AM /G2s /Oxs; /AS /G2s /Od; /AL /G2s /Oxs; /AC /G3s /Ox; /AMw /G2s /Oxs; /ASu /G2s /Ox; /AMu /G3s /Oxs */
// Functions in extern "C" give a record back as C does: in registers, in a static place, or where a near pointer says; those of C++ where a pointer says.
extern "C" unsigned _cdecl results[60];
unsigned _cdecl results[60];
int at = 0;
void put(unsigned n) { results[at++] = n; }

struct Pair { int a, b; };
struct Three { int a, b, c; };
struct Byte { char a; };
struct Odd { char a[3]; };
struct Size { int w, h; Size() {} Size(int x, int y) { w = x; h = y; } int area() const { return w * h; } };
struct Longer : Three { long l; };
struct Large { int a[12]; };
Three three = { 1, 2, 3 };
Large large = { { 5, 6, 7 } };

extern "C" {
    Pair _cdecl pair(int x) { Pair p; p.a = x; p.b = x + 1; return p; }
    Three _cdecl three_of(int x) { three.b = x; return three; }
    Three _pascal pascal_three(int x, int y) { Three t; t.a = x; t.b = y; t.c = x - y; return t; }
    Three _fastcall fast_three(int x, int y) { Three t; t.a = x; t.b = y; t.c = x + y; return t; }
    Byte _cdecl byte(int x) { Byte b; b.a = (char)x; return b; }
    Odd _cdecl odd(int x) { Odd o; o.a[0] = (char)x; o.a[1] = 2; o.a[2] = 3; return o; }
    Size _cdecl size(int x) { static Size s(0, 4); s.w = x; return s; }
    Longer _cdecl longer(int x) { Longer l; l.a = x; l.b = 8; l.c = 9; l.l = 70000L + x; return l; }
    Large _cdecl large_of(int x) { large.a[11] = x; return large; }
    Three _cdecl first_here(int);
    typedef Three (_cdecl *Way)(int);
    int _cdecl by(Three (_cdecl *f)(int), int x) { Three t = f(x); return t.a + t.b * 10; }
}
Three _cdecl first_here(int x) { Three t; t.a = t.b = t.c = x; return t; }     // (C's still)
Three of_cpp(int x) { Three t; t.a = x; t.b = t.c = 1; return t; }
int sum(Three t, Pair p) { return t.a + t.b + t.c + p.a * p.b; }
Three deep(int x) { if (x) return deep(x - 1); return three_of(50); }
struct Has { Three kept; Has(int x) : kept(three_of(x)) {} Three get() const { return pascal_three(kept.b, 1); } };
Three global;

extern "C" void _far _cdecl start(void)
{
    global = three_of(30); put(global.b);
    Pair p = pair(4); put(p.a); put(p.b);
    Three t = three_of(20); put(t.a); put(t.b); put(t.c);
    t = pascal_three(9, 2); put(t.a); put(t.c); t = fast_three(9, 2); put(t.b); put(t.c);
    put(byte(77).a); Odd o = odd(5); put(o.a[0]); put(o.a[2]);
    static Size z; z = size(6); put(z.area()); const Size _far& s = size(7); put(s.w * s.h);
    Longer l = longer(3); put(l.a); put(l.c); put((unsigned)l.l); put((unsigned)(l.l >> 16));
    Large a = large_of(41), b = large_of(42); put(a.a[11]); put(b.a[11]); put(a.a[1]);
    put(sum(three_of(1), pair(2))); put(sum(of_cpp(1), pair(2))); put(first_here(6).c); put(of_cpp(8).a);
    Way w = three_of; put(w(12).b); put(by(three_of, 3)); put(by(w, 4)); put((*w)(13).b);
    put(deep(3).b); static Has h(17); put(h.kept.b); put(h.get().c);
    Three _far* n = &t; *n = three_of(66); put(t.b); put((put(1), pair(3)).b);
}
