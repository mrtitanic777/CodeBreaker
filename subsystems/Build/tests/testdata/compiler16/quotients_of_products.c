/* switches: /AM /G2s /Ox ; /AMw /G2s /Oxs ; /AM /G3s /Ox */
int g; int h(void);
int q1(int x) { return ((int)((int)x * (int)4096) / 4); }
int q2(int x) { return x * 4096 / 4; }
int q3(int x) { return x * 6 / 3; }
int q4(int x) { return (int)((int)x * 6) / 3; }
int q5(int x) { return x * 12 / 4; }
int q6(int x) { return x * 8 / 4; }
int q7(int x) { return x * 4 / 4; }
int q8(int x) { return x * 24 / 8; }
int q9(int x) { return x * 4096 / 1024; }
int r1(int x) { return x * 100 / 10; }
int r2(int x) { return x * 4096 / 16; }
int r3(int x) { return x * 64 / 2; }
int r4(int x) { int n = x; return (int)(n * 4096) / 4; }
int r5(int x) { int v3 = x; int n9 = v3; g = h(); return ((int)((int)n9 * (int)4096) / 4); }
int _fastcall r6(int x) { int v3 = x; int n9 = v3; g = h(); return ((int)((int)n9 * (int)4096) / 4); }
int _fastcall r7(int x) { return x * 4096 / 4; }
int r8(void) { int x = 1000; return x * 4096 / 4; }
int r9(void) { return g * 4096 / 4; }
int s1(int x) { return (x << 12) / 4; }
int s2(int x) { return (x << 3) / 4; }
int a1(int x) { return x * 6 / 2; }
int a2(int x) { return x * 2 / 2; }
int a3(int x) { return x * 10 / 10; }
int a4(int x) { return x * -8 / 4; }
int a5(int x) { return x * -6 / 3; }
int a6(int x) { return x * 8 / -4; }
int a7(int x) { return x * 12 / -4; }
int a8(int x) { return x * 48 / 4 / 2; }
int a9(int x) { return x * 32767 / 7; }
int b1(int x) { return -x / 4; }
int b2(int x) { return -x / 7; }
int b3(int x) { return (x * 3) * 4 / 6; }
int b4(int x) { return (x * 2) * 4 / 4; }
int b5(int x) { return (x << 2) * 3 / 6; }
int b6(int x, int y) { return x * y * 6 / 3; }
int b7(int x, int y) { return x * y * 8 / 4; }
int b8(int x) { return (x + x) / 2; }
int b9(int x) { return x * (int)0x8000 / 4; }
int c1(int x) { return x * 24 / 8 * 2; }
int c2(int x) { return 8 * x / 4; }
int c3(int x) { return (x * 8 + 16) / 4; }
int c4(int x) { return (x * 6 + 12) / 3; }
