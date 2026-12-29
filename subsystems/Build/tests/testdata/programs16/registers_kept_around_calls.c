/* switches: /AS /G2s /Ox; /AS /G2s /Os; /AS /G2s /Os /Oh; /AM /G2s /Os /Oh; /AM /G2s /Ox; /AS /G2s /Od */
/* A function that keeps CX, DX and BX for its caller (#pragma aux) and calls others that leave their arguments on the stack.
   (Visual C++ 1.52c does not know the pragma: the results are what it says.) */
unsigned results[24] = { 1 }; int n = 0;
int seen, two;
void g(int a, int b) { seen += a; two += b; }
void fill(int *p) { *p = 9; }
#pragma aux one modify exact [ax];
void one(int a) { fill(&seen); g(a, 7); }
#pragma aux with_a_local modify exact [ax];
void with_a_local(int a) { int v; fill(&v); g(a, v); }
#pragma aux with_a_test modify exact [ax];
void with_a_test(int a) { if (a > 5) { g(a, 1); return; } g(a, 2); g(1, a); }
#pragma aux with_si modify exact [ax];
void with_si(int a) { int i; for (i = 0; i < 3; i++) g(i, a); g(a, i); }
unsigned c, d, b;
void put(void) { results[n++] = seen; results[n++] = two; results[n++] = c; results[n++] = d; results[n++] = b; }
void _far start(void) {
    _asm {
        mov cx, 111h
        mov dx, 222h
        mov bx, 333h
        mov ax, 5
        push ax
        call one
        add sp, 2
        mov c, cx
        mov d, dx
        mov b, bx
    }
    put();
    _asm {
        mov cx, 112h
        mov dx, 223h
        mov bx, 334h
        mov ax, 6
        push ax
        call with_a_local
        add sp, 2
        mov c, cx
        mov d, dx
        mov b, bx
    }
    put();
    _asm {
        mov cx, 113h
        mov dx, 224h
        mov bx, 335h
        mov ax, 4
        push ax
        call with_a_test
        add sp, 2
        mov c, cx
        mov d, dx
        mov b, bx
    }
    put();
    _asm {
        mov cx, 114h
        mov dx, 225h
        mov bx, 336h
        mov ax, 8
        push ax
        call with_si
        add sp, 2
        mov c, cx
        mov d, dx
        mov b, bx
    }
    put();
}
