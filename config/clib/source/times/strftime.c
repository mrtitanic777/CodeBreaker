/* strftime: a date in a form of one's own */
#include "../character.h"
#include "times.h"

extern const char _lib_day_names[], _lib_month_names[];
static const char *const days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static const char *const months[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};

/* Where to write and how much room there is. A field that does not fit, with the 0 behind it, is left out whole, and
   all that comes after it. */
struct place {
    character *to;
    size_t room;
    int is_full;
};

static void put(struct place *place, const char *text, size_t length) {
    if (place->is_full || (length == 1 ? place->room == 0 : length >= place->room)) {
        place->is_full = 1;
        return;
    }
    place->room -= length;
    while (length-- != 0) *place->to++ = (character)CODE(*text++);
}

static void put_text(struct place *place, const char *text) {
    size_t length = 0;
    while (text[length] != 0) ++length;
    put(place, text, length);
}

/* With zeros in front, unless `is_plain`. */
static void put_number(struct place *place, int value, int digits, int is_plain) {
    ADDRESSED char text[12];
    int at = sizeof(text);
    unsigned rest = value < 0 ? 0 : value;
    do text[--at] = (char)('0' + rest % 10);
    while ((rest /= 10) != 0);
    while (!is_plain && at > (int)sizeof(text) - digits) text[--at] = '0';
    put(place, text + at, sizeof(text) - at);
}

static int is_day(const struct tm *t) { return t->tm_wday >= 0 && t->tm_wday < 7; }
static int is_month(const struct tm *t) { return t->tm_mon >= 0 && t->tm_mon < 12; }

/* The parts of %x and %X. */
static void put_date(struct place *place, const struct tm *t, int is_long) {
    if (is_long) {
        put_text(place, is_day(t) ? days[t->tm_wday] : "?");
        put(place, ", ", 2);
        put_text(place, is_month(t) ? months[t->tm_mon] : "?");
        put(place, " ", 1);
        put_number(place, t->tm_mday, 2, 0);
        put(place, ", ", 2);
        put_number(place, t->tm_year + 1900, 4, 0);
        return;
    }
    put_number(place, t->tm_mon + 1, 2, 0);
    put(place, "/", 1);
    put_number(place, t->tm_mday, 2, 0);
    put(place, "/", 1);
    put_number(place, t->tm_year % 100, 2, 0);
}

static void put_time(struct place *place, const struct tm *t) {
    put_number(place, t->tm_hour, 2, 0);
    put(place, ":", 1);
    put_number(place, t->tm_min, 2, 0);
    put(place, ":", 1);
    put_number(place, t->tm_sec, 2, 0);
}

size_t __cdecl NAMED(strftime, wcsftime)(character *to, size_t size, const char *format, const struct tm *t) {
    ADDRESSED struct place place;
    place.to = to;
    place.room = size;
    place.is_full = 0;
    for (; *format != 0 && !place.is_full; ++format) {
        int is_plain;                   /* with #: without zeros in front, and %c and %x in words */
        if (*format != '%') {
            put(&place, format, 1);
            continue;
        }
        is_plain = format[1] == '#';
        if (is_plain) ++format;
        if (*++format == 0) break;
        switch (*format) {
        case 'a': if (is_day(t)) put(&place, _lib_day_names + 3 * t->tm_wday, 3); break;
        case 'A': if (is_day(t)) put_text(&place, days[t->tm_wday]); break;
        case 'b': if (is_month(t)) put(&place, _lib_month_names + 3 * t->tm_mon, 3); break;
        case 'B': if (is_month(t)) put_text(&place, months[t->tm_mon]); break;
        case 'c':
            put_date(&place, t, is_plain);
            put(&place, " ", 1);
            put_time(&place, t);
            break;
        case 'd': put_number(&place, t->tm_mday, 2, is_plain); break;
        case 'H': put_number(&place, t->tm_hour, 2, is_plain); break;
        case 'I': put_number(&place, t->tm_hour % 12 == 0 ? 12 : t->tm_hour % 12, 2, is_plain); break;
        case 'j': put_number(&place, t->tm_yday + 1, 3, is_plain); break;
        case 'm': put_number(&place, t->tm_mon + 1, 2, is_plain); break;
        case 'M': put_number(&place, t->tm_min, 2, is_plain); break;
        case 'p': put(&place, t->tm_hour < 12 ? "AM" : "PM", 2); break;
        case 'S': put_number(&place, t->tm_sec, 2, is_plain); break;
        case 'U': put_number(&place, (t->tm_yday + 7 - t->tm_wday) / 7, 2, is_plain); break;
        case 'w': put_number(&place, t->tm_wday, 1, is_plain); break;
        case 'W': put_number(&place, (t->tm_yday + 7 - (t->tm_wday + 6) % 7) / 7, 2, is_plain); break;
        case 'x': put_date(&place, t, is_plain); break;
        case 'X': put_time(&place, t); break;
        case 'y': put_number(&place, t->tm_year % 100, 2, is_plain); break;
        case 'Y': put_number(&place, t->tm_year + 1900, 4, is_plain); break;
        case 'z': case 'Z':
            _lib_zone();
            put_text(&place, _tzname[t->tm_isdst != 0]);
            break;
        case '%': put(&place, "%", 1); break;
        }
    }
    if (place.is_full || place.room == 0) return 0;
    *place.to = 0;
    return place.to - to;
}
