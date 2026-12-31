/* _disable _enable: interrupts off and on, which Windows NT lets no program do */
#include <dos.h>

#ifdef _MSC_VER
#pragma function(_disable, _enable)
#endif

void __cdecl _disable(void) { __asm cli }
void __cdecl _enable(void) { __asm sti }
