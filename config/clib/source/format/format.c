/* _lib_format _lib_format_to _lib_send _lib_send_many _lib_send_field: what printf and its kin do */
#include <stdlib.h>
#include <string.h>
#include "format.h"
#include "whole.h"

static void send_piece(struct sink *sink) {
    const size_t have = sink->at - sink->piece;
    if (have != 0 && (*sink->write)(sink->piece, have, sink->stream) != have) sink->failed = 1;
    sink->at = sink->piece;
    sink->room = sizeof(sink->piece) / sizeof *sink->piece;
}

void __cdecl _lib_send(struct sink *sink, character c) {
    ++sink->count;
    if (sink->room == 0) {
        if (sink->write == 0) return;
        send_piece(sink);
    }
    *sink->at++ = c;
    --sink->room;
}

void __cdecl _lib_send_many(struct sink *sink, character c, int times) {
    for (; times > 0; --times) _lib_send(sink, c);
}

void __cdecl _lib_send_field(struct sink *sink, const struct conversion *c, const char *before, int zeros, const char *body, int length) {
    int blanks = c->width - (int)strlen(before) - length - zeros;
    if (c->zeros && !c->left && blanks > 0) {
        zeros += blanks;
        blanks = 0;
    }
    if (!c->left) _lib_send_many(sink, ' ', blanks);
    for (; *before != 0; ++before) _lib_send(sink, *before);
    _lib_send_many(sink, '0', zeros);
    for (; length > 0; --length) _lib_send(sink, *body++);
    if (c->left) _lib_send_many(sink, ' ', blanks);
}

/* The last digit taken off. */
#ifdef _LIB_16
static unsigned last_digit(whole *w, unsigned base) {
    const unsigned digit = (unsigned)(*w % base);
    *w /= base;
    return digit;
}
#else
static unsigned last_digit(whole *w, unsigned base) {
    unsigned long rest;
    unsigned long part[4];
    int i;
    if (w->high == 0) {
        rest = w->low % base;
        w->low /= base;
        return (unsigned)rest;
    }
    part[0] = w->high >> 16;
    part[1] = w->high & 0xffff;
    part[2] = w->low >> 16;
    part[3] = w->low & 0xffff;
    for (rest = 0, i = 0; i < 4; ++i) {
        rest = rest << 16 | part[i];
        part[i] = rest / base;
        rest %= base;
    }
    w->high = part[0] << 16 | part[1];
    w->low = part[2] << 16 | part[3];
    return (unsigned)rest;
}
#endif

static void send_whole(struct sink *sink, struct conversion *c, whole number) {
    ADDRESSED whole w;
    ADDRESSED char digits[24];
    char *at = digits + sizeof(digits);
    const char *before = "", *letters = "0123456789abcdef";
    unsigned base = 10;
    int length, zeros;
    w = number;
    switch (c->letter) {
    case 'd': case 'i':
        if (IS_NEGATIVE(w)) {
            before = "-";
            NEGATE(w);
        } else if (c->plus) {
            before = "+";
        } else if (c->blank) {
            before = " ";
        }
        break;
    case 'o': base = 8; break;
    case 'p':
        c->precision = 2 * sizeof(void *);
        if (c->mark && !IS_ZERO(w)) before = "0X";
        letters = "0123456789ABCDEF";
        base = 16;
        break;
    case 'X':
        if (c->mark && !IS_ZERO(w)) before = "0X";
        letters = "0123456789ABCDEF";
        base = 16;
        break;
    case 'x':
        if (c->mark && !IS_ZERO(w)) before = "0x";
        base = 16;
        break;
    }
    if (c->precision >= 0) c->zeros = 0;
    else c->precision = 1;
    while (!IS_ZERO(w)) *--at = letters[last_digit(&w, base)];
    length = (int)(digits + sizeof(digits) - at);
    zeros = c->precision > length ? c->precision - length : 0;
    if (c->letter == 'o' && c->mark && zeros == 0) zeros = 1;
    _lib_send_field(sink, c, before, zeros, at, length);
}

#ifdef _LIB_16
/* 1234:ABCD, or ABCD of a near one. */
static void send_pointer(struct sink *sink, struct conversion *c, va_list *more) {
    const char distance = DISTANCE_BY_SIZE(c->size, c->distance);
    const int is_far = distance == 'F' || (distance == 0 && sizeof(void *) == 4), length = is_far ? 9 : 4;
    unsigned long left = is_far || sizeof(void *) == 4 ? va_arg(*more, unsigned long) : va_arg(*more, unsigned);
    ADDRESSED char digits[9];
    int i;
    for (i = length; i-- > 0;) {
        if (i == 4) {
            digits[i] = ':';
            continue;
        }
        digits[i] = "0123456789ABCDEF"[(unsigned)left & 15];
        left >>= 4;
    }
    c->zeros = 0;
    _lib_send_field(sink, c, "", 0, digits, length);
}
#endif

/* Whether a text or a character is a wide one: in the narrow functions by an l or a capital letter, in the wide ones all but by an h or a capital letter. */
#ifdef WIDE_TEXT
#define IS_WIDE(c) ((c)->size != 'h' && (c)->letter != 'S' && (c)->letter != 'C')
#else
#define IS_WIDE(c) ((c)->letter == 'S' ? (c)->size != 'h' : MAY_BE_WIDE && (c)->size == 'l')
#endif

