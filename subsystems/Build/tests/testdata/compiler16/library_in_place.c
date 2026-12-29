/* switches: /AM /G3s /Oxs; /AMw /G3s /Oxs; /AM /G2s /Ox; /AM /G2s /Oxs; /AL /G3s /Oxs */
typedef unsigned size_t;
char *strcpy(char *, const char *); char *strcat(char *, const char *); size_t strlen(const char *); int strcmp(const char *, const char *);
void *memcpy(void *, const void *, size_t); void *memset(void *, int, size_t); int memcmp(const void *, const void *, size_t);
char _far * _far _fstrcpy(char _far *, const char _far *); char _far * _far _fstrcat(char _far *, const char _far *); size_t _far _fstrlen(const char _far *); int _far _fstrcmp(const char _far *, const char _far *);
void _far * _far _fmemcpy(void _far *, const void _far *, size_t); void _far * _far _fmemset(void _far *, int, size_t); int _far _fmemcmp(const void _far *, const void _far *, size_t);
extern char a[], b[]; extern char _far fa[], _far fb[]; void f(char *); void ff(char _far *); int g(int);
void n1(char *p, char *q) { strcpy(p, q); }
void n2(char *p, char *q) { strcat(p, q); }
int n3(char *p) { return strlen(p); }
int n4(char *p, char *q) { return strcmp(p, q); }
void n5(char *p, char *q, int n) { memcpy(p, q, n); }
void n6(char *p, int c, int n) { memset(p, c, n); }
int n7(char *p, char *q, int n) { return memcmp(p, q, n); }
void n8(void) { strcpy(a, b); }
void n9(void) { strcpy(a, "abc"); strcat(a, b); }
void s1(void) { char x[80]; strcpy(x, a); strcat(x, b); f(x); }
void s2(void) { char x[80], y[80]; f(x); strcpy(y, x); f(y); }
char *r1(char *p, char *q) { return strcpy(p, q); }
char *r2(char *p, char *q) { return strcat(p, q); }
void c1(char *p, char *q) { memcpy(p, q, 10); }
void c2(char *p, char *q) { memcpy(p, q, 7); }
void c3(char *p) { memset(p, 0, 20); }
void c4(char *p) { memset(p, ' ', 21); }
int c5(char *p, char *q) { return strcmp(p, q) == 0; }
void c6(char *p, char *q) { if (!strcmp(p, q)) f(p); }
void c7(char *p) { if (strlen(p) > 5) f(p); }
void c8(char *p) { p[strlen(p) - 1] = 0; }
void f1(char _far *p, char _far *q) { _fstrcpy(p, q); }
void f2(char _far *p, char _far *q) { _fstrcat(p, q); }
int f3(char _far *p) { return _fstrlen(p); }
int f4(char _far *p, char _far *q) { return _fstrcmp(p, q); }
void f5(char _far *p, char _far *q, int n) { _fmemcpy(p, q, n); }
void f6(char _far *p, int c, int n) { _fmemset(p, c, n); }
int f7(char _far *p, char _far *q, int n) { return _fmemcmp(p, q, n); }
void f8(void) { _fstrcpy(fa, fb); }
void f9(char _far *p) { char x[80]; _fstrcpy(x, p); _fstrcat(x, a); ff(x); }
void g1(char _far *p, char _far *q) { _fmemcpy(p, q, 10); }
void g2(char _far *p, char _far *q) { _fmemcpy(p, q, 7); }
void g3(char _far *p) { _fmemset(p, 0, 21); }
char _far *g4(char _far *p, char _far *q) { return _fstrcpy(p, q); }
int g5(char *p, int i, char *q) { strcpy(p + i, q + 3); return i; }
