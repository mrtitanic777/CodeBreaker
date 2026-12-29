/* switches: /AS /G2s; /AC /G3s /Ox; /AM /G2s; /AL /G2s /Oxs; /AC /G2s /Oxs */
// Objects and values made before the program begins: the compiler leaves far pointers to functions in the segment XIFU, which the library calls.
extern "C" unsigned results[8];
unsigned results[8];
static int n;
struct T { int k; T(int j); ~T(); };
T::T(int j) : k(j + n) { n += 3; }
T::~T() { n--; }
int two() { return n * 2; }
T first(10);
static T second(20);
int third = two();
int& fourth = third;
typedef void (_cdecl _far *Init)(void);
extern "C" int _far _cdecl _fatexit(Init) { return 0; }
static Init _based(_segname("XIFU")) marker[1] = { 0 };
static unsigned segment_of(Init f) { return (unsigned)((unsigned long)f >> 16); }
extern "C" void _far start(void)
{
    // (they stand before the marker or behind it, and are of this module's code)
    Init _far* p = (Init _far*)marker;
    const unsigned here = segment_of((Init)start);
    int from = 0;
    while (segment_of(p[from - 1]) == here) from--;
    while (from < 0) (*p[from++])();
    while (segment_of(p[++from]) == here) (*p[from])();
    results[0] = first.k; results[1] = second.k; results[2] = third; results[3] = fourth; results[4] = n; results[5] = 77;
}
