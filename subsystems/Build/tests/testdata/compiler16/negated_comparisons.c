/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern long g; extern unsigned u, w; extern int i;
int _near a1(void) { int v = (int)(-g); return v > 15; }
int _near a2(void) { return (int)-u > 15; }
int _near a3(void) { return (int)-u < (int)-w; }
int _near a4(unsigned a) { if ((int)-a > 15) return 3; return 4; }
int _near a5(void) { return -u > 15; }
int _near a6(int a) { if (-a > 15) return 3; return 4; }
int _near a7(int a) { return (int)(-g) == 15; }
int _near a8(int a) { return a % -3; }
int _near a9(int a) { return a % -32768; }
int _near b1(int a) { return a % -1; }
int _near b2(void) { i %= -7; return i; }
long _near b3(long a) { return a % (-2147483647L - 1); }
