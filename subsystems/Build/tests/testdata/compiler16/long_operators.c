/* switches: /AM /G2s /Oxs; /AS /G2s /Oxs; /AM /G3s /Oxs; /AM /G2s /Ox */
/* Integers of 4 bytes with every operator, by constants, variables and in place. */
long g; unsigned long u; int gi;
struct S { int a; long l; unsigned long u; };
void mul_in(long b) { g *= b; }
void div_in(long b) { g /= b; }
void udiv_in(unsigned long b) { u /= b; }
void mod_in(long b) { g %= b; }
void shl_in(int n) { g <<= n; }
void shr_in(int n) { g >>= n; }
void ushr_in(int n) { u >>= n; }
void shl3_in(void) { g <<= 3; }
void ushr3_in(void) { u >>= 3; }
void ushr8_in(void) { u >>= 8; }
void shl1_in(void) { g <<= 1; }
void mul_ptr(struct S *p, long b) { p->l *= b; }
void mul_far(struct S _far *p, long b) { p->l *= b; }
void shl_ptr(struct S *p) { p->l <<= 4; }
void shl_far(struct S _far *p, int n) { p->l <<= n; }
long mul10(long a) { return a * 10; }
long mul8(long a) { return a * 8; }
long mul_int(int a, int b) { return (long)a * b; }
unsigned long mul_uint(unsigned a, unsigned b) { return (unsigned long)a * b; }
long mul_int_k(int a) { return (long)a * 100; }
long mul_long_int(long a, int b) { return a * b; }
int low_of_mul(long a, long b) { return (int)(a * b); }
long shl3(long a) { return a << 3; }
long shl8(long a) { return a << 8; }
long shr3(long a) { return a >> 3; }
unsigned long ushr8(unsigned long a) { return a >> 8; }
unsigned long ushr12(unsigned long a) { return a >> 12; }
int hi(long a) { return (int)(a >> 16); }
unsigned hiu(unsigned long a) { return (unsigned)(a >> 16); }
int sh12(long a) { return (int)(a >> 12); }
long div10(long a) { return a / 10; }
unsigned long div16(unsigned long a) { return a / 16; }
unsigned long mod16(unsigned long a) { return a % 16; }
int mod_int(long a, int b) { return (int)(a % b); }
long diff(long a, long b, long c) { return a * b + c; }
long diff2(long a, long b, long c) { return c - a * b; }
long two(long a, long b, long c, long d) { return a * b + c * d; }
long make(int lo, int hi) { return ((long)hi << 16) | (unsigned)lo; }
unsigned long makeu(unsigned lo, unsigned hi) { return (unsigned long)lo | ((unsigned long)hi << 16); }
long chain(long a, long b, long c) { return a * b / c; }
void set_mul(int a, int b) { g = (long)a * b; }
long mul_add(int a, int b, int c) { return (long)a * b + c; }
int muldiv(int a, int b, int c) { return (int)((long)a * b / c); }
