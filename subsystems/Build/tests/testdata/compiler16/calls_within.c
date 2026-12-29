/* switches: /AM /G2s /Oxs; /AM /G2s /Ox; /AL /G2s /Oxs */
/* Calls of functions of this file: near in the segment of the caller, wherever they are defined; far into the others. */
extern int g;
void a1(int); void a2(int); void a3(int); void a4(int); void a5(int); void out(int);
int _far a6(int);
int _near a7(int);
#pragma alloc_text(OTHER, a2)
void a5(int x) { g = x; }
void one(int x) { a1(x); a2(x); a3(x); a4(x); a5(x); a6(x); a7(x); out(x); }
void a1(int x) { g = x; g += x * 5; a5(x); }
void a2(int x) { g = x * 7; a3(x); a1(x); }
int _far a6(int x) { return g / x; }
int _near a7(int x) { return g / x + 1; }
#pragma code_seg("THIRD")
void a3(int x) { g = x * 9; a4(x); one(x); }
void a4(int x) { g = x * 11; a3(x); a2(x); }
#pragma code_seg()
void last(int x) { a3(x); a1(x); a2(x); }
