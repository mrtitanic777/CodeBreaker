/* _lib_format _lib_format_stream _lib_format_memory _lib_send _lib_send_many _lib_send_field: what printf and its kin do */
#include <stdlib.h>
#include <string.h>
#include "format.h"

static void send_piece(struct sink *sink) {
    const size_t have = sink->at - sink->piece;
    if (have != 0 && _lib_write(sink->piece, have, sink->stream) != have) sink->failed = 1;
    sink->at = sink->piece;
    sink->room = sizeof(sink->piece);
}

void __cdecl _lib_send(struct sink *sink, char c) {
    ++sink->count;
    if (sink->room == 0) {
        if (sink->stream == 0) return;
        send_piece(sink);
    }
    *sink->at++ = c;
    --sink->room;
}

void __cdecl _lib_send_many(struct sink *sink, char c, int times) {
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

/* A whole number of up to 64 bits, as two halves. */
struct whole {
    unsigned long low, high;
};

/* The last digit taken off. */
static unsigned last_digit(struct whole *w, unsigned base) {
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

static void send_whole(struct sink *sink, struct conversion *c, struct whole number) {
    ADDRESSED struct whole w;
    ADDRESSED char digits[24];
    char *at = digits + sizeof(digits);
    const char *before = "", *letters = "0123456789abcdef";
    unsigned base = 10;
    int length, zeros;
    w = number;
    switch (c->letter) {
    case 'd': case 'i':
        if (w.high & 0x80000000UL) {
            before = "-";
            w.low = 0 - w.low;
            w.high = ~w.high + (w.low == 0);
        } else if (c->plus) {
            before = "+";
        } else if (c->blank) {
            before = " ";
        }
        break;
    case 'o': base = 8; break;
    case 'p':
        c->precision = 2 * sizeof(void *);
        if (c->mark) before = "0X";
        letters = "0123456789ABCDEF";
        base = 16;
        break;
    case 'X':
        if (c->mark && (w.low | w.high) != 0) before = "0X";
        letters = "0123456789ABCDEF";
        base = 16;
        break;
    case 'x':
        if (c->mark && (w.low | w.high) != 0) before = "0x";
        base = 16;
        break;
    }
    if (c->precision >= 0) c->zeros = 0;
    else c->precision = 1;
    while ((w.low | w.high) != 0) *--at = letters[last_digit(&w, base)];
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
    if (!c->left) _lib_send_many(sink, (char)(c->zeros ? '0' : ' '), blanks);
    for (i = 0; i < length; ++i) _lib_send(sink, (char)(is_wide ? wide[i] : narrow[i]));
    if (c->left) _lib_send_many(sink, ' ', blanks);
}

/* Digits, or * for an argument. */
static int number_in(const char **format, va_list *more) {
    int number = 0;
    if (**format == '*') {
        ++*format;
        return va_arg(*more, int);
    }
    for (; (unsigned)**format - '0' < 10; ++*format) number = number * 10 + (**format - '0');
    return number;
}

int __cdecl _lib_format(struct sink *sink, const char *text, va_list arguments) {
    ADDRESSED const char *format;
    ADDRESSED va_list more;
    format = text;
    more = arguments;
    for (; *format != 0; ++format) {
        ADDRESSED struct conversion c;
        struct whole w;
        char one;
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
            else if (*format == 'I' && format[1] == '6' && format[2] == '4') {
                c.size = '6';
                format += 2;
            } else if (*format == 'N' || *format == 'F') c.distance = *format;
            else break;
        }
        if (*format == 0) break;
        c.letter = *format;
        switch (*format) {
        case 'd': case 'i':
            if (c.size == '6') w = va_arg(more, struct whole);
            else {
                w.low = (unsigned long)(c.size == 'l' ? va_arg(more, long) : c.size == 'h' ? (long)(short)va_arg(more, int) : (long)va_arg(more, int));
                w.high = w.low & 0x80000000UL ? 0xffffffffUL : 0;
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
            if (c.size == '6') w = va_arg(more, struct whole);
            else {
                w.low = c.letter == 'p' ? (unsigned long)va_arg(more, void *) : c.size == 'l' ? va_arg(more, unsigned long) : c.size == 'h' ? (unsigned short)va_arg(more, int) : va_arg(more, unsigned);
                w.high = 0;
            }
            send_whole(sink, &c, w);
            break;
        case 'c': case 'C':
            one = (char)va_arg(more, int);
            if (!c.left) _lib_send_many(sink, (char)(c.zeros ? '0' : ' '), c.width - 1);
            _lib_send(sink, one);
            if (c.left) _lib_send_many(sink, ' ', c.width - 1);
            break;
        case 's':
            send_text(sink, &c, _lib_pointer(&more, DISTANCE_BY_SIZE(c.size, c.distance)), MAY_BE_WIDE && c.size == 'l');
            break;
        case 'S':
            send_text(sink, &c, _lib_pointer(&more, c.distance), c.size != 'h');
            break;
        case 'n':
            if (c.size == 'h') *(short _LIB_FAR *)_lib_pointer(&more, c.distance) = (short)sink->count;
            else if (c.size == 'l') *(long _LIB_FAR *)_lib_pointer(&more, c.distance) = sink->count;
            else *(int _LIB_FAR *)_lib_pointer(&more, c.distance) = sink->count;
            break;
        case 'e': case 'E': case 'f': case 'g': case 'G':
            if (_lib_format_double == 0) _amsg_exit(2);
            (*_lib_format_double)(sink, &c, &more);
            break;
        default:
            _lib_send(sink, *format);
        }
    }
    if (sink->stream != 0) send_piece(sink);
    return sink->failed ? -1 : sink->count;
}

int __cdecl _lib_format_stream(FILE *stream, const char *format, va_list more) {
    ADDRESSED struct sink sink;
    int count;
    sink.stream = stream;
    sink.at = sink.piece;
    sink.room = sizeof(sink.piece);
    sink.count = sink.failed = 0;
    _lib_hold(stream);
    count = _lib_format(&sink, format, more);
    _lib_let_go(stream);
    return count;
}

/* The 0 at the end is written if there is room. */
int __cdecl _lib_format_memory(char *to, size_t size, const char *format, va_list more) {
    ADDRESSED struct sink sink;
    int count;
    sink.stream = 0;
    sink.at = to;
    sink.room = size;
    sink.count = sink.failed = 0;
    count = _lib_format(&sink, format, more);
    if (sink.room != 0) *sink.at = 0;
    return count;
}
