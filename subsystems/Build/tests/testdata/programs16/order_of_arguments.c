/* switches: /AS /G2s /Oxs; /AL /G2s /Oxs; /AS /G2s /Od; /AM /G0s /Ox; /AMw /G2s /Oxs */
/* Records and numbers among a call's arguments are worked out in the order they are pushed. */
unsigned results[40]; int n; int trace;
struct S { int a[5]; }; struct W { int w; }; struct L { long l; };
struct S _cdecl made(int k) { struct S s; int i; for (i = 0; i < 5; i++) s.a[i] = k + i; trace = trace * 10 + k; return s; }
struct W _cdecl word(int k) { struct W s; s.w = k; trace = trace * 10 + k; return s; }
int _cdecl number(int k) { trace = trace * 10 + k; return k; }
int _cdecl c2(struct S a, struct S b) { return a.a[1] * 100 + b.a[2]; }
int _pascal p2(struct S a, struct S b) { return a.a[1] * 100 + b.a[2]; }
int _cdecl c3(struct S a, int i, struct S b, struct W w) { return a.a[1] * 100 + b.a[2] + i + w.w; }
int _pascal p3(struct S a, int i, struct S b, struct W w) { return a.a[1] * 100 + b.a[2] + i + w.w; }
int _cdecl c1(int i, struct S b, int j) { return i + b.a[3] + j; }
void put(int v) { results[n++] = v; results[n++] = trace; trace = 0; }
void _far start(void)
{
    struct S s; s = made(6);
    trace = 0;
    put(c2(made(1), made(2))); put(p2(made(1), made(2)));
    put(c2(made(1), s)); put(c2(s, made(2)));
    put(c3(made(1), number(2), made(3), word(4)));
    put(p3(made(1), number(2), made(3), word(4)));
    put(c1(number(1), made(2), number(3)));
}
