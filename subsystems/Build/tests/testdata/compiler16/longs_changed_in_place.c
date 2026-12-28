/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern long g; extern int i; extern unsigned long u; extern long _far *q; extern int e1(int);
long _near a1(long a) { return a % -3; }
long _near a2(long a) { return a / -3; }
int _near a3(int a) { return a % -3; }
int _near a4(int a) { i %= -3; return 0; }
int _near a5(int a) { g %= -3; return 0; }
int _near a6(int a) { return a % -8; }
long _near a7(long a) { return a % -8; }
unsigned long _near a8(void) { return u % (unsigned long)-3; }
void _near b1(long a) { g = g * a; }
void _near b2(long a) { g = a * g; }
void _near b3(long a) { g = g / a; }
void _near b4(long a) { *q = *q / a; }
void _near b5(long a) { g = g % a; }
void _near b6(int a) { g = g << a; }
void _near b7(int a) { g = g * a; }
void _near b8(int a) { g = g * 10; }
void _near b9(long *p) { *p = *p * 10; }
void _near c1(long *p, int k) { p[k] = p[k] * 10; }
void _near c2(long a) { g = a / g; }
void _near c3(long a) { g = g * a * 3; }
