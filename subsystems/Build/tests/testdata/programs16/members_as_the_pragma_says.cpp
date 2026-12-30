/* switches: /AL /G2s /Oxs; /AM /G2s /Oxs; /AS /G0s /Os; /AL /G2s /Od; /AC /G3s /Ox */
// #pragma pointers_to_members: classes whose pointers have more words than they need.
// (The results are worked out by hand: what Visual C++ 1.52c makes of this loses its way at a call through such a pointer.)
extern "C" unsigned _cdecl results[24];
unsigned _cdecl results[24];
int at = 0;
void put(int n) { results[at++] = n; }

struct S { int a; S() { a = 1; } int s(int x) { return a * 100 + x; } };
struct M2 { int b; M2() { b = 2; } int m(int x) { return b * 1000 + x; } };
struct Mu : S, M2 { int c; Mu() { c = 3; } int u(int x) { return c * 10 + x; } };
typedef int (S::*FS)(int);
typedef int (Mu::*FU)(int);
FS fs = &S::s;
FU fu = &Mu::u;

#pragma pointers_to_members(full_generality, multiple_inheritance)
struct One { int z; One() { z = 5; } int f(int x) { return z + x; } };
struct Later;
int through(Later* p, int (Later::*f)(int), int Later::*d);
struct Later : One, M2 { int e; Later() { e = 6; } int g(int x) { return e * x + b; } };
int through(Later* p, int (Later::*f)(int), int Later::*d) { return (p->*f)(7) + p->*d; }

void start_here() {
    const int code = sizeof(void (*)());
    S s; Mu u; One o; Later l;
    put(sizeof(FS) - code); put(sizeof(FU) - code); put(sizeof(int (One::*)(int)) - code); put(sizeof(int (Later::*)(int)) - code);
    put((s.*fs)(5)); put((u.*fu)(5));
    FU f = (FU)fs; put((u.*f)(6));
    f = (FU)&M2::m; put((u.*f)(6));
    put(through(&l, &Later::g, &Later::e));
    put(through(&l, (int (Later::*)(int))&M2::m, (int Later::*)&M2::b));
    put(through(&l, (int (Later::*)(int))&One::f, (int Later::*)&One::z));
    int (One::*g)(int) = &One::f; put((o.*g)(1));
}
extern "C" void _far _cdecl start(void) { start_here(); }
