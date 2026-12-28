/* switches: /AM /G2s /Oxs */
extern unsigned long m0; extern unsigned u0; extern int g; extern long l0; extern char c; extern int h(int);
int t1(int v) { int n = 4096; if (((long)c << (n & 31)) > m0) return 5; return 7; }
int t2(int v) { int n = 4096; if (((long)g << (n & 31)) > (v & m0)) return 5; return 7; }
int t3(int v) { int n = 0; if ((g + n) > u0) return 5; return 7; }
int t4(int v) { int n = 0; if ((unsigned)(v << n) > 5) return 5; return 7; }
unsigned long t5(int v) { int n = 0; return (unsigned long)((long)g << n) >> 3; }
unsigned long t6(int v) { int n = 0; return (unsigned long)((long)g << n) / m0; }
unsigned t7(int v) { int n = 0; return (unsigned)(v + n) >> 3; }
unsigned t8(int v) { int n = 0; return (unsigned)(v + n) / 7; }
long t9(int v) { int n = 0; return (unsigned)(v + n); }
int t10(int v, int w) { int n = 1; if ((unsigned)(n ? v : w) > 5) return 5; return 7; }
int t11(int v) { int n = -1; if ((unsigned)(v & n) > 5) return 5; return 7; }
int t12(int v) { int n = 1; if ((unsigned)(v * n) / 3 > 5) return 5; return 7; }
int t13(unsigned v) { int n = 0; if ((int)(v + n) > 5) return 5; return 7; }
unsigned t14(int v) { int n = 0; return (unsigned)(v ^ n) >> 2; }
int t15(char v) { int n = 0; if ((unsigned char)(v + n) > 5) return 5; return 7; }
void s1(unsigned char v) { switch (v) { case -3: h(1); break; case 2: h(2); break; default: h(3); } }
