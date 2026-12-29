/* switches: /AS /G2s /Oxs; /AM /G0s /Ox; /AL /G2s /Od; /AMw /G2s /Oxs; /AM /G2s /Ox /Gy */
/* #pragma aux with floating arguments in registers, floating and record results, and sets that serve several arguments. (Microsoft C 8 does not know it, and gives the same.) */
typedef struct { int a; } one;
typedef struct { int a, b; } two;
typedef struct { int a, b, c; } three;
#pragma aux halved "_*" parm caller [dx ax] value [8087] modify [cx];
#pragma aux summed "_*" parm routine [ax bx cx dx];
#pragma aux pushed "_*" parm caller [] modify [bx];
#pragma aux scaled "_*" parm routine [cx bx] [ax] value [8087];
#pragma aux made_one "_*" parm caller [bx] value [cx];
#pragma aux made_two "_*" parm caller [ax] [dx] value [bx cx];
#pragma aux made_three "_*" parm caller [ax dx bx];
#pragma aux made_three_pushed "_*" parm routine [];
#pragma aux made_three_pascal "_*" parm routine [ax] [dx] [bx];
#pragma aux several "_*" parm caller [ax bx cx dx];
typedef int _near lettered(char, char, char, char);
#pragma aux lettered parm caller [ax cx];
#pragma aux letters "_*" parm caller [ax cx];
unsigned results[34];
int n;
float quarter = 0.25f;
double most = 1234.5;
float _near halved(float v) { return v / 2; }
double _near summed(double v) { return v + most; }
double _near pushed(double v, float w) { return v * w; }
float _near scaled(float v, int by) { return v * by; }
one _near made_one(int a) { one r; r.a = a + 1; return r; }
two _near made_two(int a, int b) { two r; r.a = b; r.b = a; return r; }
three _near made_three(int a, int b, int c) { three r; r.a = c; r.b = a; r.c = b; return r; }
three _near made_three_pushed(int a, int b, int c) { three r; r.a = c - 1; r.b = a - 1; r.c = b - 1; return r; }
three _near _pascal made_three_pascal(int a, int b, int c, int d) { three r; r.a = c - d; r.b = a - d; r.c = b - d; return r; }
long _near several(int a, long b, int c) { return a * 1000L + b * 10 + c; }
int _near letters(char a, char b, char c, char d) { return a * 512 + b * 64 + c * 8 + d; }
lettered *through = letters;
void put(double v) { long l = (long)(v * 1000); results[n++] = (unsigned)l; results[n++] = (unsigned)(l >> 16); }
void _far start(void)
{
    one x; two y; three z;
    long l;
    float f = 17.5f;
    put(halved(quarter)); put(halved(f) + halved(f + 1)); put(summed(f)); put(pushed(most, quarter)); put(scaled(f, -3)); put(summed(halved(scaled(f, 4))));
    x = made_one(41); results[n++] = x.a; results[n++] = made_one(x.a).a;
    y = made_two(3, 4); results[n++] = y.a; results[n++] = y.b;
    z = made_three(5, 6, 7); results[n++] = z.a; results[n++] = z.b; results[n++] = z.c;
    z = made_three_pushed(z.a, z.b, z.c); results[n++] = z.a; results[n++] = z.b; results[n++] = z.c;
    z = made_three_pascal(z.a, z.b, z.c, 100); results[n++] = z.a; results[n++] = z.b; results[n++] = z.c;
    z = made_three_pascal(1, 2, 3, 4); results[n++] = z.c;
    l = several(3, 70000L, 5); results[n++] = (unsigned)l; results[n++] = (unsigned)(l >> 16);
    results[n++] = letters(1, 2, 3, 4); results[n++] = through(4, 3, 2, 1);
}
