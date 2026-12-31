/* _lib_scan _lib_scan_text: what scanf and its kin do */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "format.h"

struct source {
    FILE *stream;
    int read;                           /* so many characters */
    int left;                           /* of a width */
};

static int next(struct source *s) {
    const int c = _lib_get(s->stream);
    ++s->read;
    return c;
}
static void back(struct source *s, int c) {
    --s->read;
    _lib_unget(c, s->stream);
}
/* The next one of a value, no more than its width; EOF then, too. */
static int next_of_value(struct source *s) {
    if (s->left == 0) {
        ++s->read;                      /* (so that `back` counts right) */
        return EOF;
    }
    --s->left;
    return next(s);
}
static int is_space(int c) { return _isctype(c, _SPACE); }
static int behind_blanks(struct source *s) {
    int c;
    do c = next(s); while (is_space(c));
    return c;
}

/* 64 bits, two halves. */
struct whole {
    unsigned long low, high;
};
static void add_digit(struct whole *w, unsigned base, unsigned digit) {
    unsigned long part[4], carry = digit;
    int i;
    part[0] = w->low & 0xffff;
    part[1] = w->low >> 16;
    part[2] = w->high & 0xffff;
    part[3] = w->high >> 16;
    for (i = 0; i < 4; ++i) {
        carry += part[i] * base;
        part[i] = carry & 0xffff;
        carry >>= 16;
    }
    w->low = part[1] << 16 | part[0];
    w->high = part[3] << 16 | part[2];
}

/* A whole number; 0: there is none. */
static int scan_whole(struct source *s, unsigned base, struct whole *w) {
    int c = next_of_value(s), is_negative = 0, any = 0;
    w->low = w->high = 0;
    if (c == '-' || c == '+') {
        is_negative = c == '-';
        c = next_of_value(s);
    }
    if (c == '0' && (base == 16 || base == 0)) {
        any = 1;
        c = next_of_value(s);
        if (c == 'x' || c == 'X') {
            base = 16;
            c = next_of_value(s);
            any = 0;                    /* (0x alone is none) */
        } else if (base == 0) {
            base = 8;
        }
    }
    if (base == 0) base = 10;
    for (;; c = next_of_value(s)) {
        const unsigned digit = _isctype(c, _DIGIT) ? c - '0' : _isctype(c, _HEX) ? (c | 0x20) - 'a' + 10 : 99;
        if (digit >= base) break;
        any = 1;
        add_digit(w, base, digit);
    }
    back(s, c);
    if (is_negative) {
        w->low = 0 - w->low;
        w->high = ~w->high + (w->low == 0);
    }
    return any;
}

#define MOST_DIGITS 350
#define MOST_EXPONENT 100000000L
/* A number with a point; 0: there is none. The first digits that are not 0 are kept, as a whole number, and `power` says by which power of ten; of all
   others it only counts whether one is not 0. */
static int scan_double(struct source *s, double *value) {
    LARGE char text[1 + MOST_DIGITS + 1 + 12 + 1];                    /* sign, digits, one for the others, exponent */
    const char *end;
    long power = 0, exponent = 0;
    int c = next_of_value(s), n = 0, digits = 0, any = 0, behind_point = 0, has_more = 0, is_negative = 0, range, i;
    if (c == '-' || c == '+') {
        if (c == '-') text[n++] = '-';
        c = next_of_value(s);
    }
    for (;; c = next_of_value(s)) {
        if (c == '.' && !behind_point) {
            behind_point = 1;
            continue;
        }
        if (!_isctype(c, _DIGIT)) break;
        any = 1;
        if (digits == MOST_DIGITS) {
            has_more |= c != '0';
            power += !behind_point;
        } else {
            if (digits > 0 || c != '0') {
                text[n++] = (char)c;
                ++digits;
            }
            power -= behind_point;
        }
    }
    if (any && (c == 'e' || c == 'E')) {
        c = next_of_value(s);
        if (c == '-' || c == '+') {
            is_negative = c == '-';
            c = next_of_value(s);
        }
        for (; _isctype(c, _DIGIT); c = next_of_value(s))
            if (exponent < MOST_EXPONENT) exponent = exponent * 10 + (c - '0');
    }
    back(s, c);
    if (!any) return 0;
    if (_lib_scan_double == 0) _amsg_exit(2);
    if (digits == 0) text[n++] = '0';
    if (has_more) {
        text[n++] = '1';
        --power;
    }
    power += is_negative ? -exponent : exponent;
    text[n++] = 'e';
    if (power < 0) {
        text[n++] = '-';
        power = -power;
    }
    for (i = 10; i-- > 0; power /= 10) text[n + i] = (char)('0' + power % 10);
    text[n + 10] = 0;
    *value = (*_lib_scan_double)(text, &end, &range);
    return 1;
}

