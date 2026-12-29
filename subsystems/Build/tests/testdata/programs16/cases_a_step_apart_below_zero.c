/* switches: /AM /G2sw /Ox; /AS /G2s /Os; /AM /G2s /Oxs; /AS /G0s /Ox; /AM /G2s /Od */
/* A table for negative values a step apart, and a few other values beside it. */
unsigned results[64] = { 1 }; int n = 0;
int _far sixteens(int x) {
    switch (x) {
    case -112: return 1; case -96: return 2; case -80: return 3; case -64: return 4; case -48: return 5; case -32: return 6; case -16: return 7;
    case 1: return 8; case 2: return 9; case 100: return 10;
    }
    return 0;
}
int _far across_zero(int x) {
    switch (x) {
    case -24: return 1; case -16: return 2; case -8: return 3; case 0: return 4; case 8: return 5; case 16: return 6; case 24: return 7; case 32: return 8;
    case 35: return 9; case 90: return 10;
    }
    return 0;
}
int _far not_negative(int x) {
    switch (x) {
    case 16: return 1; case 32: return 2; case 48: return 3; case 64: return 4; case 80: return 5; case 96: return 6; case 112: return 7;
    case 1: return 8; case 2: return 9; case 120: return 10;
    }
    return 0;
}
int _far no_sign(unsigned x) {
    switch (x) {
    case 0xFF90: return 1; case 0xFFA0: return 2; case 0xFFB0: return 3; case 0xFFC0: return 4; case 0xFFD0: return 5; case 0xFFE0: return 6; case 0xFFF0: return 7;
    case 1: return 8; case 2: return 9; case 100: return 10;
    }
    return 0;
}
int values[13] = { -112, -96, -80, -64, -48, -32, -16, 1, 2, 100, 0, 101, -17 };
void _far start(void) {
    int i;
    for (i = 0; i < 13; i++) { results[n++] = sixteens(values[i]); results[n++] = no_sign((unsigned)values[i]); }
    for (i = -32; i <= 40; i += 8) results[n++] = across_zero(i);
    results[n++] = across_zero(35); results[n++] = across_zero(90); results[n++] = across_zero(91);
    for (i = 0; i <= 128; i += 16) results[n++] = not_negative(i);
    results[n++] = not_negative(120); results[n++] = not_negative(2);
}
