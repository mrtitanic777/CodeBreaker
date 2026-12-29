/* switches: /AM /G2s /Ox; /AS /G2s /Oxs; /AL /G3s /Ox; /AM /G2s /Od; /AM /G2s /Ox /Gf */
/* Two equal texts are two objects without /Gf; what does not fit in an array of a known length is left out; the difference of pointers to
   different types counts what the left one leads to; where a member is in a record is a constant. */
unsigned results[32]; int n; void put(unsigned v) { results[n++] = v; }
#if 1 << 2 == 4 && !defined(NONE)
struct S { char a; int b; int c; char d[3]; } s;
#define AT(m) ((unsigned)&((struct S *)0)->m)
enum { E = AT(c) }; struct B { int x : AT(b); } bits; static int first = AT(b) + 2; char sized[AT(d)];
#endif
char cut[2] = "abc", rows[2][2] = { "xyz", "pq" }, exact[3] = "abc"; extern int unknown[]; int a[10];
int less(int *p, char *q) { return (int)(p - q); }
int more(char *p, int *q) { return (int)(p - q); }
int at(int v) { switch (v) { case AT(c): return 1; case AT(d): return 2; } return 0; }
int twice(int v) { _asm { mov ax, v } _asm { add ax, ax } }
int same_line(int v) { { _asm add v, 3 } return v; }
void _far start(void) {
    char *p = "same", *q = "same"; p[0] = 'S';
    put(p[0]); put(q[0]); put(p == q);
    put(cut[0]); put(cut[1]); put(sizeof cut); put(rows[0][1]); put(rows[1][0]); put(rows[1][1]); put(exact[2]);
    put(less(a + 8, (char *)a)); put(more((char *)(a + 8), a));
    put(E); put(first); put(sizeof sized); put(sizeof bits); put(at(4)); put(at(5)); put(at(6)); put(sizeof unknown);
    put(twice(21)); put(same_line(4));
}
