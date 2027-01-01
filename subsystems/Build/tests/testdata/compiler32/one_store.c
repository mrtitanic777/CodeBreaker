/* switches: /O1 /Gz; /O2 /Gz */
/* a value that one store alone puts in a variable is known at every use this store reaches, over calls, branches and loops */
int f(int), g(void), three(int, int, int);
void other(void);
int number;
extern char text[];
int after_a_call(int a) { int x; x = 0; if (f(a)) return 5; f(3); if (!x) return 1; other(); return 2; }
int set_again_behind(int a) { int r; int x; r = f(a); x = 0; if (r == 0) return 5; f(r); if (!x) { x = f(2); return x + g(); } other(); return f(r); }
int set_before_too(int a) { int x; x = f(a); g(); if (x) g(); x = 0; if (a == 3) return 5; if (!x) return 1; other(); return 2; }
int set_where_it_returns(int a) { int x; x = 0; if (f(a)) { x = 1; return x + g(); } if (!x) return 1; other(); return 2; }
int set_in_the_loop(int a) { int x; x = 0; while (a) { if (!x) a = f(a); else other(); x = g(); } return 2; }
int other_relation(int a) { int x; x = 7; if (f(a)) return 5; if (x > 3) return 1; other(); return 2; }
int as_argument(int a) { int x; x = 7; if (f(a)) return 5; return f(x); }
int through_a_copy(int a) { int x, y; x = 0; if (f(a)) return 5; y = x; if (g()) return 6; if (!y) return 1; other(); return 2; }
int in_a_switch(int a) { int x; x = 2; if (f(a)) return 5; switch (x) { case 1: other(); break; case 2: return 1; } return 2; }
int two_of_the_same(int a) { int x; if (f(a)) x = 0; else x = 0; if (!x) return 1; other(); return 2; }
int decided_again(int a) { int x, y; x = 0; y = 7; if (f(a)) return 5; if (x) y = 3; g(); if (y == 3) other(); return 2; }
int worked_out(int a) { int x, y; x = 3; if (f(a)) return 5; y = x + 4; if (g()) return 6; if (y == 7) return 1; other(); return 2; }
int parameter(int a) { a = 0; if (g()) return 5; if (!a) return 1; other(); return 2; }
int narrow(int a) { char c; unsigned char d; c = (char)200; d = 200; if (f(a)) return 5; if (c == 200) other(); if (d == 200) return 1; return 2; }
int behind_a_loop(int a) { int x; x = 0; while (f(a)) g(); if (x) other(); return 2; }
int inside_a_loop(int a) { int x; x = 4; do { f(x); } while (g()); return a; }
int many_uses(int a) { int x; x = 0; if (f(a)) return 5; three(x, x, x); three(1, x, x); number = x; return x; }
int one_more(int a) { int x; x = 0; if (f(a)) return 5; x++; if (g()) return 6; if (x == 1) return 1; other(); return 2; }
int an_address(int a) { char *p; p = text; if (f(a)) return 5; return p[a]; }
int another_variable(int a, int b) { int y; y = b; if (f(a)) return 5; g(); return f(y); }
int one_of_two_tests(int a) { int x; x = 0; if (f(a) && x) other(); if (f(2) || x) return 1; return 2; }
int leaves_the_loop(int a) { int x; x = 0; for (;;) { if (f(a)) break; if (x) other(); g(); } return 2; }
int as_index(int a, int *p) { int i; i = 2; if (f(a)) return 5; p[i] = i; return p[i + 1]; }
int as_operand(int a, int b) { int x; x = 1000; if (f(a)) return 5; return b * x; }
int in_the_test(int a) { int x; if ((x = 0) || f(a)) return 5; if (g()) return 6; if (x) other(); return 2; }
int each_its_own(int a) { int x; if (f(a)) { x = 1; g(); if (x) return 3; other(); } else { x = 2; if (g()) f(x); } return 2; }
int four_arguments(int a) { int x; x = 0; if (f(a)) return 5; f(x); f(x); f(x); f(x); return 2; }
int copy_then_changed(int a, int b) { int y; y = b; if (f(a)) b = g(); return f(y) + b; }
int copy_in_a_loop(int a) { int y; do { y = a; if (f(a)) a--; g(); } while (f(y)); return a; }
unsigned without_sign(int a) { unsigned x; x = 0xFFFFFFF0; if (f(a)) return 5; if (x > 3) return x >> 4; other(); return 2; }
int chosen(int a) { int x; x = 1; if (f(a)) return 5; return x ? f(1) : f(2); }