static void send_text(struct sink *sink, struct conversion *c, const void _LIB_FAR *text, int is_wide) {
    const char _LIB_FAR *narrow = text;
    const wchar_t _LIB_FAR *wide = text;
    int length = 0, blanks, i;
    if (text == 0) {
        narrow = "(null)";
        is_wide = 0;
    }
    while ((c->precision < 0 || length < c->precision) && (is_wide ? wide[length] != 0 : narrow[length] != 0)) ++length;
    blanks = c->width - length;
    if (!c->left) _lib_send_many(sink, (character)(c->zeros ? '0' : ' '), blanks);
    for (i = 0; i < length; ++i) _lib_send(sink, (character)(is_wide ? wide[i] : CODE((unsigned char)narrow[i])));
    if (c->left) _lib_send_many(sink, ' ', blanks);
}

/* Digits, or * for an argument. */
static int number_in(const character **format, va_list *more) {
    int number = 0;
    if (**format == '*') {
        ++*format;
        return va_arg(*more, int);
    }
    for (; (unsigned)**format - '0' < 10; ++*format) number = number * 10 + (**format - '0');
    return number;
}

#ifdef WIDE_TEXT
static void __cdecl take(void *to, char c) { _lib_send((struct sink *)to, (unsigned char)c); }
#endif

int __cdecl _lib_format(struct sink *sink, const character *text, va_list arguments) {
    ADDRESSED const character *format;
    ADDRESSED va_list more;
    format = text;
    more = arguments;
    for (; *format != 0; ++format) {
        ADDRESSED struct conversion c;
        whole w;
        character one;
        if (*format != '%') {
            _lib_send(sink, *format);
            continue;
        }
        memset(&c, 0, sizeof(c));
        c.precision = -1;
        for (;;) {
            ++format;
            if (*format == '-') c.left = 1;
            else if (*format == '0') c.zeros = 1;
            else if (*format == '+') c.plus = 1;
            else if (*format == ' ') c.blank = 1;
            else if (*format == '#') c.mark = 1;
            else break;
        }
        c.width = number_in(&format, &more);
        if (c.width < 0) {
            c.left = 1;
            c.width = -c.width;
        }
        if (*format == '.') {
            ++format;
            c.precision = number_in(&format, &more);
            if (c.precision < 0) c.precision = -1;
        }
        for (;; ++format) {
            if (*format == 'h' || *format == 'l' || *format == 'L') c.size = *format;
            else if (IS_I64(format)) {
                c.size = '6';
                format += 2;
            } else if (*format == 'N' || *format == 'F') c.distance = *format;
            else break;
        }
        if (*format == 0) break;
        c.letter = (char)*format;
        switch (*format) {
        case 'd': case 'i':
            if (IS_64(c.size)) w = va_arg(more, whole);
            else {
                const long number = c.size == 'l' ? va_arg(more, long) : c.size == 'h' ? (long)(short)va_arg(more, int) : (long)va_arg(more, int);
                SET_WHOLE(w, (unsigned long)number, number < 0);
            }
            send_whole(sink, &c, w);
            break;
#ifdef _LIB_16
        case 'p':
            send_pointer(sink, &c, &more);
            break;
#else
        case 'p':
#endif
        case 'u': case 'o': case 'x': case 'X':
            if (IS_64(c.size)) w = va_arg(more, whole);
            else {
                const unsigned long number = c.letter == 'p' ? (unsigned long)va_arg(more, void *) : c.size == 'l' ? va_arg(more, unsigned long) : c.size == 'h' ? (unsigned short)va_arg(more, int) : va_arg(more, unsigned);
                SET_WHOLE(w, number, 0);
            }
            send_whole(sink, &c, w);
            break;
        case 'c': case 'C':
#ifdef WIDE_TEXT
            one = IS_WIDE(&c) ? (wchar_t)va_arg(more, int) : (unsigned char)va_arg(more, int);
#else
            one = (char)va_arg(more, int);
#endif
            if (!c.left) _lib_send_many(sink, (character)(c.zeros ? '0' : ' '), c.width - 1);
            _lib_send(sink, one);
            if (c.left) _lib_send_many(sink, ' ', c.width - 1);
            break;
        case 's':
            send_text(sink, &c, _lib_pointer(&more, DISTANCE_BY_SIZE(c.size, c.distance)), IS_WIDE(&c));
            break;
        case 'S':
            send_text(sink, &c, _lib_pointer(&more, c.distance), IS_WIDE(&c));
            break;
        case 'n':
            if (c.size == 'h') *(short _LIB_FAR *)_lib_pointer(&more, c.distance) = (short)sink->count;
            else if (c.size == 'l') *(long _LIB_FAR *)_lib_pointer(&more, c.distance) = sink->count;
            else *(int _LIB_FAR *)_lib_pointer(&more, c.distance) = sink->count;
            break;
        case 'e': case 'E': case 'f': case 'g': case 'G':
#ifdef WIDE_TEXT
            _lib_double_field_by(take, sink, &c, &more);
#else
            if (_lib_format_double == 0) _amsg_exit(2);
            (*_lib_format_double)(sink, &c, &more);
#endif
            break;
        default:
            _lib_send(sink, *format);
        }
    }
    if (sink->write != 0) send_piece(sink);
    return sink->failed ? -1 : sink->count;
}

int __cdecl _lib_format_to(writer write, FILE *stream, const character *format, va_list more) {
    ADDRESSED struct sink sink;
    sink.write = write;
    sink.stream = stream;
    sink.at = sink.piece;
    sink.room = sizeof(sink.piece) / sizeof *sink.piece;
    sink.count = sink.failed = 0;
    return _lib_format(&sink, format, more);
}
