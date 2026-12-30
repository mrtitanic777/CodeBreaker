/* switches: /AL /G2s /Oxs /vmg; /AM /G2s /Oxs /vmg; /AS /G2s /Od /vmg; /AC /G3s /Ox /vmg /vmv; /AS /G0s /Os /vmg */
// Pointers to members in the one form that fits every class (/vmg).
// (The results are worked out by hand: Visual C++ 1.52c has an internal error for a call through such a pointer,
// and for the other pointers it leaves out all words that are not 0.)
extern "C" unsigned _cdecl results[40];
unsigned _cdecl results[40];
int at = 0;
void put(int n) { results[at++] = n; }

struct S { int a; S() { a = 1; } int s(int x) { return a * 100 + x; } };
struct M2 { int b; M2() { b = 2; } int m(int x) { return b * 1000 + x; } };
struct Mu : S, M2 { int c; Mu() { c = 3; } int u(int x) { return c * 10 + x; } };
struct Vi : virtual S { int d; Vi() { d = 4; } int k(int x) { return d + x; } };
struct Un;
typedef int (S::*FS)(int);
typedef int (Mu::*FU)(int);
typedef int (Vi::*FV)(int);
FS fs = &S::s, f0 = 0;
FU fu = &Mu::u;
FV fv = &Vi::k;
int S::*da = &S::a;
int S::*d0 = 0;
int Mu::*dc = &Mu::c;
int Mu::*db = (int Mu::*)&M2::b;
int Vi::*dd = &Vi::d;

void start_here() {
    const int code = sizeof(void (*)());
    Mu u; Vi v; S s;
    put(sizeof(int S::*)); put(sizeof(int Mu::*)); put(sizeof(int Vi::*)); put(sizeof(int Un::*));
    put(sizeof(FS) - code); put(sizeof(FU) - code); put(sizeof(FV) - code); put(sizeof(void (Un::*)()) - code);
    put((s.*fs)(5)); put((u.*fu)(5)); put((v.*fv)(5));
    FU f = (FU)fs; put((u.*f)(6)); put(f == fu);
    f = (FU)&M2::m; put((u.*f)(6));
    FV g = (FV)fs; put((v.*g)(3));
    f = (FU)f0; put(f0 == 0); put(f == 0); put(fs == &S::s);
    put(s.*da); put(u.*dc); put(u.*db); put(v.*dd);
    int Mu::*d = (int Mu::*)da; put(u.*d); u.*d = 9; put(u.a);
    d = (int Mu::*)d0; put(d == 0); put(da == 0);
    int Vi::*w = (int Vi::*)da; put(v.*w);
}
extern "C" void _far _cdecl start(void) { start_here(); }
