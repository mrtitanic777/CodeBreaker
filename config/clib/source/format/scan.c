/* _lib_scan_from: what scanf and its kin do */
#include <ctype.h>
#ifdef WIDE_TEXT
#include <errno.h>
#endif
#include <stdlib.h>
#include <string.h>
#include "format.h"
#include "whole.h"

struct source {
    reader next;
    returner back;
    void *from;                         /* (their last argument) */
    int read;                           /* so many characters */
    int left;                           /* of a width */
};

static int next(struct source *s) {
    const int c = (*s->next)(s->from);
    ++s->read;
    return c;
}
static void back(struct source *s, int c) {
    --s->read;
    (*s->back)(c, s->from);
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

#ifdef _LIB_16
static void add_digit(whole *w, unsigned base, unsigned digit) { *w = *w * base + digit; }
#else
static void add_digit(whole *w, unsigned base, unsigned digit) {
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
#endif

/* A whole number; 0: there is none. */
static int scan_whole(struct source *s, unsigned base, whole *w) {
    int c = next_of_value(s), is_negative = 0, any = 0;
    SET_WHOLE(*w, 0, 0);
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
    if (is_negative) NEGATE(*w);
    return any;
}

#define MOST_EXPONENT 100000000L
/* A number with a point, which goes where `more` says, if it is not null; 0: there is none. The first digits that are not 0 are kept, as a whole number, and `power` says by which power of ten; of all
   others it only counts whether one is not 0. */
static int scan_double(struct source *s, char size, char distance, va_list *more) {
#ifdef _LIB_16
    char *const text = _lib_scan_room;
#else
    char text[SCAN_ROOM];
#endif
    long power = 0, exponent = 0;
    int c = next_of_value(s), n = 0, digits = 0, any = 0, behind_point = 0, has_more = 0, is_negative = 0, i;
    if (_lib_scan_double == 0) _amsg_exit(2);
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
        if (digits == SCAN_DIGITS) {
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
    (*_lib_scan_double)(text, size, more == 0 ? 0 : _lib_pointer(more, distance));
    return 1;
}

/* Whether `c` is one of the characters from `set` to `end`: those between [ and ], without the ^. */
static int is_among(const character *set, const character *end, int c) {
    int before = 0;
    for (; set != end; ++set) {
        int from = CODE(*set), to = from;
        if (from == '-' && before != 0 && set + 1 != end) {
            to = CODE(*++set);
            from = before;
            if (from > to) {
                from = to;
                to = before;
            }
            before = 0;
        } else {
            before = from;
        }
        if (c >= from && c <= to) return 1;
    }
    return 0;
}

#ifdef _LIB_16
#define IS_FAR(size, distance) (DISTANCE_BY_SIZE(size, distance) == 'F' || sizeof(void *) == 4)
#endif

/* (in 16 bits a capital letter is as the small one, also %D, %I and %S) */
#ifdef _LIB_16
#define LETTER(c) ((char)((c) >= 'A' && (c) <= 'Z' ? (c) | 0x20 : (c)))
#elif defined(WIDE_TEXT)
#define LETTER(c) ((char)((c) < 0x80 ? (c) : 0))
#else
#define LETTER(c) (c)
#endif

/* Whether a text is stored in wide characters: as in format.c, but %lS is one also for the wide functions. */
#ifdef WIDE_TEXT
#define IS_WIDE(letter, size) ((letter) == 'C' || (letter) == 'S' ? (size) == 'l' : (size) != 'h')
#else
#define IS_WIDE(letter, size) ((letter) == 'C' || (letter) == 'S' ? (size) != 'h' : MAY_BE_WIDE && (size) == 'l')
#endif

static int scan(struct source *s, const character *format, va_list arguments) {
    int stored = 0, c, any = 0;         /* any: a value was there, stored or not */
    ADDRESSED va_list more;
    more = arguments;
    for (; *format != 0; ++format) {
        int is_stored = 1, width = -1, is_wide, i;
        char size = 0, distance = 0, letter;
        ADDRESSED whole w;
        if (is_space(CODE(*format))) {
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
            if (c == CODE(*format)) continue;
            back(s, c);
            return c == EOF && !any ? EOF : stored;
        }
        ++format;
        for (;; ++format) {
            if (*format == '*') is_stored = 0;
            else if (_isctype(CODE(*format), _DIGIT)) width = (width < 0 ? 0 : width) * 10 + (*format - '0');
            else if (*format == 'h' || *format == 'l' || *format == 'L') size = *format;
            else if (IS_I64(format)) {
                size = '6';
                format += 2;
            } else if (*format == 'N' || *format == 'F') distance = *format;
            else break;
        }
        if (*format == 0) break;
        letter = LETTER(*format);
        if (letter == 'n') {
            if (is_stored) {
                if (size == 'h') *(short _LIB_FAR *)_lib_pointer(&more, distance) = (short)s->read;
                else if (size == 'l') *(long _LIB_FAR *)_lib_pointer(&more, distance) = s->read;
                else *(int _LIB_FAR *)_lib_pointer(&more, distance) = s->read;
            }
            continue;
        }
        c = letter == 'c' || letter == 'C' || letter == '[' ? next(s) : behind_blanks(s);
        back(s, c);
        if (c == EOF) return any ? stored : EOF;
        s->left = width <= 0 ? -1 : width;
        switch (letter) {
        case 'd': case 'u': case 'i': case 'o': case 'x': case 'X': case 'p':
            if (!scan_whole(s, letter == 'i' ? 0 : letter == 'o' ? 8 : letter == 'd' || letter == 'u' ? 10 : 16, &w)) return stored;
#ifdef _LIB_16
            if (letter == 'p' && IS_FAR(size, distance)) {     /* 1234:ABCD */
                const unsigned segment = (unsigned)LOW(w);
                c = next(s);
                if (c != ':') {
                    back(s, c);
                    return stored;
                }
                s->left = 4;
                if (!scan_whole(s, 16, &w)) return stored;
                LOW(w) = (unsigned long)segment << 16 | (unsigned)LOW(w);
            }
#endif
            if (is_stored) {
                if (IS_64(size)) *(whole _LIB_FAR *)_lib_pointer(&more, distance) = w;
                else if (letter == 'p') {
#ifdef _LIB_16
                    if (IS_FAR(size, distance)) *(unsigned long _LIB_FAR *)_lib_pointer(&more, 0) = LOW(w);
                    else *(unsigned _LIB_FAR *)_lib_pointer(&more, 0) = (unsigned)LOW(w);
#else
                    *va_arg(more, void **) = (void *)LOW(w);
#endif
                }
                else if (size == 'l') *(unsigned long _LIB_FAR *)_lib_pointer(&more, distance) = LOW(w);
                else if (size == 'h') *(unsigned short _LIB_FAR *)_lib_pointer(&more, distance) = (unsigned short)LOW(w);
                else *(unsigned _LIB_FAR *)_lib_pointer(&more, distance) = (unsigned)LOW(w);
            }
            break;
        case 'e': case 'E': case 'f': case 'g': case 'G':
            if (!scan_double(s, size, distance, is_stored ? &more : 0)) return stored;
            break;
        case 'c': case 'C': case 's': case 'S': case '[': {
            char _LIB_FAR *to = 0;
            const character *set = 0;
            int is_not = 0;                 /* a ^ */
            is_wide = IS_WIDE(letter, size);
            if (letter == '[') {
                ++format;
                if (*format == '^') {
                    is_not = 1;
                    ++format;
                }
                set = format;
                do if (*format == 0) return stored; while (*++format != ']');      /* (one in front is a character) */
            } else if (letter == 'c' || letter == 'C') {
                if (width < 0) s->left = 1;
            }
            if (is_stored) to = _lib_pointer(&more, DISTANCE_BY_SIZE(size, distance));
            for (i = 0;; ++i) {
                c = next_of_value(s);
                if (c == EOF || (letter == '[' ? is_among(set, format, c) == is_not : (letter | 0x20) == 's' && is_space(c))) break;
#ifdef WIDE_TEXT
                if (!is_wide && c > 255) {              /* (none that a narrow text can have) */
                    errno = EILSEQ;
                    break;
                }
#endif
                if (!is_stored) continue;
                if (is_wide) ((wchar_t _LIB_FAR *)to)[i] = (wchar_t)c;
                else to[i] = (char)c;
            }
            back(s, c);
            if (i == 0) return stored;
            if (is_stored && (letter | 0x20) != 'c') {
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

int __cdecl _lib_scan_from(reader next, returner back, void *from, const character *format, va_list more) {
    ADDRESSED struct source s;
    s.next = next;
    s.back = back;
    s.from = from;
    s.read = 0;
    s.left = -1;
    return scan(&s, format, more);
}
