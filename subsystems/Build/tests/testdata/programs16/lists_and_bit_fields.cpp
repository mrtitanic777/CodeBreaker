/* switches: /AM /G2s /Oxs; /AL /G2s /Oxs; /AC /G3s /Ox; /AL /G2s /Od */
// What a list leaves out is constructed; lists in lists; bit fields as places.
extern "C" unsigned results[24];
unsigned results[24];

int made;
struct A { int n; A() { n = 7; made++; } A(int i) { n = i; } int get() { return n; } };
struct Bits { unsigned a : 3; int b : 5; int c; };
int calls;
Bits& at(Bits* s) { calls++; return *s; }

extern "C" void _far start(void) {
    A a[5] = {1, 2};
    A table[2][3] = {{7}, {8, A(5)}};
    results[0] = table[0][0].n + table[1][0].n * 16;
    results[1] = table[0][2].n;
    results[2] = table[1][1].n;
    results[3] = table[1][2].n;
    results[4] = a[1].n;
    results[5] = a[4].n;
    results[6] = made;

    int five = a[4].n - 2;
    int& r = five;
    int m[2][2] = {{r, 2}, {A(3).get(), 4}};
    results[7] = m[0][0];
    results[8] = m[0][1];
    results[9] = m[1][0];
    results[10] = m[1][1];

    Bits s;
    s.a = 1;
    s.b = -3;
    s.c = 0;
    s.a += 3;
    ++s.b;
    ++s.b;
    results[11] = s.a;
    results[12] = s.b;
    at(&s).a += 2;
    results[13] = s.a;
    results[14] = five ? s.b : s.a;
    results[15] = (at(&s), s.b);
    results[16] = calls;
}
extern "C" int _cdecl main() { return 0; }
