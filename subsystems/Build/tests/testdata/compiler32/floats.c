/* switches: /O1 /Gz; /O2 /Gz */
double d; float f; extern double __cdecl give(double);
double real_add(double a, double b) { return a + b; }
double real_sub(double a, double b) { return a - b; }
double real_mul(double a) { return a * 2.5; }
double real_div(double a, double b) { return a / b; }
float real_short(float a, float b) { return a * b; }
double real_of(int a) { return a; }
int real_to_int(double a) { return (int)a; }
int real_less(double a, double b) { return a < b; }
double real_negate(double a) { return -a; }
void real_set(double a) { d = a; }
void real_set_short(double a) { f = (float)a; }
double real_call(double a) { return give(a) + 1.0; }
double real_sum(const double *p, int n) { int i; double s = 0; for (i = 0; i < n; i++) s += p[i]; return s; }
