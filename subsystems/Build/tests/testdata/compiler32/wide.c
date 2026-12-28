/* switches: /O1 /Gz; /O2 /Gz */
typedef __int64 wide; typedef unsigned __int64 uwide; wide g; uwide v; extern int __stdcall take_wide(wide);
wide wide_add(wide a, wide b) { return a + b; }
wide wide_sub(wide a, wide b) { return a - b; }
wide wide_and(wide a, wide b) { return a & b; }
wide wide_negate(wide a) { return -a; }
wide wide_of(int a) { return a; }
uwide wide_of_unsigned(unsigned a) { return a; }
int wide_low(wide a) { return (int)a; }
int wide_high(wide a) { return (int)(a >> 32); }
wide wide_shift(wide a) { return a << 3; }
wide wide_shift_by(wide a, int n) { return a >> n; }
wide wide_product(wide a, wide b) { return a * b; }
wide wide_of_ints(int a, int b) { return (wide)a * b; }
wide wide_quotient(wide a, wide b) { return a / b; }
int wide_equal(wide a, wide b) { return a == b; }
int wide_less(wide a, wide b) { return a < b; }
int wide_is_zero(wide a) { return a == 0; }
wide wide_global(void) { return g; }
void wide_global_set(wide a) { g = a; }
void wide_global_next(void) { g++; }
int wide_pass(wide a) { return take_wide(a); }
uwide wide_make(unsigned low, unsigned high) { return (uwide)high << 32 | low; }
