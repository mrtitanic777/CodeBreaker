/* _fltused: the program computes with floating point */
#include "../format/format.h"
#include "decimal.h"

/* (the compiler makes each object that does ask for it) */
int _fltused = 0x9875;

void __cdecl _lib_double_field(struct sink *sink, const struct conversion *c, double value);

static void prepare(void) {
    _lib_format_double = _lib_double_field;
    _lib_scan_double = _lib_number;
}
#pragma data_seg(".CRT$XID")
static function prepares = prepare;
#pragma data_seg()