/* The characters between [ and ], a bit each; the format goes on behind the ]. */
static const char *read_set(const char *format, unsigned char set[32]) {
    unsigned char all = 0;
    int first = 1, before = 0, i;
    memset(set, 0, 32);
    if (*format == '^') {
        all = 0xff;
        ++format;
    }
    for (; *format != 0 && (*format != ']' || first); ++format, first = 0) {
        int from = (unsigned char)*format, to = from;
        if (from == '-' && before != 0 && format[1] != 0 && format[1] != ']') {
            to = (unsigned char)*++format;
            from = before;
            if (from > to) {
                from = to;
                to = before;
            }
            before = 0;
        } else {
            before = from;
        }
        for (; from <= to; ++from) set[from >> 3] |= (unsigned char)(1 << (from & 7));
    }
    for (i = 0; i < 32; ++i) set[i] ^= all;
    return format;
}

#ifdef _LIB_16
#define IS_FAR(size, distance) (DISTANCE_BY_SIZE(size, distance) == 'F' || (DISTANCE_BY_SIZE(size, distance) == 0 && sizeof(void *) == 4))
#endif

static int scan(struct source *s, const char *format, va_list more) {
    int stored = 0, c, any = 0;         /* any: a value was there, stored or not */
    for (; *format != 0; ++format) {
        int is_stored = 1, width = -1, is_wide, i;
        char size = 0, distance = 0;
        unsigned char set[32];
        struct whole w;
        double value;
        if (is_space((unsigned char)*format)) {
            back(s, behind_blanks(s));
            continue;
        }
        if (*format != '%' || format[1] == '%') {
            if (*format == '%') {
                ++format;
                c = behind_blanks(s);
            } else {
                c = next(s);
            }
            if (c == (unsigned char)*format) continue;
            back(s, c);
            return c == EOF && !any ? EOF : stored;
        }
        ++format;
        for (;; ++format) {
            if (*format == '*') is_stored = 0;
            else if (_isctype((unsigned char)*format, _DIGIT)) width = (width < 0 ? 0 : width) * 10 + (*format - '0');
            else if (*format == 'h' || *format == 'l' || *format == 'L') size = *format;
            else if (*format == 'I' && format[1] == '6' && format[2] == '4') {
                size = '6';
                format += 2;
            } else if (*format == 'N' || *format == 'F') distance = *format;
            else break;
        }
        if (*format == 0) break;
        if (*format == 'n') {
            if (is_stored) {
                if (size == 'h') *(short _LIB_FAR *)_lib_pointer(&more, distance) = (short)s->read;
                else if (size == 'l') *(long _LIB_FAR *)_lib_pointer(&more, distance) = s->read;
                else *(int _LIB_FAR *)_lib_pointer(&more, distance) = s->read;
            }
            continue;
        }
        c = *format == 'c' || *format == 'C' || *format == '[' ? next(s) : behind_blanks(s);
        back(s, c);
        if (c == EOF) return any ? stored : EOF;
        s->left = width <= 0 ? -1 : width;
        switch (*format) {
        case 'd': case 'u': case 'i': case 'o': case 'x': case 'X': case 'p':
            if (!scan_whole(s, *format == 'i' ? 0 : *format == 'o' ? 8 : *format == 'd' || *format == 'u' ? 10 : 16, &w)) return stored;
#ifdef _LIB_16
            if (*format == 'p' && IS_FAR(size, distance)) {     /* 1234:ABCD */
                const unsigned segment = (unsigned)w.low;
                c = next(s);
                if (c != ':') {
                    back(s, c);
                    return stored;
                }
                s->left = 4;
                if (!scan_whole(s, 16, &w)) return stored;
                w.low = (unsigned long)segment << 16 | (unsigned)w.low;
            }
#endif
            if (is_stored) {
                if (size == '6') *(struct whole _LIB_FAR *)_lib_pointer(&more, distance) = w;
                else if (*format == 'p') {
#ifdef _LIB_16
                    if (IS_FAR(size, distance)) *(unsigned long _LIB_FAR *)_lib_pointer(&more, 0) = w.low;
                    else *(unsigned _LIB_FAR *)_lib_pointer(&more, 0) = (unsigned)w.low;
#else
                    *va_arg(more, void **) = (void *)w.low;
#endif
                }
                else if (size == 'l') *(unsigned long _LIB_FAR *)_lib_pointer(&more, distance) = w.low;
                else if (size == 'h') *(unsigned short _LIB_FAR *)_lib_pointer(&more, distance) = (unsigned short)w.low;
                else *(unsigned _LIB_FAR *)_lib_pointer(&more, distance) = (unsigned)w.low;
            }
            break;
        case 'e': case 'E': case 'f': case 'g': case 'G':
            if (!scan_double(s, &value)) return stored;
            if (is_stored) {
                if (size == 'l') *(double _LIB_FAR *)_lib_pointer(&more, distance) = value;
                else if (size == 'L') *(long double _LIB_FAR *)_lib_pointer(&more, distance) = value;
                else *(float _LIB_FAR *)_lib_pointer(&more, distance) = (float)value;
            }
            break;
        case 'c': case 'C': case 's': case 'S': case '[': {
            char _LIB_FAR *to = 0;
            is_wide = (*format == 'C' || *format == 'S') ? size != 'h' : MAY_BE_WIDE && size == 'l';
            if (*format == '[') {
                format = read_set(format + 1, set);
                if (*format == 0) return stored;
            } else if (*format == 's' || *format == 'S') {
                for (i = 0; i < 32; ++i) set[i] = 0xff;
                for (i = 0; i < 256; ++i)
                    if (is_space(i)) set[i >> 3] &= (unsigned char)~(1 << (i & 7));
            } else {
                for (i = 0; i < 32; ++i) set[i] = 0xff;
                if (width < 0) s->left = 1;
            }
            if (is_stored) to = _lib_pointer(&more, DISTANCE_BY_SIZE(size, distance));
            for (i = 0;; ++i) {
                c = next_of_value(s);
                if (c == EOF || !(set[c >> 3] & 1 << (c & 7))) break;
                if (!is_stored) continue;
                if (is_wide) ((wchar_t _LIB_FAR *)to)[i] = (wchar_t)c;
                else to[i] = (char)c;
            }
            back(s, c);
            if (i == 0) return stored;
            if (is_stored && (*format | 0x20) != 'c') {
                if (is_wide) ((wchar_t _LIB_FAR *)to)[i] = 0;
                else to[i] = 0;
            }
            break;
        }
        default:
            return stored;
        }
        any = 1;
        stored += is_stored;
    }
    return stored;
}

int __cdecl _lib_scan(FILE *stream, const char *format, va_list more) {
    struct source s;
    int stored;
    s.stream = stream;
    s.read = 0;
    s.left = -1;
    _lib_hold(stream);
    stored = scan(&s, format, more);
    _lib_let_go(stream);
    return stored;
}

/* (the text is a stream that has all it will ever have) */
int __cdecl _lib_scan_text(const char *text, const char *format, va_list more) {
    FILE stream;
    memset(&stream, 0, sizeof(stream));
    stream._ptr = stream._base = (char *)text;
    stream._cnt = (int)strlen(text);
    stream._flag = _IOREAD | _IOSTRG;
    stream._file = -1;
    return _lib_scan(&stream, format, more);
}
