/* switches: /AS /G2s; /AM /G2s /Oxs; /AL /G2s /Oxs; /AC /G3s /Ox */
// Unions and structs without a name, in each other, whose members are the class's own: given values by a constructor,
// reached by pointers to members, copied. And addresses that stand for numbers in lists.
extern "C" unsigned results[40];
unsigned results[40];
static unsigned at;
static void put(long v) { results[at++] = (unsigned)v; results[at++] = (unsigned)(v >> 16); }

struct Value {
    int kind;
    union {
        long whole;
        struct { int low; union { int high; unsigned char bytes[2]; }; };
    };
    int behind;
    Value(int k, long v) : kind(k), whole(v), behind(7) {}
    Value(int a, int b, int c) : kind(a), low(b), high(c), behind(8) {}
    int sum() const { return low + high; }
    int* place() { return &high; }
};
struct Bits { int before; union { unsigned all; struct { unsigned day : 5, month : 4, year : 7; }; }; Bits(unsigned d) : all(d), before(1) {} };
struct Row { unsigned id; unsigned near_place; };
unsigned __near counter = 5;
static const Row rows[] = { { 1, &counter }, { 2, 3 } };

extern "C" void _far start(void)
{
    Value a(1, 0x20003L), b(2, 30, 40);
    put(a.sum()); put(a.behind); put(b.whole); put(b.sum() + b.kind + b.behind);
    int Value::*m = &Value::high;
    b.*m = 0x102;
    put(b.bytes[0] * 10 + b.bytes[1]); put((char*)b.place() - (char*)&b);
    Value c = b;
    put(c.whole); put(sizeof(Value));
    Bits d((12 << 9) + (3 << 5) + 21);
    put(d.day); put(d.month); put(d.year); put(d.before);
    put(*(unsigned __near*)rows[0].near_place + rows[1].near_place);
}
extern "C" int _cdecl main() { return 0; }   // (the library's beginning asks for it; it is not run)
