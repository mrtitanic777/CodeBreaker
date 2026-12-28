/* switches: /AM /G2s /Oxs */
/* Headers ask which compiler it is: not Watcom's here, whose section of them would take _fastcall away. */
#ifdef __WATCOMC__
#define FAST _near
#else
#define FAST _near _fastcall
#endif
int FAST next(a) int a; { return a + 1; }
int version(void) { return _MSC_VER; }
int model(void) { return M_I86MM; }
