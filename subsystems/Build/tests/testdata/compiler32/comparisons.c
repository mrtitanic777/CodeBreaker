/* switches: /O1 /Gz; /O2 /Gz */
int g; extern void __cdecl hit(void);
int is_zero(int a) { return a == 0; }
int is_not_zero(int a) { return a != 0; }
int is_equal(int a, int b) { return a == b; }
int is_less(int a, int b) { return a < b; }
int is_below(unsigned a, unsigned b) { return a < b; }
int is_negative(int a) { return a < 0; }
int is_five(int a) { return a == 5; }
int not_of(int a) { return !a; }
int smaller(int a, int b) { return a < b ? a : b; }
int larger(int a, int b) { if (a > b) return a; return b; }
int absolute(int a) { return a < 0 ? -a : a; }
int choose_numbers(int a) { return a ? 5 : 9; }
int choose_near(int a) { return a ? 1 : 2; }
int choose_other(int a, int b) { return a ? b : 0; }
int both(int a, int b) { return a && b; }
int either(int a, int b) { return a || b; }
int between(int a) { return a >= 10 && a <= 20; }
int is_digit(char c) { return c >= '0' && c <= '9'; }
void hit_if(int a) { if (a) hit(); }
void hit_unless(int a) { if (!a) hit(); }
void hit_if_both(int a, int b) { if (a > 3 && b < 7) hit(); }
int sign_of(int a) { if (a < 0) return -1; if (a > 0) return 1; return 0; }
int limit(int a) { if (a > 100) a = 100; return a; }
int three_ways(int a, int b) { if (a == b) return 0; if (a < b) return -1; return 1; }
void set_by_test(int a) { if (a == 3) g = 1; else g = 2; }
int test_bits(int a) { if (a & 0x10) return 7; return 8; }
int test_high_bit(int a) { if (a & 0x8000) return 7; return 8; }
