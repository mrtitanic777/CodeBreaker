/* switches: /O1 /Gz; /O2 /Gz */
extern int __stdcall one_std(int); extern int __stdcall two_std(int, int); extern int __cdecl two_c(int, int); extern int __cdecl none_c(void);
extern int __fastcall two_fast(int, int); extern int __fastcall three_fast(int, int, int); extern int __cdecl many(const char *, ...);
extern int (__stdcall *by_pointer)(int); extern int __stdcall import_like(int, int, int, int);
int g;
int pass_on(int a) { return one_std(a); }
int pass_swapped(int a, int b) { return two_std(b, a); }
int call_c(int a, int b) { return two_c(a, b); }
int call_fast(int a, int b) { return two_fast(a, b); }
int call_fast_swapped(int a, int b) { return two_fast(b, a); }
int call_fast_three(int a, int b, int c) { return three_fast(a, b, c); }
int call_numbers(void) { return two_std(1, 0); }
int call_large_number(void) { return one_std(1000); }
int call_sum(int a, int b) { return one_std(a + b); }
int call_nested(int a) { return one_std(one_std(a)); }
int call_twice(int a, int b) { return one_std(a) + one_std(b); }
int call_twice_c(int a, int b) { return two_c(a, 1) - two_c(b, 2); }
int call_pointer(int a) { return by_pointer(a); }
int call_given(int (__stdcall *f)(int), int a) { return f(a); }
int call_and_test(int a) { if (one_std(a) == 0) return 0; return two_std(a, 5); }
int call_many(int a) { return many("%d", a); }
int call_four(int a, int b) { return import_like(a, b, 0, 0); }
int call_global(void) { return one_std(g); }
void call_and_store(int a) { g = one_std(a); }
int __cdecl own_c(int a, int b) { return a - b; }
int __fastcall own_fast(int a, int b) { return a - b; }
int __fastcall own_fast_three(int a, int b, int c) { return a * b + c; }
int kept_over_call(int a, int b) { int r = one_std(a); one_std(b); return r; }
int kept_three(int a, int b, int c) { one_std(a); one_std(b); one_std(c); return a + b + c; }
int call_address(void) { int x; one_std((int)&x); return x; }
int two_addresses(int a) { int x = a, y; two_std((int)&x, (int)&y); return x + y; }
