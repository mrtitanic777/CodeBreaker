// Discovery.exe. For old computers it is built without a C runtime (CB_NO_RUNTIME): only kernel32.dll and advapi32.dll, and a 386.
#include "Discovery.h"

#ifdef CB_NO_RUNTIME

extern "C" __declspec(dllimport) void __stdcall ExitProcess(unsigned code);

extern "C" void DiscoveryStart(void) { ExitProcess(static_cast<unsigned>(CbDiscover())); }

#else

int main() { return CbDiscover(); }

#endif
