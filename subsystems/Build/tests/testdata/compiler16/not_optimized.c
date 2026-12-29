/* switches: /AS /G2s /Od */
/* recorded with the quick generator (Q23.EXE) */
int arr[10]; unsigned ua[10]; long la[9]; char c, ca[9]; unsigned char b; int g,h,i,j; unsigned u; long l,m,n;
struct s4{int a; int k;} s4[9]; struct s12{int a; int q[4]; int z;} s12[9]; 
void a1(void) { arr[g] *= 7; arr[g] *= h; }
void a2(void) { arr[g] /= 7; arr[g] /= h; }
void a3(void) { ua[g] %= h; ua[g] /= 7; ua[g] *= h; }
void a4(void) { u = u % h; u = u * 5; u = u * h; u = u / 7; }
void a5(int *p) { *p *= 3; *p /= 3; *p %= h; }
void a6(void) { la[g] *= m; la[g] /= 7; la[g] <<= 3; }
void a7(void) { g = (g - h) * (i << 3); }
void a8(void) { g = (g - h) - (i - j); h = (g + h) + (i + j); }
void a9(void) { g = ((g + 1) - (h + 1)) - ((i + 1) - (j + 1)); }
void b1(void) { l = (l + m) + (m + n); }
void b2(void) { l = (l & m) - (m | n); }
void b3(void) { while (l < m) l++; }
int b5(int x) { if (x) { return 1; } else g = 2; return 0; }
int b6(int x) { if (x) return 1; else if (g) return 2; else h = 3; return 0; }
void b7(void) { s4[g].k = 3; h = s4[g].k + s4[g].a; }
void b8(void) { s12[g].q[h] = 3; s12[g].q[2] = 4; h = s12[2].q[g]; }
void b9(void) { g += arr[h]; arr[g] -= arr[h]; }
void c1(void) { arr[g] = h * 3; arr[g + 1] = arr[g] * 3; }
int c2(void) { int o[4]; o[g] = 3; o[g + 1] = 4; o[2] = 5; return o[h]; }
int c3(void) { struct s4 o[4]; o[g].k = 3; return o[h].a; }
void c4(void) { ca[g] += 3; ca[g] *= 3; ca[g] <<= 2; ca[g] /= h; }
int c5(void) { if (!(g && h)) return 1; if (!g) return 2; if ((g && h) == 0) return 3; return !(g || h); }
int c6(char x, char y) { return x * y; }
int c7(char x, char y) { return x + y; }
int c8(void) { return -(g + h) + ~(i + j); }
int c9(int x) { return x ? g + 1 : h - 1; }
int d1(void) { return (g * 4 - h) * (i / 8 + j); }
int d2(void) { return arr[g + 1] + arr[g - 1] + arr[g * 2 + h]; }
