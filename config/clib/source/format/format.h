/* format.h -- printf and scanf, wherever the text goes to or comes from. */
#ifndef FORMAT_H
#define FORMAT_H

#include <stdarg.h>
#include "../character.h"
#include "../streams/streams.h"

#ifdef WIDE_TEXT                        /* (wide/wide_format.c and others) */
#define _lib_send _lib_wide_send
#define _lib_send_many _lib_wide_send_many
#define _lib_send_field _lib_wide_send_field
#define _lib_format _lib_wide_format
#define _lib_format_to _lib_wide_format_to
#define _lib_format_stream _lib_wide_format_stream
#define _lib_format_memory _lib_wide_format_memory
#define _lib_scan_from _lib_wide_scan_from
#define _lib_scan _lib_wide_scan
#define _lib_scan_text _lib_wide_scan_text
#endif

/* Where the characters go: by way of a few in `piece` to `write`, which gives how many of them it took; or to memory, of which so many are left. */
typedef size_t (__cdecl *writer)(const character *from, size_t count, FILE *stream);
struct sink {
    writer write;                       /* null: memory */
    FILE *stream;                       /* (its last argument) */
    character *at;
    size_t room;
    int count;                          /* all characters, also those without room */
    int failed;
    character piece[128];
};
void __cdecl _lib_send(struct sink *sink, character c);
void __cdecl _lib_send_many(struct sink *sink, character c, int times);

/* What stands between % and the letter. */
struct conversion {
    int left, zeros, plus, blank, mark; /* - 0 + blank # */
    int width, precision;               /* precision -1: none */
    char size;                          /* 0 h l L, and 6 for 64 bits */
    char letter;
    char distance;                      /* 16 bits: N or F for a near or far pointer, 0 for the usual one */
};
/* The argument that is such a pointer; null stays null. */
void _LIB_FAR *__cdecl _lib_pointer(va_list *more, char distance);
/* What the size before p, s or n says in 16 bits: h is a near pointer there, l a far one. */
#ifdef _LIB_16
#define DISTANCE_BY_SIZE(size, distance) ((size) == 'l' ? 'F' : (size) == 'h' ? 'N' : (distance))
#define MAY_BE_WIDE 0
#else
#define DISTANCE_BY_SIZE(size, distance) (distance)
#define MAY_BE_WIDE 1
#endif
/* The text `body` of `length`, with a sign or 0x before it, `zeros` between them, all as wide as asked for. */
void __cdecl _lib_send_field(struct sink *sink, const struct conversion *c, const char *before, int zeros, const char *body, int length);

/* The count of characters, or -1. */
int __cdecl _lib_format(struct sink *sink, const character *format, va_list more);
int __cdecl _lib_format_to(writer write, FILE *stream, const character *format, va_list more);
int __cdecl _lib_format_stream(FILE *stream, const character *format, va_list more);
int __cdecl _lib_format_memory(character *to, size_t size, const character *format, va_list more);
int __cdecl _lib_format_console(const char *format, va_list more);

/* Where the characters come from: `next` gives one, or EOF; `back` gets the last one again. A stream, a text that ends with 0, or the keyboard. */
typedef int (__cdecl *reader)(void *from);
typedef int (__cdecl *returner)(int c, void *from);
int __cdecl _lib_scan_from(reader next, returner back, void *from, const character *format, va_list more);
int __cdecl _lib_scan(FILE *stream, const character *format, va_list more);
int __cdecl _lib_scan_text(const character *text, const character *format, va_list more);
int __cdecl _lib_scan_console(const char *format, va_list more);

/* What needs floating point, which only a program has that computes with it (numbers/floating.c). The sources of printf and scanf name no
   double, not even to pass one on: the compiler would make them ask for all of it.
   The first takes its number from the arguments. The second makes a number of a text, a float or by the size (l L) another; null: it is not kept. */
extern void (__cdecl *_lib_format_double)(struct sink *sink, const struct conversion *c, va_list *more);
extern void (__cdecl *_lib_scan_double)(const char *text, char size, void _LIB_FAR *to);
/* The same number, but each character goes to `take`, whose first argument is `to`: for a sink of wide ones. */
void __cdecl _lib_double_field_by(void (__cdecl *take)(void *to, char c), void *to, const struct conversion *c, va_list *more);

/* 16 bits: where scanf puts that text, of which it has none itself. SCAN_ROOM: a sign, the digits, one for the others, the exponent. */
#define SCAN_DIGITS 350
#define SCAN_ROOM (1 + SCAN_DIGITS + 1 + 12 + 1)
extern char *_lib_scan_room;

#endif
