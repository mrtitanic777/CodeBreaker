/* switches: /AM /G2s /Oxs; /AL /G0s /Ox; /AS /G2 /Oxs; /AS /G2s /Ox; /AMw /G2s /Oxs */
/* Functions that begin and end in ways of their own, and assembly among the C. */
unsigned results[80];
int n;
int g = 5; long gl = 100000L; char text[4] = "abc";
void put(unsigned v) { results[n++] = v; }
void putl(long v) { put((unsigned)v); put((unsigned)(v >> 16)); }
long _far _saveregs kept(long a, int b) { int t[4]; t[b] = b; gl += a; return gl + t[b]; }
int _near _saveregs near_kept(int a) { g += a; return g * 3; }
long _far _pascal _saveregs _loadds kept_too(int a, int b) { return (long)a * b + g; }
void _saveregs _far nothing(void) { g++; }
void _far _interrupt handler(void) { int i; for (i = 0; i < 3; i++) gl += i; g += (int)gl; }
void _far _interrupt _cdecl changes(unsigned es, unsigned ds, unsigned di, unsigned si, unsigned bp, unsigned sp, volatile unsigned bx, volatile unsigned dx, unsigned cx, volatile unsigned ax, unsigned ip, unsigned cs, volatile unsigned flags)
{ int k = g; ax = ax + k; dx = bx; flags |= 1; }
void (_far _interrupt *way)(void) = handler;
int in_registers(void) { int a, b, c; _asm { mov ax, 1000 
 mov bx, 7
 mov dx, 1
 pushf
 call far ptr changes
 sbb cx, cx
 mov a, ax
 mov b, dx
 mov c, cx } return a + b * 16 + (c & 1); }
struct two { int a, b; };
int _fastcall with_record(struct two r, int a, long b) { return r.a * r.b + a - (int)b; }
int by_assembly(int a, int b) { _asm mov ax, a
 _asm add ax, b
}
long long_by_assembly(int a) { _asm { mov ax, a
 cwd
 shl ax, 1
 rcl dx, 1 } }
int uses_si(int a, int b) { int i, t = 0; for (i = 0; i < a; i++) { _asm { push si
 mov si, i
 add si, b
 add t, si
 pop si } } return t + i; }
int takes_si(int *p, int count) { int sum = 0; while (count--) { int v = *p++; _asm mov di, v
 _asm mov si, 3
 _asm add di, si
 _asm mov v, di
 sum += v; } return sum; }
int names(void) { char c; long k; _asm { mov al, text + 1
 mov c, al
 mov bx, offset text
 mov ah, [bx+2]
 mov g, ax
 mov ax, word ptr gl
 mov word ptr k, ax
 mov ax, word ptr gl + 2
 mov word ptr k + 2, ax
 jmp short on
 mov c, 0
on: inc c } return c + (int)k; }
int _fastcall fast_assembly(int a, int b, int c) { int r; _asm { mov ax, a
 sub ax, b
 imul c
 mov r, ax } return r; }
int called(int a) { return a * 3; }
int calls(int a) { int r; _asm { push a
 call called
 add sp, 2
 mov r, ax } return r; }
void _far start(void)
{
    int v[3];
    putl(kept(7, 2)); put(near_kept(3)); putl(kept_too(300, -200)); nothing(); put(g);
    handler(); put(g); (*way)(); put(g); putl(gl); put(in_registers());
    { struct two t; t.a = 6; t.b = 7; put(with_record(t, 100, 30L)); }
    put(by_assembly(40, 2)); putl(long_by_assembly(-20000)); put(uses_si(5, 9)); v[0] = 1; v[1] = 20; v[2] = 300; put(takes_si(v, 3)); put(names()); put(g); put(fast_assembly(9, 4, -6)); put(calls(14));
}
