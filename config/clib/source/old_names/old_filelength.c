/* filelength: the older name of _filelength */
#include <io.h>

long __cdecl filelength(int file) { return _filelength(file); }
