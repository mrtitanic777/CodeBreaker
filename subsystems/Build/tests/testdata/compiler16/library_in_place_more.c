/* switches: /AM /G3s /Oxs; /AMw /G3s /Oxs; /AM /G2s /Ox; /AM /G2s /Oxs; /AL /G3s /Oxs */
typedef unsigned size_t;
char *strcpy(char *, const char *); char *strcat(char *, const char *); size_t strlen(const char *); int strcmp(const char *, const char *);
void *memcpy(void *, const void *, size_t); void *memset(void *, int, size_t); int memcmp(const void *, const void *, size_t);
char _far * _far _fstrcpy(char _far *, const char _far *); char _far * _far _fstrcat(char _far *, const char _far *); size_t _far _fstrlen(const char _far *); int _far _fstrcmp(const char _far *, const char _far *);
void _far * _far _fmemcpy(void _far *, const void _far *, size_t); void _far * _far _fmemset(void _far *, int, size_t); int _far _fmemcmp(const void _far *, const void _far *, size_t);
extern char a[], b[]; extern char _far fa[], _far fb[]; void f(char *); char *itoa(int, char *, int); void ff(char _far *); int g(int);
void n1(char *p, char *q) { strcpy(p, q); }
extern char *gp, *gq; extern char _far *fp, _far *fq; struct T { int x; char n[20]; char *p; char _far *q; }; extern struct T t[]; char *h(void);
void m0(char *p) { strcpy(gp, p); }
void m1(char *p) { strcpy(p, gp); }
void m2(char *p) { strcpy(p, "x"); }
void m3(char *p) { strcpy(a, p); }
void m4(int i, char *p) { strcpy(t[i].n, p); }
void m5(int i, char *p) { strcpy(p, t[i].n); }
void m6(char *p, char *q) { strcat(strcpy(p, q), a); }
void m7(char *p) { strcpy(p, h()); }
void m8(void) { strcpy(gp, gq); }
int m9(char *p, char *q) { return strlen(p) + strlen(q); }
int l1(char *p) { register char *q = p; while (*q) q++; strcpy(q, p); return strlen(q); }
void l2(char *p) { int i; for (i = 0; i < 10; i++) { strcpy(t[i].n, p); p += strlen(p) + 1; } }
int l3(void) { return strlen(a); }
void l4(char *p, int n) { memset(p + n, 0, 6); }
void l5(char *p) { memset(p, 1, 4); } 
void l6(char *p) { memset(p, 0, 2); }
void l7(char *p) { memset(p, 0, 1); }
void k1(char *p, char *q) { memcpy(p, q, 1); }
void k2(char *p, char *q) { memcpy(p, q, 2); }
void k3(char *p, char *q) { memcpy(p, q, 4); }
void k4(char *p, char *q) { memcpy(p, q, 11); }
char *k5(char *p, char *q) { return memcpy(p, q, 11); }
void k6(char *p) { memset(p, 0, 0); }
int k7(char *p, char *q) { return memcmp(p, q, 5); }
void j0(char _far *p) { _fstrcpy(fp, p); }
void j1(char _far *p) { _fstrcpy(p, fp); }
void j2(char _far *p) { _fstrcpy(p, a); }
void j3(void) { char x[40], y[40]; ff(x); _fstrcpy(y, x); ff(y); }
void j4(struct T _far *u, int i) { _fstrcpy(u[i].n, u->q); }
void j5(void) { _fstrcpy(fp, fq); }
void j6(char _far *p, char _far *q) { p[_fstrlen(p) - 1] = 0; if (_fstrcmp(p, q)) ff(q); }
void j7(char _far *p, int c) { _fmemset(p + 3, c, 10); }
int j8(char _far *p) { return _fstrlen(p) + 1; }
void j9(void) { char x[40]; _fmemset(x, 0, 40); ff(x); }
