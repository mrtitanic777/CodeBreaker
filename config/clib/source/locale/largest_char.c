/* _charmax: the largest char of a program made with /J */
#ifdef _LIB_16
unsigned int __cdecl _charmax = 255;
#else
int __cdecl _charmax = 255;
#endif
char _lib_unset = (char)255;           /* (program/initialize.c) */
