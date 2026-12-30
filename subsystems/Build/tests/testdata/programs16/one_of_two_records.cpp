/* switches: /AM /G2s /Oxs; /AS /G2s /Od; /AL /G2s /Oxs; /AC /G3s /Ox */
// One of two records is chosen, of which one came back in a static place and the other where a pointer said. (With a stack that is not in the data segment Visual C++ 1.52c
// itself reads the chosen one from the wrong segment: no switches for that here.)
extern "C" unsigned _cdecl results[8];
unsigned _cdecl results[8];
int at = 0;
void put(unsigned n) { results[at++] = n; }

struct Three { int a, b, c; };
Three three = { 1, 2, 3 };
extern "C" Three _cdecl three_of(int x) { three.b = x; return three; }
Three of_cpp(int x) { Three t; t.a = x; t.b = t.c = 1; return t; }
Three deep(int x) { return x ? deep(x - 1) : three_of(50); }

extern "C" void _far _cdecl start(void)
{
    put((at ? three_of(5) : of_cpp(5)).b);
    put((at ? three_of(5) : of_cpp(5)).b);
    put(deep(3).b);
    put(deep(0).a);
}
