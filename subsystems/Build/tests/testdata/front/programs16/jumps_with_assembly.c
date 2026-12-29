/* switches: /AM /G2s /Oxs; /AS /G0 /Ox; /AL /G2s /Od; /AS /G3s /Oxs; /AMw /G2s /Ox */
/* Jumps from _asm to the C around it, and from there into _asm. */
unsigned results[20];
int g;
int out_of(int a, int b)
{
    int r = 1;
    _asm {
        mov ax, a
        cmp ax, b
        jl smaller
        je same
    }
    r = 2;
    goto done;
smaller:
    r = 3;
    goto done;
same:
    r = 4;
done:
    return r * 10 + a;
}
int into(int n)
{
    register int i;
    int sum = 0;
    for (i = 0; i < n; i++) {
        if (i == 3) goto twice;
        sum += i;
        continue;
        _asm {
            nop
    twice:  mov ax, i
            add ax, ax
            add sum, ax
        }
        g++;
    }
    return sum;
}
int between(int n)
{
    int count = 0;
    int k = 7;
    _asm {
        mov cx, n
again:  jcxz enough
        inc count
        dec cx
    }
    _asm mov si, 9
    k += 2;
    _asm mov cx, n
    _asm sub cx, count
    _asm jmp again
enough:
    return count * 100 + k;
}
int by_loop(char *p, int n)
{
    int sum = 0;
    while (n--) {
        char c = *p++;
        _asm {
            cmp c, 0
            je past
            mov al, c
            cbw
            add sum, ax
        }
        sum += 100;
past:   ;
    }
    return sum;
}
void _far start(void)
{
    static char text[5] = { 1, 0, 2, 3, 0 };
    results[0] = out_of(1, 2); results[1] = out_of(5, 2); results[2] = out_of(2, 2);
    results[3] = into(3); results[4] = into(6); results[5] = g;
    results[6] = between(1); results[7] = between(3);
    results[8] = by_loop(text, 5);
}
