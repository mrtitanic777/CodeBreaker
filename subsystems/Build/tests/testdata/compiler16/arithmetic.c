/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs; /AM /G3s /Oxs */
/* Integers: every operator on words, bytes and constants. */
int add(int a, int b) { return a + b; }
int add_one(int a) { return a + 1; }
int add_two(int a) { return a + 2; }
int add_constant(int a) { return a + 100; }
int subtract(int a, int b) { return a - b; }
int subtract_from(int a) { return 10 - a; }
int negate(int a) { return -a; }
int invert(int a) { return ~a; }
int multiply(int a, int b) { return a * b; }
int times_2(int a) { return a * 2; }
int times_3(int a) { return a * 3; }
int times_5(int a) { return a * 5; }
int times_6(int a) { return a * 6; }
int times_7(int a) { return a * 7; }
int times_9(int a) { return a * 9; }
int times_10(int a) { return a * 10; }
int times_16(int a) { return a * 16; }
int times_100(int a) { return a * 100; }
int divide(int a, int b) { return a / b; }
int remainder(int a, int b) { return a % b; }
unsigned divide_unsigned(unsigned a, unsigned b) { return a / b; }
unsigned remainder_unsigned(unsigned a, unsigned b) { return a % b; }
int half(int a) { return a / 2; }
int eighth(int a) { return a / 8; }
int tenth(int a) { return a / 10; }
unsigned eighth_unsigned(unsigned a) { return a / 8; }
unsigned tenth_unsigned(unsigned a) { return a / 10; }
unsigned low_bits(unsigned a) { return a % 16; }
int shift_left(int a, int n) { return a << n; }
int shift_right(int a, int n) { return a >> n; }
unsigned shift_right_unsigned(unsigned a, unsigned n) { return a >> n; }
int shift_left_4(int a) { return a << 4; }
int shift_right_1(int a) { return a >> 1; }
unsigned high_byte(unsigned a) { return a >> 8; }
unsigned swap_bytes(unsigned a) { return (a << 8) | (a >> 8); }
int mask_low(int a) { return a & 0xff; }
int mask_high(int a) { return a & 0xff00; }
int set_bit(int a) { return a | 0x4000; }
int flip(int a, int b) { return a ^ b; }
int both(int a, int b, int c) { return (a & b) | c; }
int polynomial(int x) { return x * x + 3 * x + 7; }
int average(int a, int b, int c, int d) { return (a + b + c + d) / 4; }
int clip(int a, int low, int high) { if (a < low) return low; if (a > high) return high; return a; }
int absolute(int a) { return a < 0 ? -a : a; }
int largest(int a, int b) { return a > b ? a : b; }
unsigned round_up(unsigned a) { return (a + 3) & ~3; }
int char_to_int(char c) { return c; }
int byte_to_int(unsigned char c) { return c; }
char int_to_char(int a) { return (char)a; }
int upper(int c) { if (c >= 'a' && c <= 'z') c -= 'a' - 'A'; return c; }
int digit(int c) { return c >= '0' && c <= '9'; }
int zero(void) { return 0; }
int minus_one(void) { return -1; }
int constant(void) { return 1234; }
void nothing(void) { }
