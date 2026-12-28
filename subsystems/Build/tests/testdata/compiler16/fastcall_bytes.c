/* switches: /AM /G2s /Oxs */
#define F _near _fastcall
#define W _far _pascal _export
extern int e0(void); extern int e1(int); extern long l0(void); extern int g, h; extern long gl; extern char d[];
int F k1(a1) int a1; { if ((char)a1 == *(char*)d) return 0; return 1; }
int F k2(a1) int a1; { if ((char)a1 == (char)g) return 0; return a1; }
int F k3(char a1) { if (a1 == *(char*)d) return 0; return 1; }
int F k4(int a1) { return (char)a1; }
int F k5(int a1) { g = (char)a1; return 0; }
int F k6(int a1) { return a1 & 0xff; }
int F k7(int a1, int a2) { if ((char)a2 == *(char*)d) return a1; return 1; }
int F k8(int a1) { char c; c = (char)a1; d[1] = c; return 0; }
int F k9(int a1) { d[1] = (char)a1; return 0; }
int F ka(int a1) { d[1] = (char)a1; return a1; }
int F kb(int a1) { d[1] = (char)(a1 >> 8); return 0; }
int F kc(int a1) { if ((char)a1) return 0; return 1; }
int F kd(int a1) { if ((char)a1 == 5) return 0; return 1; }
