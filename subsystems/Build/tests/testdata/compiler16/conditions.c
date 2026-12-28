/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs; /AM /G3s /Oxs */
/* Comparisons, truth values, branches and switches. */
int is_equal(int a, int b) { return a == b; }
int is_not_equal(int a, int b) { return a != b; }
int is_less(int a, int b) { return a < b; }
int is_less_unsigned(unsigned a, unsigned b) { return a < b; }
int is_greater_or_equal(int a, int b) { return a >= b; }
int is_zero(int a) { return a == 0; }
int is_not_zero(int a) { return a != 0; }
int not(int a) { return !a; }
int is_five(int a) { return a == 5; }
int is_negative(int a) { return a < 0; }
int choose_constants(int a) { return a ? 5 : 9; }
int choose_values(int a, int b, int c) { return a ? b : c; }
int choose_or_zero(int a, int b) { return a ? b : 0; }
int and_values(int a, int b) { return a && b; }
int or_values(int a, int b) { return a || b; }
int all_three(int a, int b, int c) { return a && b && c; }
int in_range(int a, int low, int high) { return a >= low && a <= high; }
int bit_is_set(int a) { return (a & 0x10) != 0; }
int high_bit_is_set(int a) { return (a & 0x8000) != 0; }
int if_bit(int a, int b) { if (a & 4) b += 3; return b; }
int if_high_bit(int a, int b) { if (a & 0x400) b += 3; return b; }
int unsigned_is_minus_one(unsigned a) { if (a == (unsigned)-1) return 3; return 4; }
int unsigned_above_minus_one(unsigned a) { if (a > 0xfffe) return 3; return 4; }
int first_match(int a) { if (a == 1) return 10; if (a == 2) return 20; if (a == 3) return 30; return 0; }
int nested(int a, int b) { if (a > 0) { if (b > 0) return 1; else return 2; } return 3; }
int sign(int a) { if (a < 0) return -1; if (a > 0) return 1; return 0; }
int small_switch(int a) { switch (a) { case 1: return 5; case 2: return 8; case 7: return 2; } return 0; }
int table_switch(int a) {
    switch (a) {
    case 0: return 5;
    case 1: return 8;
    case 2: return 2;
    case 3: return 17;
    case 4: return 31;
    case 5: return 6;
    case 6: return 91;
    }
    return 0;
}
int sparse_switch(int a) {
    switch (a) {
    case 1: return 5;
    case 15: return 8;
    case 256: return 2;
    case 273: return 17;
    case 700: return 31;
    case 1024: return 6;
    default: return 91;
    }
}
int shared_switch(int a, int b) {
    switch (a) {
    case 2: b += 1;
    case 3: b += 2; break;
    case 4:
    case 5: b = 0; break;
    default: b = -1;
    }
    return b;
}
int char_test(char *p) { if (*p == 'x') return 1; return 0; }
int char_range(unsigned char c) { if (c >= 0x81 && c <= 0x9f) return 1; return 0; }
