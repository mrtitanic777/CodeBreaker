/* switches: /AM /G0s /Ox; /AM /G2s /Oxs; /AMw /G3s /Osh; /AM /G2s /Osh; /AM /G3s /Ox; /AL /G3s /Oxs */
/* Longs beside the numbers that their high half alone is compared with: each answer is a bit, the same as with the number in a variable. And longs
   that get a value before the comma of a test. */
unsigned results[32] = { 1 };
long values[16] = { 0L, 1L, -1L, -2L, 0xFFFEL, 0xFFFFL, 0x10000L, 0x4FFFEL, 0x4FFFFL, 0x50000L, -0x50000L, -0x50001L, 0x7FFFFFFFL, (long)0x80000000L, 0x7FFEFFFFL, 0x7FFF0000L };
long m; unsigned long n; int at, g;
long limit[6] = { -1L, 0x4FFFFL, 0x50000L, -0x50000L, 0x7FFEFFFFL, 0xFFFFL };
long f(int i) { at++; return values[i & 15]; }
unsigned long u(int i) { at++; return (unsigned long)values[i & 15]; }

unsigned with_numbers(int i)
{
    long v; unsigned r;
    v = f(i); r = 0;
    if (v > -1) r |= 1;
    if (v <= -1) r |= 2;
    if (v > 0x4FFFFL) r |= 4;
    if (v <= 0x4FFFFL) r |= 8;
    if (v >= 0x50000L) r |= 16;
    if (v < 0x50000L) r |= 32;
    if (v < -0x50000L) r |= 64;
    if (v > 0x7FFEFFFFL) r |= 128;
    return r;
}
unsigned with_variables(int i)
{
    long v; unsigned r;
    v = f(i); r = 0;
    if (v > limit[0]) r |= 1;
    if (v <= limit[0]) r |= 2;
    if (v > limit[1]) r |= 4;
    if (v <= limit[1]) r |= 8;
    if (v >= limit[2]) r |= 16;
    if (v < limit[2]) r |= 32;
    if (v < limit[3]) r |= 64;
    if (v > limit[4]) r |= 128;
    return r;
}
unsigned unsigned_numbers(int i)
{
    unsigned r = 0;
    n = u(i);
    if (n > 0xFFFFL) r |= 1;
    if (n <= 0xFFFFL) r |= 2;
    if (n >= 0x10000L) r |= 4;
    if (n < 0x10000L) r |= 8;
    if (n > 0x4FFFFL) r |= 16;
    if (n < 0x80000000L) r |= 32;
    if (n >= 0x80000000L) r |= 64;
    return r;
}
unsigned unsigned_variables(int i)
{
    unsigned r = 0;
    n = u(i);
    if (n > (unsigned long)limit[5]) r |= 1;
    if (n <= (unsigned long)limit[5]) r |= 2;
    if (n >= (unsigned long)limit[5] + 1) r |= 4;
    if (n < (unsigned long)limit[5] + 1) r |= 8;
    if (n > (unsigned long)limit[1]) r |= 16;
    if (n < (unsigned long)values[13]) r |= 32;
    if (n >= (unsigned long)values[13]) r |= 64;
    return r;
}
int one(int h) { long v; v = f(h); if (v > -1) return 1; return 2; }
int after_comma(int h) { long v; if (h && (v = f(h), v == 0)) return 1; return 2; }
int twice(int h) { long v; v = f(h); g += (int)v; if (v > -1 && (v = f(h + 1), v == 0)) return (int)v + 1; return (int)v + 2; }
int given_back(int h) { long v; if (v = f(h), v > 0x4FFFFL) return (int)v; return 2; }
int until_none(int h) { long v; while (v = f(h), v != 0) { g ^= (int)v; h++; } return h + (int)v; }
int kept_or_new(int h) { long v; v = f(h); if (h > 3 || (v = f(h + 2), v == -1)) return (int)v; return (int)(v >> 16); }
int from_memory(int h) { long v; if (h && (v = m, v == 0)) return 1; return 2; }

void _far start(void)
{
    int i; unsigned a = 0, b = 0;
    for (i = 0; i < 16; i++) {
        if (with_numbers(i) != with_variables(i)) a |= 1 << i;
        if (unsigned_numbers(i) != unsigned_variables(i)) b |= 1 << i;
        results[3] = results[3] * 3 + with_numbers(i);
        results[4] = results[4] * 3 + unsigned_numbers(i);
        results[5] = results[5] * 3 + one(i);
        results[6] = results[6] * 3 + after_comma(i);
        results[7] = results[7] * 3 + twice(i);
        results[8] = results[8] * 3 + given_back(i);
        results[9] = results[9] * 3 + until_none(i);
        results[10] = results[10] * 3 + kept_or_new(i);
        m = f(i);
        results[11] = results[11] * 3 + from_memory(i);
    }
    results[1] = a; results[2] = b; results[12] = at; results[13] = g;
}
