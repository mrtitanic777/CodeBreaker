/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs */
struct s3 { char a[3]; };
struct o3 { int k; struct s3 m; struct s3 arr[4]; };
extern struct s3 g3, h3, _far f3, _far e3, _far fv3[10];
extern struct o3 _far fo3;
extern struct s3 *np3, *nq3; extern struct s3 _far *fp3, _far *fq3;
extern void use3(void *);
void aff3(void) { f3 = e3; }
void alf3(void) { struct s3 a; a = f3; use3(&a); }
void afl3(void) { struct s3 a; use3(&a); f3 = a; }
void bxm3(struct o3 _far *p) { p->m = g3; }
void bmx3(struct o3 _far *p) { g3 = p->m; }
void bxx3(struct o3 _far *p, struct o3 _far *q) { p->m = q->arr[1]; }
void cpg3(struct s3 _far *p) { *p = g3; }
void cgp3(struct s3 _far *p) { g3 = *p; }
void cpf3(struct s3 _far *p) { *p = f3; }
void cpl3(struct s3 _far *p) { struct s3 a; use3(&a); *p = a; }
void clp3(struct s3 _far *p) { struct s3 a; a = *p; use3(&a); }
void dfv3(int i) { fv3[1] = fv3[i]; }
void dfc3(void) { fo3.arr[1] = fo3.m; }
void dgf3(void) { g3 = fv3[2]; }
void egl3(void) { *fp3 = *fq3; }
void egl23(void) { *fp3 = g3; }
void egl33(void) { g3 = *fp3; }
void egl43(void) { *np3 = *nq3; }
void egl53(struct s3 *p) { *p = *nq3; }
void egl63(struct s3 *p) { *np3 = *p; }
int __export __loadds fex3(void) { struct s3 a, b; use3(&a); b = a; use3(&b); return 1; }
struct s6 { char a[6]; };
struct o6 { int k; struct s6 m; struct s6 arr[4]; };
extern struct s6 g6, h6, _far f6, _far e6, _far fv6[10];
extern struct o6 _far fo6;
extern struct s6 *np6, *nq6; extern struct s6 _far *fp6, _far *fq6;
extern void use6(void *);
void aff6(void) { f6 = e6; }
void alf6(void) { struct s6 a; a = f6; use6(&a); }
void afl6(void) { struct s6 a; use6(&a); f6 = a; }
void bxm6(struct o6 _far *p) { p->m = g6; }
void bmx6(struct o6 _far *p) { g6 = p->m; }
void bxx6(struct o6 _far *p, struct o6 _far *q) { p->m = q->arr[1]; }
void cpg6(struct s6 _far *p) { *p = g6; }
void cgp6(struct s6 _far *p) { g6 = *p; }
void cpf6(struct s6 _far *p) { *p = f6; }
void cpl6(struct s6 _far *p) { struct s6 a; use6(&a); *p = a; }
void clp6(struct s6 _far *p) { struct s6 a; a = *p; use6(&a); }
void dfv6(int i) { fv6[1] = fv6[i]; }
void dfc6(void) { fo6.arr[1] = fo6.m; }
void dgf6(void) { g6 = fv6[2]; }
void egl6(void) { *fp6 = *fq6; }
void egl26(void) { *fp6 = g6; }
void egl36(void) { g6 = *fp6; }
void egl46(void) { *np6 = *nq6; }
void egl56(struct s6 *p) { *p = *nq6; }
void egl66(struct s6 *p) { *np6 = *p; }
int __export __loadds fex6(void) { struct s6 a, b; use6(&a); b = a; use6(&b); return 1; }
struct s12 { char a[12]; };
struct o12 { int k; struct s12 m; struct s12 arr[4]; };
extern struct s12 g12, h12, _far f12, _far e12, _far fv12[10];
extern struct o12 _far fo12;
extern struct s12 *np12, *nq12; extern struct s12 _far *fp12, _far *fq12;
extern void use12(void *);
void aff12(void) { f12 = e12; }
void alf12(void) { struct s12 a; a = f12; use12(&a); }
void afl12(void) { struct s12 a; use12(&a); f12 = a; }
void bxm12(struct o12 _far *p) { p->m = g12; }
void bmx12(struct o12 _far *p) { g12 = p->m; }
void bxx12(struct o12 _far *p, struct o12 _far *q) { p->m = q->arr[1]; }
void cpg12(struct s12 _far *p) { *p = g12; }
void cgp12(struct s12 _far *p) { g12 = *p; }
void cpf12(struct s12 _far *p) { *p = f12; }
void cpl12(struct s12 _far *p) { struct s12 a; use12(&a); *p = a; }
void clp12(struct s12 _far *p) { struct s12 a; a = *p; use12(&a); }
void dfv12(int i) { fv12[1] = fv12[i]; }
void dfc12(void) { fo12.arr[1] = fo12.m; }
void dgf12(void) { g12 = fv12[2]; }
void egl12(void) { *fp12 = *fq12; }
void egl212(void) { *fp12 = g12; }
void egl312(void) { g12 = *fp12; }
void egl412(void) { *np12 = *nq12; }
void egl512(struct s12 *p) { *p = *nq12; }
void egl612(struct s12 *p) { *np12 = *p; }
int __export __loadds fex12(void) { struct s12 a, b; use12(&a); b = a; use12(&b); return 1; }
