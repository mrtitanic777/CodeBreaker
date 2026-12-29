/* switches: /AM /G2s /Oxs; /AS /G0s /Ox; /AL /G2s /Oxs; /AM /G3s /Oxsh; /AMw /G2s /Oxs */
/* Kinds of calls, room taken at run time, pragmas, and statements in unusual places. */
unsigned results[90]; int n;
void _far put(unsigned v) { results[n++] = v; }
typedef char *list; int _cdecl sum(int count, ...) { list at = (list)(&count + 1); int t = 0; while (count--) { t += *(int *)at; at += 2; } return t; }
long _far _cdecl suml(char *kinds, ...) { list at = (list)&kinds + sizeof kinds; long t = 0; for (; *kinds; kinds++) if (*kinds == 'l') { t += *(long *)at; at += 4; } else { t += *(int *)at; at += 2; } return t; }
int _pascal order(int a, char b, long c) { return a - b + (int)c; } int _far _pascal far_order(long a, int b) { return (int)(a >> 16) - b; }
int _near _fastcall quick(int a, int b, int c, int d) { return a + b * 2 + c * 4 + d * 8; } long _fastcall quick_long(long a, int b) { return a * b; } int _far _fastcall far_quick(char a, unsigned char b, char *c) { return a + b + *c; }
int (*table[2])(int, ...) = { (int (*)(int, ...))sum, (int (*)(int, ...))sum }; int (_pascal *by_pascal)(int, char, long) = order; int (_far _pascal *far_by)(long, int) = far_order; int (_near _fastcall *by_quick)(int, int, int, int) = quick;
#pragma check_stack(on)
int checked(int a) { char room[300]; int i; for (i = 0; i < 300; i++) room[i] = (char)(i + a); return room[299] + room[a]; }
#pragma check_stack(off)
#pragma optimize("", off)
int slow(int a) { int t = a * 2; t = t + a; if (t > 10) t--; return t; }
#pragma optimize("", on)
#pragma pack(1)
struct tight { char a; int b; char c; long d; };
#pragma pack(2)
struct loose { char a; int b; char c; long d; };
#pragma pack()
int packs(void) { static struct tight t = { 1, 2, 3, 4 }; static struct loose l[2] = { { 5, 6, 7, 8 }, { 9, 10, 11, 12 } }; return sizeof t * 100 + sizeof l + t.b + (int)t.d + l[1].c + (int)l[1].d; }
int recursive(int a, int b) { return b ? recursive(b, a % b) : a; } int even(int); int odd(int a) { return a ? even(a - 1) : 0; } int even(int a) { return a ? odd(a - 1) : 1; }
int into(int a) { int t = 0; if (a & 1) goto inside; for (; a < 9; a++) { t += 10; inside: t += a; } return t; }
int device(char *to, char *from, int count) { int k = (count + 3) / 4; if (!count) return 0; switch (count % 4) { case 0: do { *to++ = *from++; case 3: *to++ = *from++; case 2: *to++ = *from++; case 1: *to++ = *from++; } while (--k > 0); } return to[-1]; }
int wide(unsigned v) { switch (v) { case 0: return 1; case 1000: return 2; case 40000u: return 3; case 65535u: return 4; case 7: case 8: case 9: return 5; } return 6; } int of_long(long v) { switch (v) { case 100000L: return 1; case -1L: return 2; case 5: return 3; } return 4; } int of_char(char c) { switch (c) { case 'a': case 'e': return 1; case -3: return 2; default: return c > 'm'; } }
unsigned many(int a, int b, int c, int d, int e, int f, int g, int h) { int i = a ^ b, j = c ^ d, k = e ^ f, l = g ^ h, m; for (m = 0; m < a; m++) { i += j; j ^= k; k -= l; l += i + m; a += (b & 1) - 1; c ^= i; d += j; e -= k; f |= l; } return i + j * 3 + k * 5 + l * 7 + a + b + c + d + e + f + g + h; }
void _far start(void)
{
    char here[20]; int v = 77;
    put(sum(3, 10, 20, 30)); put((unsigned)suml("lil", 100000L, 5, -3L)); put(order(9, 'a', 3L)); put(far_order(0x50000L, 7)); put(quick(1, 2, 3, 4)); put((unsigned)quick_long(70000L, 9)); put(far_quick('a', 200, "xyz"));
    put(table[v & 1](2, 5, 6)); put(by_pascal(4, 5, 6L)); put(far_by(0x70001L, 3)); put(by_quick(4, 3, 2, 1)); put(checked(5)); put(slow(9)); put(packs()); put(recursive(84, 36)); put(odd(7)); put(into(4)); put(into(5));
    put(device(here, "abcdefghijk", 11)); put(here[0] + here[10]); put(wide(1000)); put(wide(40000u)); put(wide(65535u)); put(wide(8)); put(wide(3)); put(of_long(100000L)); put(of_long(-1L)); put(of_long(34464L)); put(of_char('e')); put(of_char(-3)); put(of_char('z')); put(many(5, 2, 3, 4, 5, 6, 7, 8));
}
