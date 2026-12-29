/* switches: /AS /G2s; /AM /G2s /Ox; /AC /G3s /Ox; /AL /G2s /Oxs; /AM /G2s /Od */
// The objects of a file are made in the order of the source, though the library goes through its table from the end.
extern "C" unsigned results[16];
unsigned results[16];
static int n;
int noted(int k) { results[n++] = k; return k; }
struct T { int k; T(int j) : k(j) { noted(j); } };
T first(1);
int second = noted(2);
static T third(second + 1);
T many[2] = { 4, 5 };
T& sixth = many[1];
int seventh = noted(sixth.k + 2);
typedef void (_cdecl _far *Init)(void);
static Init _based(_segname("XIFU")) marker[1] = { 0 };
static unsigned segment_of(Init f) { return (unsigned)((unsigned long)f >> 16); }
extern "C" void _far start(void)
{
    // (the entries before the marker and behind it that are of this module's code, the last one first)
    Init _far* const p = (Init _far*)marker;
    const unsigned here = segment_of((Init)start);
    int to = 0;
    while (segment_of(p[to + 1]) == here) to++;
    while (to > 0) (*p[to--])();
    while (segment_of(p[--to]) == here) (*p[to])();
    noted(third.k + seventh);
}
