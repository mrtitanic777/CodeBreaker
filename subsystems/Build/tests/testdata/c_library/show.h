/* show.h -- output for the tests of what printf itself stands on: one _write for each piece. */
int _write(int file, const void *from, unsigned count);     /* (not by io.h, which declares the older names, too) */

static void text(const char *t) {
    unsigned n = 0;
    while (t[n] != 0) ++n;
    if (n != 0) _write(1, t, n);
}

static void number(long v) {
    char digits[13];
    int at = sizeof(digits);
    unsigned long left = v < 0 ? 0UL - (unsigned long)v : (unsigned long)v;
    digits[--at] = 0;
    do digits[--at] = (char)('0' + left % 10); while ((left /= 10) != 0);
    if (v < 0) digits[--at] = '-';
    digits[--at] = ' ';
    text(digits + at);
}

/* The bytes of a text or block, those that do not print as numbers. */
static void bytes(const void *from, unsigned count) {
    const unsigned char *p = from;
    char c[2] = {0, 0};
    text(" [");
    for (; count > 0; --count, ++p) {
        c[0] = (char)*p;
        if (*p >= ' ' && *p < 127) text(c);
        else {
            text("<");
            number(*p);
            text(">");
        }
    }
    text("]");
}
static void line(void) { text("\n"); }
