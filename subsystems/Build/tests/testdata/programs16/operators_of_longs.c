/* switches: /AM /G0s /Oxs; /AS /G1s /Ox; /AL /G2s /Oxs; /AC /G3s /Ox; /AH /G3s /Oxs; /AM /G3s /Oxsh; /AMw /G2s /Oxsegh */
/* Every operator of longs, signed and unsigned, with values, numbers, words, bytes, places and calls on either side. */
unsigned results[400]; int n;
void _far putl(long v) { results[n] = results[n] * 31 + (unsigned)v; n = (n + 1) % 400; results[n] = results[n] * 31 + (unsigned)(v >> 16); n = (n + 1) % 400; }
long table[6] = { 0x12345678L, -5L, 70000L, 1L, -2147483647L, 255L }; unsigned long _far away[4] = { 0x89ABCDEFUL, 3UL, 65536UL, 40000UL };
struct r { char c; long l; unsigned long u; } rec = { 1, -77777L, 0xF0000001UL };
long _far give(long v) { return v + 1; }
void binary(long a, long b) { putl(a + b); putl(a - b); putl(a * b); putl(a & b); putl(a | b); putl(a ^ b); if (b) { putl(a / b); putl(a % b); } putl((a < b) + (a <= b) * 2 + (a > b) * 4 + (a >= b) * 8 + (a == b) * 16 + (a != b) * 32); }
void ubinary(unsigned long a, unsigned long b) { putl(a * b); if (b) { putl(a / b); putl(a % b); } putl((a < b) + (a <= b) * 2 + (a > b) * 4 + (a >= b) * 8); }
void shifts(long a, unsigned long u, int by) { putl(a << by); putl(a >> by); putl(u >> by); putl(a << 1); putl(a >> 1); putl(u >> 3); putl(a << 8); putl(a >> 8); putl(u >> 8); putl(a << 16); putl(a >> 16); putl(u >> 20); putl(a << 27); putl(a >> 31); putl(u >> 31); }
void numbers(long a, unsigned long u) { putl(a * 2); putl(a * 10); putl(a * 100000L); putl(a / 2); putl(a / 16); putl(a % 16); putl(u / 16); putl(u % 1024); putl(a / 10); putl(a % 10); putl(u / 10); putl(u % 10); putl(a / 70000L); putl(a + 65536L); putl(a - 1); putl(a & 0xFFFFL); putl(a & 0xFF0000L); putl(a | 0x80000000L); putl(a ^ -1L); putl(-a); putl(~a); putl(!a); putl(5L - a); putl(100000L / (a | 1)); }
void mixed(long a, int i, unsigned w, char c, unsigned char b) { putl(a + i); putl(a - w); putl(a * i); putl(a / (i | 1)); putl(a % (w | 1)); putl(a & c); putl(a | b); putl(i - a); putl(w * a); putl((long)i * i); putl((unsigned long)w * w); putl((long)i * w); putl((a * i) / (c | 1)); putl((int)a * 3); putl((char)a + a); putl((long)w << 16 | i); putl((unsigned)(a / 3)); putl((unsigned)(a % 7)); }
void places(int i, long _far *p) { table[i] += 5; table[i] -= rec.l; table[i] *= 3; table[i] /= 7; table[i] %= 100000L; table[i] <<= 2; table[i] >>= 1; table[i] &= ~4L; table[i] |= 0x10001L; table[i] ^= p[1]; putl(table[i]); *p += i; *p -= 1; *p *= *p; *p /= i + 1; *p <<= i; *p >>= 2; p[i] ^= *p; putl(*p); putl(p[i]); putl(table[i]++); putl(++table[i]); putl(p[0]--); putl(--*p); rec.l += give(rec.l); rec.u /= 3; rec.u %= 1000003UL; rec.u >>= i; putl(rec.l); putl(rec.u); away[i & 3] /= 7; away[i & 3] += rec.u; away[i & 3] >>= i; putl(away[i & 3]); }
void calls(long a, long b) { putl(give(a) + give(b)); putl(give(a) * give(b)); putl(give(a) / (give(b) | 1)); putl(give(a) < give(b)); putl(give(give(a)) - table[1] * give(b)); putl(a ? give(a) : b); putl(a && give(b)); putl((a > b ? a : b) - (a < b ? a : b)); }
int tests(long a, unsigned long u) { int r = 0; if (a) r |= 1; if (!u) r |= 2; if (a < 0) r |= 4; if (a >= 0 && u > 5) r |= 8; if (a == 0x12345678L) r |= 16; if (u >= 0x80000000UL) r |= 32; if ((a & 0x10000L) != 0) r |= 64; if (a > 0) r |= 128; if (a <= 65535L) r |= 256; while (a > 100) { a /= 3; r += 512; } for (; u > 70000UL; u -= u / 2) r ^= 0x4000; do a += 40000L; while (a < 100000L); return r + (int)a; }
void _far start(void)
{
    int i, j;
    for (i = 0; i < 6; i++) for (j = 0; j < 6; j++) { binary(table[i], table[j]); ubinary(table[i], table[j]); }
    for (i = 0; i < 6; i++) { shifts(table[i], away[i & 3], i * 6); numbers(table[i], away[i & 3]); mixed(table[i], i * 1000 - 2500, 60000u - i, (char)(i * 40), (unsigned char)(i * 50)); calls(table[i], table[5 - i]); putl(tests(table[i], away[i & 3])); }
    for (i = 0; i < 4; i++) places(i, (long _far *)&table[1]);
}
