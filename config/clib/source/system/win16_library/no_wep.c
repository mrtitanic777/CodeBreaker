/* WEP: a library has nothing to do at its end but what the C library does */

int __far __pascal _WEP(int why) {
    (void)why;
    return 1;
}
