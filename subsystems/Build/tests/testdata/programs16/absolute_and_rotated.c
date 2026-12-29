/* switches: /AM /G2s /Oxs; /AM /G2s /Ox; /AS /G0s /Oxs; /AL /G2s /Oxs; /AS /G3s /Ox; /AMw /G2sw /Oxs */
/* abs, labs and the rotations, done where they are called. (_lrotr: longs_rotated_right.c) */
int _cdecl abs(int);
long _cdecl labs(long);
unsigned _cdecl _rotl(unsigned, int);
unsigned _cdecl _rotr(unsigned, int);
unsigned long _cdecl _lrotl(unsigned long, int);
#pragma intrinsic(abs, labs, _rotl, _rotr, _lrotl)
unsigned results[40];
int numbers[4] = {-5, 7, -32767, 0};
long longs[4] = {-5L, 70000L, -70000L, -65536L};
unsigned word = 0x8421;
unsigned long all = 0x80012345L;
int three = 3;
int next;
int get(void) { return numbers[next++ & 3]; }
int in_a_sum(int a, int b) { return abs(a - b) + abs(b) * 2; }
long of_longs(long a, long b) { return labs(a - b) - labs(b); }
int is_near(int a, int b) { return abs(a - b) < 5; }
unsigned both_ways(unsigned v, int by) { return _rotl(v, by) ^ _rotr(v, by + 1); }
unsigned by_numbers(unsigned v) { return _rotr(v, 8) + _rotl(v, 1) + _rotl(v, 4); }
unsigned long longs_by(unsigned long v, int by) { return _lrotl(v, by) + _lrotl(v, by + 7); }
unsigned long longs_by_numbers(unsigned long v) { return _lrotl(v, 16) ^ _lrotl(v, 1) ^ _lrotl(v, 5); }
void _far start(void) {
    int i, n = 0;
    long v;
    unsigned long u;
    for (i = 0; i < 4; i++) {
        results[n++] = abs(numbers[i]);
        v = labs(longs[i]);
        results[n++] = (unsigned)v;
        results[n++] = (unsigned)(v >> 16);
        results[n++] = _rotl(word, i * 5);
        u = _lrotl(all, i * 9);
        results[n++] = (unsigned)u;
        results[n++] = (unsigned)(u >> 16);
    }
    results[n++] = abs(get()) + abs(get()) + next;
    results[n++] = in_a_sum(3, -9);
    v = of_longs(-3L, 100000L);
    results[n++] = (unsigned)v;
    results[n++] = (unsigned)(v >> 16);
    results[n++] = is_near(4, 8) + is_near(8, 4) * 2 + is_near(-8, 4) * 4;
    results[n++] = both_ways(word, three);
    results[n++] = by_numbers(word);
    u = longs_by(all, three);
    results[n++] = (unsigned)u;
    results[n++] = (unsigned)(u >> 16);
    u = longs_by_numbers(all);
    results[n++] = (unsigned)u;
    results[n++] = (unsigned)(u >> 16);
    word = _rotl(word, three);
    all = _lrotl(all, 8);
    numbers[0] = abs(numbers[0]);
    longs[2] = labs(longs[2]);
    results[n++] = word;
    results[n++] = (unsigned)all;
    results[n++] = numbers[0];
    results[n++] = (unsigned)longs[2];
}
