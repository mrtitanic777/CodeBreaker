/* switches: /AS /G2s /Od; /AL /G2s /Oxs; /AM /G2s /Ox /Ob2; /AL /G3s /Ox; /ALw /G2s /Oxs */
// Inline functions whose parameters are objects that keep their own address: each is made in its parameter.
extern "C" unsigned _cdecl results[48];
unsigned _cdecl results[48];
int at = 0, calls = 0, right = 0, wrong = 0;
void put(unsigned n) { results[at++] = n; }

struct P { P* self; int k; P(int n) { self = this; k = n; } P(const P& o) { self = this; k = o.k + 1; } };
struct S {
    S* self; int k;
    S(int n) { self = this; k = n; }
    S(const S& o) { self = this; k = o.k + 1; }
    ~S() { if (self == this) right++; else wrong++; }
    int is_right() const { return self == this; }
    int before(S o) const { return o.is_right() * 1000 + (k < o.k) * 100 + o.k; }
};
P now() { return P(5); }
S made(int n) { return S(n); }
int step() { return ++calls; }
inline int one(P p) { return (p.self == &p) * 1000 + p.k; }
inline int two(P p, P q) { int r = one(p) * 10 + one(q); p.k = 3; return r + p.k * 2; }
inline int nested(int a, P p, int b) { if (a > b) return one(p); p.k += b; return two(p, now()) + a; }
inline int loop(P p, int n) { int s = 0; while (n-- > 0) { s += one(p); p.k++; } return s; }
inline P back(P p) { p.k *= 2; return p; }

extern "C" void _far _cdecl start(void) {
    int i;
    P v(7);
    put(one(v)); put(one(now())); put(one(P(9)));
    put(two(v, P(1))); put(two(now(), v));
    put(nested(1, v, 2)); put(nested(4, P(3), 2));
    put(loop(v, 3)); put(loop(now(), 2));
    put(one(back(v))); put(back(back(P(2))).k);
    {
        S s(30);
        put(s.before(made(31))); put(s.before(s)); put(s.before(s) || s.before(S(3)));
        for (i = 0; i < 2; i++) put(i ? s.before(made(i)) : s.before(s));
    }
    put(right); put(wrong);
    put(nested(step(), P(1), step()) > 0); put(calls);
}
