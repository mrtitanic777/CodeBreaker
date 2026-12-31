/* _fltused: the program computes with floating point */
#include "../format/format.h"
#include "decimal.h"

/* (the compiler makes each object that does ask for it) */
int _fltused = 0x9875;

void __cdecl _lib_double_field(struct sink *sink, const struct conversion *c, va_list *more);

static void scan_double(const char *text, char size, void _LIB_FAR *to) {
    ADDRESSED const char *end;
    ADDRESSED int range;
    if (size == 'L') {
        const long double value = _lib_long_number(text, &end, &range);
        if (to != 0) *(long double _LIB_FAR *)to = value;
    } else {
        const double value = _lib_number(text, &end, &range);
        if (to == 0) return;
        if (size == 'l') *(double _LIB_FAR *)to = value;
        else *(float _LIB_FAR *)to = (float)value;
    }
}

static void prepare(void) {
    if (_sys_prepare_floating() != 0) _amsg_exit(2);
    _lib_format_double = _lib_double_field;
    _lib_scan_double = scan_double;
#ifdef _LIB_16
    _lib_scan_room = _lib_decimal_room.text + sizeof(_lib_decimal_room.text) - SCAN_ROOM;
#endif
}
function _lib_prepare_floating = prepare;
function _lib_end_floating = _sys_end_floating;
