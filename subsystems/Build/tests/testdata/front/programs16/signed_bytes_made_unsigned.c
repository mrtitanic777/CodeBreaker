/* switches: /AM /G2s /Ox; /AS /G2s /Oxs; /AL /G3s /Ox; /AM /G2s /Od */
/* A signed byte below 0 that is made unsigned is above every other: two of them are then not compared as they are. */
unsigned results[24]; int n; void put(unsigned v) { results[n++] = v; }
char a = -1, b = 1; signed char s[3] = { -128, 0, 127 }; unsigned char c = 255, d = 1; int e;
int below(char x, char y) { return (unsigned)x < (unsigned)y; }
int not_above(char *x, char *y) { return (unsigned long)*x <= (unsigned long)*y; }
int as_they_are(char x, char y) { return x < y; }
int largest(void) { int i, m = 0; for (i = 1; i < 3; i++) if ((unsigned)s[i] > (unsigned)s[m]) m = i; return m; }
void _far start(void) {
    put((unsigned)a < (unsigned)b); put((unsigned long)a > (unsigned long)b); put(below(-1, 1)); put(below(1, -1)); put(below(-2, -1)); put(not_above(&a, &b)); put(not_above(&b, &a));
    put((unsigned)a == (unsigned)b); put((unsigned)a != (unsigned)b); put(as_they_are(-1, 1)); put((int)a < (int)b); put((long)a >= (long)b);
    put((unsigned)c > (unsigned)d); put((int)c < (int)d); put(largest()); e = (unsigned)a < (unsigned)b ? 5 : 6; put(e); put((unsigned)a < (unsigned short)b);
    if ((unsigned)a > (unsigned)b) put(7); else put(8);
}
