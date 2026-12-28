/* switches: /O1 /Gz; /O2 /Gz */
int g, h; unsigned u; short s; unsigned short w; char c; unsigned char b;
int add_two(int a, int b) { return a + b; }
int add_three(int a, int b, int c) { return a + b + c; }
int sub_two(int a, int b) { return a - b; }
int add_number(int a) { return a + 100; }
int add_large(int a) { return a + 1000; }
int sub_one(int a) { return a - 1; }
int mul_two(int a, int b) { return a * b; }
int times_two(int a) { return a * 2; }
int times_three(int a) { return a * 3; }
int times_five(int a) { return a * 5; }
int times_seven(int a) { return a * 7; }
int times_ten(int a) { return a * 10; }
int times_sixteen(int a) { return a * 16; }
int times_hundred(int a) { return a * 100; }
int div_two(int a, int b) { return a / b; }
int mod_two(int a, int b) { return a % b; }
unsigned div_unsigned(unsigned a, unsigned b) { return a / b; }
unsigned mod_unsigned(unsigned a, unsigned b) { return a % b; }
int div_four(int a) { return a / 4; }
int half(int a) { return a / 2; }
int div_ten(int a) { return a / 10; }
unsigned div_eight(unsigned a) { return a / 8; }
int mod_eight(int a) { return a % 8; }
unsigned mod_sixteen(unsigned a) { return a % 16; }
int negate(int a) { return -a; }
int complement(int a) { return ~a; }
int and_or(int a, int b, int c) { return (a & b) | c; }
int exclusive(int a, int b) { return a ^ b; }
int shift_left(int a, int n) { return a << n; }
int shift_right(int a, int n) { return a >> n; }
unsigned shift_unsigned(unsigned a) { return a >> 5; }
int sum_of_products(int a, int b, int c, int d) { return a * b + c * d; }
int minus_sum(int a, int b, int c) { return a - (b + c); }
int globals_added(void) { return g + h; }
void global_set(int a) { g = a; }
void global_zero(void) { g = 0; }
void global_one(void) { g = 1; }
void globals_zero(void) { g = 0; h = 0; }
void global_plus(int a) { g += a; }
void global_next(void) { g++; }
void global_and(void) { g &= 7; }
void global_copy(void) { g = h; }
