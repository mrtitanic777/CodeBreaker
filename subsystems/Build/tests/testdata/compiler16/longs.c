/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs; /AM /G3s /Oxs */
/* 32-bit integers in 16-bit code. */
extern long total;
extern unsigned long ticks;
long long_add(long a, long b) { return a + b; }
long long_subtract(long a, long b) { return a - b; }
long long_negate(long a) { return -a; }
long long_multiply(long a, long b) { return a * b; }
long long_divide(long a, long b) { return a / b; }
long long_remainder(long a, long b) { return a % b; }
unsigned long long_divide_unsigned(unsigned long a, unsigned long b) { return a / b; }
long long_and(long a, long b) { return a & b; }
long long_or_constant(long a) { return a | 0x10000L; }
long long_add_constant(long a) { return a + 1; }
long widen(int a) { return a; }
long widen_unsigned(unsigned a) { return a; }
int narrow(long a) { return (int)a; }
int high_word(long a) { return (int)(a >> 16); }
unsigned low_word(unsigned long a) { return (unsigned)(a & 0xffff); }
long make_long(int low, int high) { return ((long)high << 16) | (unsigned)low; }
long product(int a, int b) { return (long)a * b; }
unsigned long product_unsigned(unsigned a, unsigned b) { return (unsigned long)a * b; }
int scale(int a, int b, int c) { return (int)((long)a * b / c); }
long long_shift_left(long a, int n) { return a << n; }
long long_shift_right(long a, int n) { return a >> n; }
long long_shift_left_1(long a) { return a << 1; }
unsigned long long_shift_right_4(unsigned long a) { return a >> 4; }
int long_is_equal(long a, long b) { return a == b; }
int long_is_less(long a, long b) { return a < b; }
int long_is_less_unsigned(unsigned long a, unsigned long b) { return a < b; }
int long_is_zero(long a) { return a == 0; }
int if_long_equal(long a, long b) { if (a == b) return 5; return 7; }
int if_long_greater(long a, long b) { if (a > b) return 5; return 7; }
int if_long_positive(long a) { if (a > 0) return 5; return 7; }
long get_total(void) { return total; }
void set_total(long a) { total = a; }
void add_to_total(long a) { total += a; }
void count_total(void) { total++; }
void clear_total(void) { total = 0; }
void add_int_to_total(int a) { total += a; }
long sum_longs(long *p, int n) { long s = 0; while (n--) s += *p++; return s; }
long sum_far_longs(long _far *p, int n) { long s = 0; int i; for (i = 0; i < n; i++) s += p[i]; return s; }
