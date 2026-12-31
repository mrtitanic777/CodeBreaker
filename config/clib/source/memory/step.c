/* _amblksiz: the heap takes so much memory from the system at a time, if not more is needed */
#include <malloc.h>

#ifdef _LIB_16
unsigned int _LIB_NEAR _amblksiz = 8192;
#else                                   /* (Windows itself decides it) */
unsigned int _amblksiz = 65536;
#endif
