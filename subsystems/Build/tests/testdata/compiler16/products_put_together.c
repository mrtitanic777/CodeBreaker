/* switches: /AM /G2s /Oxs ; /AM /G2s /Ox ; /AM /G3s /Oxs */
int a, b, c; unsigned u; unsigned char ch; int ar[40]; long g; struct six { int a, b, c; }; struct six s6[20]; extern struct six _far f6[20];
int a1(int x) { return (x << 2) + 4; }
int a2(int x) { return (x + 1) << 2; }
unsigned a3(unsigned x) { return x * 6 + 6; }
unsigned a4(unsigned x) { return (x + 1) * 6; }
unsigned a5(unsigned x, unsigned y) { return y + (x + 1) * 6; }
int a6(int x, int y) { return y + (x + 1) * 6; }
char *a7(char *p, int x) { return p + (x + 1) * 6; }
int *a8(int *p, int x) { return p + x + 1; }
struct six *a9(struct six *p, int x) { return p + x + 1; }
struct six _far *b1(struct six _far *p, int x) { return p + x + 1; }
struct six *b2(int x) { return &s6[x + 1]; }
struct six _far *b3(int x) { return &f6[x + 1]; }
int b4(int x, int y) { return x * 4 + y * 4; }
int b5(int x, int y) { return x * 4 + y * 2; }
int b6(int x, int y) { return x * 6 + y * 4; }
int b7(int x, int y) { return x * 3 + y * 6; }
int b8(int x, int y) { return (x << 2) + (y << 2); }
int b9(int x) { return x * 4 + x; }
int c1(int x) { return (x << 2) + x; }
int c2(int x) { return x + x + x; }
int c3(int x) { return x * 2 + x * 8; }
long c4(long x) { return x * 6 + 6; }
long c5(long x) { return x * 5 + x; }
long c6(long x, long y) { return x * 6 + y * 6; }
int c7(int x) { return x * 6 + 7; }
int c8(int x, int y) { return x * 6 + y + 6; }
int c9(int x) { return x * -16; }
int d1(int x) { return x * -17; }
int d2(int x) { return -(x * 16); }
int d3(int x, int y) { return y - x * 16; }
long d4(long x) { return x * -16; }
long d5(long x) { return x * -17; }
long d6(long x) { return x * -256; }
int d7(int x, int y) { return x * y * 3 + 3; }
int d8(int x) { return 8 - x * 4; }
int d9(int x) { return 9 - x * 4; }
int e1(int x) { return x * 12 / 4; }
int e2(int x) { return x * 12 / 5; }
int e3(int x) { return (x * 12 + 24) / 12; }
int e4(int x) { return x / 3 / 5; }
int e5(int x) { return (x << 3) / 4; }
int e6(int x) { return x * 8 % 4; }
void e7(int i) { ar[i * 2 + 1] = 5; }
void e8(int i) { ar[(i + 1) * 2] = 5; }
void e9(int i, int j) { ar[i * 4 + j * 4 + 4] = 5; }
void h1(int i, int j) { ar[(i + j) * 3] = 5; }
void h2(int i, int j) { ar[i * 3 + j * 3] = 5; }
void h3(int i) { ar[i + i * 2] = 5; }
void h4(int *p, int i) { p[i * 6 + 6] = 5; }
void h5(int *p, int i) { p[-i * 3] = 5; }
void h6(int *p, int i) { p[6 - i * 3] = 5; }
int h7(void) { return a * 6 + 6 == b; }
int h8(int x) { return x * 6 + 6 > 12; }
void h9(int x) { a = x * 6 + 6; b = x * 6; }
