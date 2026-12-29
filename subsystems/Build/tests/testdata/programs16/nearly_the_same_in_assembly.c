/* switches: /AM /G2s /Ox; /AL /G2s /Oxs; /AS /G3s /Ox; /AM /G2s /Od */
/* Branches that end in inline assembly which is nearly the same: its bytes, or only the variable it names, are others. */
unsigned a = 40, b = 7;
unsigned results[24] = { 1 };

void other_bytes(int k) {
    if (k > 3) {
        _asm mov ax,5
        _asm add a,ax
    } else {
        _asm mov ax,5
        _asm sub a,ax
    }
}
void other_variable(int k) {
    if (k > 3) {
        _asm inc a
    } else {
        _asm inc b
    }
}
int the_same(int k) {
    if (k > 3) {
        b += 2;
        _asm add a,3
    } else {
        b += 5;
        _asm add a,3
    }
    return k;
}

void _far start(void) {
    other_bytes(5);
    results[0] = a;
    other_bytes(1);
    other_bytes(1);
    results[1] = a;
    other_variable(4);
    other_variable(4);
    other_variable(2);
    results[2] = a;
    results[3] = b;
    results[4] = the_same(4) + the_same(1);
    results[5] = a;
    results[6] = b;
}
