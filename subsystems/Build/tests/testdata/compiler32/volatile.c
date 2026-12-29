/* switches: /O1 /Gz; /O2 /Gz */
extern volatile int va, vw; extern volatile unsigned char vb; extern volatile short vs; extern int g, h;
int __stdcall one(int);
int v1(void) { return va; }
int v2(int a) { return va + a; }
int v3(int a) { return a + va; }
int v4(void) { return va + va; }
void v5(void) { va = 1; va = 2; }
void v6(void) { va++; }
void v7(int a) { va += a; }
void v8(void) { va; }
void v9(void) { while (va) ; }
void v10(void) { while (!(vb & 1)) ; g = 1; }
int v11(void) { return vb; }
int v12(void) { return vs; }
int v13(int a) { if (va == 5) return a; return 0; }
int v14(volatile int *p) { return *p + p[1]; }
void v15(volatile int *p, int a) { *p = a; p[1] = a; }
int v16(int a) { volatile int l = a; return l; }
int v17(int a) { volatile int l; l = a; while (l) l--; return a; }
int v18(int a) { volatile int l = 0; int i; for (i = 0; i < a; i++) l += i; return l; }
int v19(int a) { va = a; return va; }
int v20(void) { vb |= 4; vb &= ~1; return 0; }
int v21(volatile int a) { a++; return a; }
int v22(int a) { return a * va; }
int v23(int a) { return va - a; }
int v24(int a) { return a - va; }
int v25(void) { return va == vw; }
int v26(void) { return va < 3 ? g : h; }
void v27(void) { va = g; vw = g; }
void v28(void) { va = va; }
int v29(int a) { g = va; return one(va); }
void v30(void) { va = vw = 0; }
int v31(void) { int x = va; return x + g; }
int v32(void) { int x = va, y = vw; return x - y; }
int v33(int a) { return va & 0xff; }
int v34(int a) { return (va >> 8) & 0xff; }
int v35(int a) { return (char)va; }
void v36(int a) { vb = (unsigned char)a; vs = (short)a; }
int v37(void) { if (va & 0x80) return 1; return 2; }
int v38(void) { if (vb) g++; if (!vs) h++; return 0; }
