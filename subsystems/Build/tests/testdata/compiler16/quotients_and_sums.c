/* switches: /AM /G2s /Ox ; /AM /G2s /Oxs ; /AM /G3s /Oxs */
int a, b, c; unsigned u; unsigned char ch; int ar[20]; long g;
int a1(int x) { return (x + 3) / 7; }
int a2(int x) { return (x << 3) / 7; }
int a3(int x, int y) { return (x + y) / 7; }
int a4(int x) { return (x & 15) / 7; }
int a5(int x) { return -x / 7; }
int a6(int *p) { return *p / 7; }
int a7(int x, int y) { return (x + 3) / y; }
int a8(int x, int y) { return (x - y) / (y + 2); }
int a9(void) { return ch / 7; }
int b1(int i) { return ar[i] / 7; }
unsigned b2(unsigned x) { return (x + 3) / 7; }
unsigned b3(unsigned x) { return (x * 3) / 7; }
unsigned b4(void) { return u / 7; }
int b5(void) { return a / 7; }
int b6(int x) { return (x + 3) % 7; }
int b7(int x, int y) { return x * 3 + y * 5; }
int b8(int x, int y) { return x * 3 - y * 5; }
int b9(int x, int y) { return x * 100 + y * 50; }
int c1(int x, int y) { return x * 100 - y * 50; }
int c2(int x, int y, int z) { return x * 3 + y * 5 + z; }
int c3(int x, int y, int z) { return z + x * 3 + y; }
int c4(int x, int y) { return y - x * 5 + 1; }
int c5(int x, int y) { return y - 3 * x - 2; }
int c6(int x, int y) { return (y + 1) - x * 100; }
int c7(int x, int y) { return x * 3 + (y << 2); }
int c8(int x, int y) { return (y << 2) + x * 3; }
int c9(int x, int y) { return x * 3 + (y & 3); }
int d1(int x, int y) { return (y & 3) + x * 3; }
int d2(int x, int *p) { return *p + x * 3; }
int d3(int x, int *p) { return x * 3 + *p; }
int d4(void) { return ch + a * 3; }
int d5(void) { return a * 3 + ch; }
int d6(int x, int y) { return x * 3 | y; }
int d7(int x, int y) { return x * 3 & y * 5; }
int d8(int x, int y) { return x * 3 == y * 5; }
int d9(int x, int y) { return x * 3 < y; }
int e1(int x, int y) { return y < x * 3; }
int e2(int x, int y) { return x * 3 * y; }
int e3(int x, int y) { return y * (x * 3); }
int e4(int x, int y) { return y / (x * 3); }
int e5(int x, int y) { return y << (x * 3); }
int e6(int x) { return x - x / 7 * 7; }
int e7(int x) { return x / 7 * 5; }
int e8(int x, int y) { return x * y * 5; }
int e9(int x, int y) { return x * y + 5; }
int h1(int x, int y) { return x * -100 + y; }
int h2(int x, int y) { return y - x * 100; }
int h3(int x, int y) { return y - x / y; }
int h4(int x, int y) { return y - x / 7; }
int h5(int x, int y) { return y - x % 7; }
int h6(int x, int y) { return -(x * 7); }
int h7(int x, int y) { return -(x * 100); }
int h8(int x, int y) { return -(x / 7); }
int h9(int x, int y) { return y + 5 - x / 7; }
