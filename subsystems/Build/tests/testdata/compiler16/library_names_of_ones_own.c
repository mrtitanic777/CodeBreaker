/* switches: /AM /G3s /Oxs; /AMw /G2s /Oxs; /AL /G3s /Ox */
/* Functions with names of the library's: which are called, and which are done in place. */
char *strcpy(char *, const char *); unsigned strlen(const char *); int strcmp(const char *, const char *);
void *memset(void *, int, unsigned); void *memcpy(void *, const void *, unsigned);
extern char text[], other[]; extern int n;
#pragma function(strcpy, strcmp)
char *strcpy(char *to, const char *from) { *to = *from; return to; }
void a1(char *p) { strcpy(p, text); }
#pragma function(strlen)
int a2(char *p) { return strlen(p); }
#pragma intrinsic(strlen)
int a3(char *p) { return strlen(p); }
static int strcmp(const char *a, const char *b) { return *a - *b + n; }
int a4(char *p) { return strcmp(p, other); }
int a5(char *p) { unsigned (*f)(const char *) = strlen; return f(p); }
void a6(char *p) { memset(p, 0, n); }
#pragma function(memset, memcpy)
void a7(char *p) { memset(p, 0, n); memcpy(p, text, 6); }
