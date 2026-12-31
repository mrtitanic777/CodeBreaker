/* DllMain@12: for a DLL that has none */
#include "win32.h"

#ifdef _MSC_VER
#pragma warning(disable : 4100)         /* not every argument is of use */
#endif

BOOL __stdcall DllMain(HANDLE dll, DWORD why, void *with_program) { return 1; }
