/* switches: /AS /G2s /Ox; /AS /G2s /Os; /AS /G2s /Oxs; /AS /G0s /Ox; /AM /G2sw /Ox; /AS /G2s /Os /Oh; /AS /G2s /Od */
/* What _alloca gave is there until the function returns. (Visual C++ 1.52c frees it at the first call when the function has no variables in the frame:
   the results are what the C says.) */
void * _cdecl _alloca(unsigned);
unsigned results[10] = { 1 };
char *p; int k = 0;
void g(int a) { k += a; }
void h(int a, int b, int c) { k += a + b + c; }
void use(char *q, int from) { results[from] = q[0]; results[from + 1] = q[5]; results[from + 2] = q[9]; results[from + 3] = k; }
void _far no_variables(int n) { p = _alloca(n); p[0] = 11; p[5] = 22; p[9] = 33; g(1); h(100, 200, 300); use(p, 0); }
void _far with_one(int n) { int l = 5; char *q; g(l); q = _alloca(n); q[0] = 1; q[5] = 2; q[9] = 3; h(l, n, 4); g(7); use(q, 4); }
void _far start(void) { no_variables(10); with_one(10); }
