/* _lib_pointer: a pointer among the arguments of printf and scanf */
#include "format.h"

void _LIB_FAR *__cdecl _lib_pointer(va_list *more, char distance) {
#ifdef _LIB_16
    if (distance == 'F' || (distance == 0 && sizeof(void *) == 4)) return va_arg(*more, void __far *);
    {
        void __near *const near_one = va_arg(*more, void __near *);
        return near_one == 0 ? (void __far *)0 : (void __far *)near_one;        /* (else it would be the segment's beginning) */
    }
#else
    (void)distance;
    return va_arg(*more, void *);
#endif
}
