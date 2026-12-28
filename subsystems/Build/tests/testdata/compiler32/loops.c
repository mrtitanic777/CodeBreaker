/* switches: /O1 /Gz; /O2 /Gz */
extern int __stdcall one_std(int); int table[20]; char text[20];
int sum_to(int n) { int i, s = 0; for (i = 0; i < n; i++) s += i; return s; }
int sum_array(const int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i]; return s; }
int sum_pointer(const int *p, int n) { int s = 0; while (n--) s += *p++; return s; }
int sum_table(void) { int i, s = 0; for (i = 0; i < 20; i++) s += table[i]; return s; }
void clear_table(void) { int i; for (i = 0; i < 20; i++) table[i] = 0; }
void fill_array(int *p, int n, int v) { int i; for (i = 0; i < n; i++) p[i] = v; }
void copy_array(int *to, const int *from, int n) { int i; for (i = 0; i < n; i++) to[i] = from[i]; }
int find_value(const int *p, int n, int v) { int i; for (i = 0; i < n; i++) if (p[i] == v) return i; return -1; }
int count_bits(unsigned a) { int n = 0; while (a) { n += a & 1; a >>= 1; } return n; }
void call_times(int n) { int i; for (i = 0; i < n; i++) one_std(i); }
void call_down(int n) { do one_std(n); while (--n); }
int greatest_divisor(int a, int b) { while (b) { int t = a % b; a = b; b = t; } return a; }
int length_of(const char *s) { int n = 0; while (*s++) n++; return n; }
void copy_text(char *to, const char *from) { while ((*to++ = *from++) != 0) ; }
int nested_sum(int n, int m) { int i, j, s = 0; for (i = 0; i < n; i++) for (j = 0; j < m; j++) s += i * j; return s; }
int factorial(int n) { int r = 1; while (n > 1) r *= n--; return r; }
void upper_case(char *s) { for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s -= 32; }
int until_found(void) { int i = 0; for (;;) { if (one_std(i)) break; i++; } return i; }
int compare_text(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a - *b; }
int skip_some(const int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) { if (p[i] < 0) continue; s += p[i]; } return s; }
