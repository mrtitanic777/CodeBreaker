/* switches: /AM /G2s /Oxs; /AL /G2s /Oxs; /AC /G3s /Ox; /AL /G2s /Od */
// Bodies without { } are blocks; destructors called by hand; ++ behind an operand with only the prefix form.
extern "C" unsigned results[16];
unsigned results[16];

int k = 1;
int alive, gone;
struct T { int n; T(int i) { n = i; alive++; } ~T() { alive--; gone = gone * 10 + n; } };

struct V { ~V() { results[10]++; } };
struct W { ~W() { results[11]++; } };
struct C : V, virtual W { ~C() { results[12]++; } };

struct I { int n; I() { n = 0; } I& operator++() { n++; return *this; } I& operator--() { n -= 10; return *this; } };

int left_by_goto() {
    if (k) for (T t(2);;) if (t.n) goto out;
out:
    return alive;
}
int counted() {
    int sum = 0;
    if (k) while (sum < 3) { static int in_loop; in_loop++; sum += in_loop; }
    for (; sum < 20;) if (k) { static int in_branch; in_branch++; sum += in_branch; }
    return sum;
}

inline void* operator new(unsigned, void* where) { return where; }

extern "C" void _far start(void) {
    results[0] = left_by_goto();
    results[1] = gone;
    gone = 0;
    if (k) T one(1);
    if (!k) T no(5); else T two(2);
    for (int i = 0; i < 2; i++) T more(i + 3);
    if (k) for (int j = 0; j < 2; j++) T inside(j + 5);
    int j = 9; // (the other one is not known here)
    results[2] = gone;
    results[3] = alive;
    results[4] = j;
    results[5] = counted();

    char room[sizeof(C)];
    C* p = new (room) C;
    p->~C();
    results[6] = results[10] * 100 + results[11] * 10 + results[12];
    p = new (room) C;
    p->C::~C();
    results[7] = results[10] * 100 + results[11] * 10 + results[12];

    I i1;
    i1++;
    i1++;
    i1--;
    results[8] = i1.n;
}
extern "C" int _cdecl main() { return 0; }
