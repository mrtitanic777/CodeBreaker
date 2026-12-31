/* _getws _putws _fgetwchar _fputwchar: lines of the input and the output, and their characters by the other names */
#include "wide_streams.h"

wchar_t *__cdecl _getws(wchar_t *to) {
    wchar_t *at = to;
    int c;
    _lib_hold(stdin);
    while ((c = _lib_get_wide(stdin)) != EOF && c != '\n') *at++ = (wchar_t)c;
    _lib_let_go(stdin);
    if (c == EOF && at == to) return 0;
    *at = 0;
    return to;
}

int __cdecl _putws(const wchar_t *text) {
    size_t length = 0, written;
    while (text[length] != 0) ++length;
    _lib_hold(stdout);
    written = _lib_write_wide(text, length, stdout);
    written += _lib_write_wide(L"\n", 1, stdout);  /* (apart: in a sum either could come first) */
    _lib_let_go(stdout);
    return written == length + 1 ? 0 : EOF;
}

wint_t __cdecl _fgetwchar(void) { return getwchar(); }
wint_t __cdecl _fputwchar(wint_t c) { return putwchar(c); }
