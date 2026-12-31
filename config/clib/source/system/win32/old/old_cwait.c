/* cwait: the older name of _cwait */
#include <process.h>

int __cdecl cwait(int *code, int program, int action) { return _cwait(code, program, action); }
