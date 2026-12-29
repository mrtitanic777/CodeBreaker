/* _asm for 32 bits, among C (run beside today's compiler) */
int results[40]; int at;
struct inner { int d, e; }; struct rec { char a; short b; struct inner in_; int list[3]; };
enum { FIVE = 5 };
struct rec g; int table[4] = { 10, 20, 30, 40 }; char text[20] = "assembler"; double real = 2.25; static int hidden = 77;
void keep(int v) { results[at++] = v; }
int __cdecl twice(int n) { return n + n; }
int (__cdecl *through)(int) = twice;
int sum(int a, char b, short c) { __asm {
        mov eax, a
        movsx ecx, b
        add eax, ecx
        movsx edx, c
        sub eax, edx
    } }
int count(int n) {
    int steps = 0;
    __asm {
        mov eax, n
    again:
        cmp eax, 1
        jbe short done
        test eax, 1
        jz EVEN_
        lea eax, [eax+eax*2+1]
        jmp next
    even_: shr eax, 1
    next: inc steps
        jmp again
    done:
    }
    return steps;
}
int leaves(int n) {
    __asm cmp n, 10
    __asm jg big
    n += 100;
    __asm { mov ecx, 3
    more: inc n
          loop more }
    return n;
big:
    n = -n;
    __asm neg n
    if (n > 15) __asm mov n, 15
    return n;
}
__declspec(naked) int __cdecl bare(int a, int b) { __asm {
        push ebp
        mov ebp, esp
        mov eax, a
        imul eax, b
        pop ebp
        ret
    } }
int fields(struct rec *p) {
    int r;
    __asm {
        mov ebx, p
        mov [ebx].a, 7
        mov [ebx].b, -3
        mov [ebx]g.in_.e, 1234h
        mov eax, FIVE*4 + TYPE table
        mov [ebx].list[8], eax
        movsx esi, g.b
        add esi, g.in_.e
        mov r, esi
    }
    return r;
}
int length(char *s) { __asm {
        mov edi, s
        xor eax, eax
        mov ecx, -1
        cld
        repne scasb
        not ecx
        lea eax, [ecx-1]
    } }
int guarded(int *p) {
    int r = 1;
    __try { __asm { mov eax, p
                    mov eax, [eax]
                    mov r, eax } }
    __except (1) { __asm mov r, 0BADh }
    return r;
}
int kept(int a) { int b = a * 3, c = a - 1; __asm { mov ebx, 1
        mov esi, 2
        mov edi, 3 } return a + b * c; }
void start(void) {
    int i, x = 6, big[3]; short word_ = 9; double d; float f = 1.5f; __int64 l = 0x100000002i64;
    keep(sum(1000, -5, 300)); keep(count(27)); keep(leaves(4)); keep(leaves(12)); keep(leaves(200)); keep(bare(12, -7));
    keep(fields(&g)); keep(g.a); keep(g.b); keep(g.list[2]); keep(length(text)); keep(guarded(table)); keep(guarded(0));
    for (i = 0; i < 3; i++) { __asm { mov ecx, i
        mov eax, table[ecx*4+4]
        add eax, hidden
        mov big[ecx*4], eax } }
    keep(big[0]); keep(big[2]); x = 6;
    __asm { push x
        call twice
        add esp, 4
        mov x, eax
        push x
        call through
        add esp, 4
        push eax
        call dword ptr [through]
        pop ecx
        add x, eax }
    keep(x);
    __asm { fld real
        fadd f
        fild word_
        fmulp st(1), st
        fsqrt
        fstp d
        fild qword ptr l
        fistp x }
    keep((int)(d * 1000));
    __asm { mov eax, dword ptr l+4
        shl eax, 4
        or al, byte ptr l
        bswap eax
        rol eax, 8
        mov x, eax
        mov eax, offset table
        mov eax, [eax+4]
        xchg eax, x
        push eax
        push ds
        pop ecx
        pop ebx
        sete cl
        mov byte ptr word_, bl }
    keep(x); keep(word_); keep(kept(5));
    __asm { lea edi, big
        mov eax, 'AB'
        mov ecx, 3
        rep stosd
        mov eax, fs:[18h]
        cmp eax, fs:[18h]
        setne byte ptr big }
    keep(big[0]); keep(big[2]);
}
