/* Functions called in registers of all kinds. Microsoft's compiler does not know the pragma and calls them its own way: what they do is the same. */
unsigned results[40]; int n;
int mixed(int a, int b, int c, int d);
#pragma aux mixed parm routine [ax] [dx] [bx] modify [ax bx cx dx es]
long wide(long a, int b);
#pragma aux wide parm caller [dx ax] [cx] value [dx ax] modify [ax bx cx dx es]
int in_index(int a, int b);
#pragma aux in_index parm [si] [di] value [bx] modify [ax bx cx dx es]
char bytes(char a, char b);
#pragma aux bytes parm [ah] [cl] value [dl] modify [ax bx cx dx es]
int on_stack(int a, long b, int c);
#pragma aux on_stack parm routine [ax] modify [ax bx cx dx es]
typedef int by_pointer(int, int);
#pragma aux by_pointer parm [bx] [cx] value [dx] modify [ax bx cx dx es]
by_pointer apart;
by_pointer *table[2] = { apart, apart };
int own_name(int a);
#pragma aux own_name "other_*" parm [dx] value [ax] modify [ax bx cx dx es]

int mixed(int a, int b, int c, int d) { return a - b * 3 + (c ^ d); }
long wide(long a, int b) { long s = a; while (b--) s += a >> b; return s; }
int in_index(int a, int b) { int i, s = 0; for (i = 0; i < b; i++) s += a * i - b; return s; }
char bytes(char a, char b) { return (char)(a * 2 - b); }
int on_stack(int a, long b, int c) { return a + (int)(b >> 8) - c; }
int apart(int a, int b) { return a - b; }
int own_name(int a) { return a ? a + own_name(a - 1) : 0; }
void keep(long v) { results[n++] = (unsigned)v; results[n++] = (unsigned)(v >> 16); }

void _far start(void) {
    int i, k = 7; long l = 0x12345L;
    for (i = 0; i < 3; i++) {
        keep(mixed(i, k, i + k, mixed(k, i, 1, 2)));
        keep(wide(l - i, i + 1));
        keep(in_index(i + 2, k) + in_index(k, i));
        keep(bytes((char)i, (char)k));
        keep(on_stack(i, l * i, k) + table[i & 1](k, i));
        l += wide(k, 2); k += in_index(i, 3);
    }
    keep(own_name(20)); keep(k); keep(l);
}
