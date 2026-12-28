/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs; /AM /G3s /Oxs */
/* Calls and functions of every convention, locals and the frame. */
int one(int a);
int two(int a, int b);
int _near near_one(int a);
int _pascal pascal_two(int a, int b);
int _far _pascal far_pascal(int a, char _far *s);
int _near _pascal near_pascal(int a);
long returns_long(int a);
void takes_long(long a);
void _far _pascal takes_pointer(void _far *p);
void takes_near_pointer(void *p);
void none(void);
int various(int a, ...);
extern int (*handler)(int);
extern int (_far _pascal *far_handler)(int, long);
extern int number;
void call_none(void) { none(); }
int call_one(int a) { return one(a); }
int call_twice(int a) { return one(one(a)); }
int call_two(int a, int b) { return two(b, a); }
int call_near(int a) { return near_one(a + 1); }
int call_pascal(int a, int b) { return pascal_two(a, b); }
int call_far_pascal(int a, char _far *s) { return far_pascal(a, s); }
int call_near_pascal(int a) { return near_pascal(a) + 1; }
long call_returns_long(int a) { return returns_long(a) + 1; }
void call_takes_long(int a) { takes_long(a); }
void call_long_constant(void) { takes_long(0L); }
void call_constants(void) { two(5, 1000); }
void call_text(void) { far_pascal(1, "text"); }
void call_local(void) { int a; takes_near_pointer(&a); number = a; }
void call_far_local(void) { int a; takes_pointer(&a); number = a; }
int call_buffer(void) { char b[80]; takes_near_pointer(b); return b[0]; }
int call_various(int a) { return various(3, a, 7); }
int call_handler(int a) { return handler(a); }
int call_far_handler(int a) { return far_handler(a, 5L); }
void call_sequence(int a) { one(a); two(a, 1); one(a + 1); none(); }
int call_and_keep(int a, int b) { int c = one(a); return c + b; }
int call_in_loop(int n) { int i, s = 0; for (i = 0; i < n; i++) s += one(i); return s; }
int call_condition(int a) { if (one(a)) return two(a, 2); return 0; }
int call_all(int a, int b) { return one(a) && one(b); }
int _pascal is_pascal(int a, int b) { return a - b; }
int _near is_near(int a) { return a + 5; }
int _near _pascal is_near_pascal(int a, int b) { return a - b; }
long _far _pascal is_window(unsigned window, unsigned message, unsigned w, long l) {
    if (message == 2) { one(window); return 1; }
    return returns_long(w) + l;
}
int recursive(int n) { if (n <= 1) return 1; return n * recursive(n - 1); }
static int is_static(int a) { return a * 3; }
int call_static(int a) { return is_static(a) + is_static(a + 1); }
int locals(int a) { int b = a + 1, c = a * 2, d = one(b); return b + c + d; }
int far_locals(int _far *p, int _far *q) { *p = *q; return *p + *q; }
int _far _pascal _export exported(int a) { return one(a); }
int _far _pascal _loadds loads_ds(int a) { number = a; return one(a); }
