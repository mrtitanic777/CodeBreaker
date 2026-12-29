/* switches: /AM /G2s /Oxs; /AS /G2s /Ox; /AL /G3s /Oxs; /AM /G3s /Os; /AM /G0s /Ox */
/* long long (not Microsoft C 8's): what machine code multiplies and divides by, as a decompiler writes it. It is worked out in 4 bytes. */
typedef unsigned long long U8; typedef long long I8;
unsigned results[60]; int n; void put(unsigned v) { results[n++] = v; } void both(unsigned long v) { put((unsigned)v); put((unsigned)(v >> 16)); }
unsigned rate = 13; U8 kept; I8 less;
unsigned long scaled(unsigned long a) { U8 x; x = ((U8)a * 0xc & 0xffffffff) / 10; both((unsigned long)(x >> 0x10)); return (unsigned long)x; }
unsigned of_words(unsigned a, unsigned b, unsigned c) { return (unsigned)(((U8)a * (U8)b & 0xffffffff) / (U8)c); }
unsigned long products(unsigned a, unsigned b) { return (unsigned long)((U8)a * b / 7 + (U8)a * b % 7); }
void _far start(void) {
    unsigned long a = 0x89ABCDEFUL; int s = -2; U8 t;
    both(scaled(1000000UL)); both(scaled(a)); put(of_words(60000u, 50000u, 60001u)); both(products(65535u, 65535u)); put((unsigned)(1000 / (U8)rate));
    kept = a; both((unsigned long)kept); both((unsigned long)(kept >> 32)); kept = (kept << 12) | 5; both((unsigned long)kept); both((unsigned long)(kept >> 32));
    less = s; both((unsigned long)less); both((unsigned long)(less >> 32)); less = (I8)(less >> 4); both((unsigned long)(less >> 32));
    t = kept >> 8; both((unsigned long)t); both((unsigned long)(t >> 40)); kept = kept & ((U8)0xFF << 32 | 0xFF); both((unsigned long)(kept >> 32)); both((unsigned long)kept);
    put(((U8)rate & 0xF) == 13); put((U8)a / 16 > 0x89ABCDEUL); both((unsigned long)((U8)a << 1)); both((unsigned long)-(I8)rate); both((unsigned long)~(U8)rate);
}
