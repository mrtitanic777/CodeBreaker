/* switches: /AM /G2s /Oxs */
/* Which register a variable of a loop gets: the order in which they are chosen. */
extern int g, k, m;
int a1(int n) { int s = 0, t = 1; while (n) { s += t; t += s; n--; } return s; }
int a2(int n) { int s = 0, t = 1; while (n) { s += t; t += s; n--; } return t; }
int a3(int n) { int t = 1, s = 0; while (n) { s += t; t += s; n--; } return s; }
int a4(int n) { int s = 0, t = 1; while (n) { t += s; s += t; n--; } return s; }
int a5(int n) { int s = 0, t = 1; while (n) { n--; s += t; t += s; } return s; }
int a6(int n) { int s = 0, t = 1; while (n) { s += t; t += k; n--; } return s; }
int a7(int n) { int s = 0, t = 1; while (n) { s += k; t += s; n--; } return s; }
int a8(int n) { int s = 0, t = 1; while (n) { s += k; t += m; n--; } return s; }
int a9(int n) { int s = 0, t = 1; while (n) { s += k; t += m; n--; } return s + t; }
int b1(int n) { int s = 0, t = 1; while (n) { s += t; t += s; n--; } return s + t; }
int b2(int n) { int s, t; s = k; t = m; while (n) { s += t; t += s; n--; } return s; }
int b3(int n, int s, int t) { while (n) { s += t; t += s; n--; } return s; }
int b4(int s, int t, int n) { while (n) { s += t; t += s; n--; } return s; }
int b5(int s, int t, int n) { while (n) { s += t; t += s; n--; } return n; }
void b6(int s, int t, int n) { while (n) { s += t; t += s; n--; } k = t; }
int b7(int a, int b) { while (g) { a += k; b += a; } return b; }
int b8(int a, int b) { while (g) { a += k; b += a; } return a; }
int b9(int a, int b) { while (g) { a += k; b += m; } return a; }
int c1(int a, int b) { while (g) { a += k; b += m; } return b; }
int c2(int a, int b) { while (g) { a += k; b += m; } return a + b; }
int c3(int a, int b) { while (g) { a += k; b += m; } return a - b; }
int c4(int a, int b) { while (g) { a += k; a += m; b += m; } return b; }
int c5(int a, int b) { while (g) { a += k; b += m; b += k; } return b; }
int c6(int a, int b) { while (a != b) { a += k; b += m; } return b; }
int c7(int a, int b) { while (a != b) { a += k; b += m; } return a; }
int c8(int a, int b) { while (a != b) { a += k; b += m; } return g; }
int c9(int n) { int s = 0; while (n) { s += n; n--; } return s; }
int d1(int n) { int s = 0; while (n) { s += k; n--; } return s; }
int d2(int n) { int s = 0; while (n) { s += k; n--; } return g; }
int d3(int n, int d) { int s = 0; while (n) { s += d; n--; } return s; }
int d4(int n, int d) { int s = 0; while (n) { s += d; s += d; n--; } return s; }
int d5(int n) { int s = 0, t = 1, v = 2; while (n) { s += k; t += k; v += k; n--; } return s; }
int d6(int n) { int s = 0, t = 1, v = 2; while (n) { s += k; t += k; v += k; n--; } return t; }
int d7(int n) { int s = 0, t = 1, v = 2; while (n) { s += k; t += k; v += k; n--; } return v; }
int d8(int n) { int s = 0, t = 1, v = 2; while (g) { s += k; t += k; v += k; } return s; }
int d9(int n) { int s = 0, t = 1, v = 2; while (g) { s += t; t += v; v += s; } return s; }
