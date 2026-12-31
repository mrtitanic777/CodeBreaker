/* float.h -- the numbers with a point, and what SIGFPE says. */
#ifndef _INC_FLOAT
#define _INC_FLOAT

#include <_library.h>

#define FLT_RADIX 2
#define FLT_ROUNDS 1                    /* to the nearest */
#define FLT_NORMALIZE 0
#define FLT_GUARD 0

#define FLT_DIG 6
#define FLT_MANT_DIG 24
#define FLT_MIN_EXP (-125)
#define FLT_MIN_10_EXP (-37)
#define FLT_MAX_EXP 128
#define FLT_MAX_10_EXP 38
#define FLT_EPSILON 1.192092896e-07F
#define FLT_MIN 1.175494351e-38F
#define FLT_MAX 3.402823466e+38F

#define DBL_DIG 15
#define DBL_MANT_DIG 53
#define DBL_MIN_EXP (-1021)
#define DBL_MIN_10_EXP (-307)
#define DBL_MAX_EXP 1024
#define DBL_MAX_10_EXP 308
#define DBL_EPSILON 2.2204460492503131e-016
#define DBL_MIN 2.2250738585072014e-308
#define DBL_MAX 1.7976931348623158e+308
#define _DBL_RADIX 2
#define _DBL_ROUNDS 1

#ifdef _LIB_16                          /* long double: 10 bytes */
#define LDBL_DIG 18
#define LDBL_MANT_DIG 64
#define LDBL_MIN_EXP (-16381)
#define LDBL_MIN_10_EXP (-4931)
#define LDBL_MAX_EXP 16384
#define LDBL_MAX_10_EXP 4932
#define LDBL_EPSILON 1.08420217248550443401e-19L
#define LDBL_MIN 3.36210314311209350626e-4932L
#define LDBL_MAX 1.18973149535723176502e+4932L
#define _LDBL_RADIX 2
#define _LDBL_ROUNDS 1
#else
#define LDBL_DIG DBL_DIG
#define LDBL_MANT_DIG DBL_MANT_DIG
#define LDBL_MIN_EXP DBL_MIN_EXP
#define LDBL_MIN_10_EXP DBL_MIN_10_EXP
#define LDBL_MAX_EXP DBL_MAX_EXP
#define LDBL_MAX_10_EXP DBL_MAX_10_EXP
#define LDBL_EPSILON DBL_EPSILON
#define LDBL_MIN DBL_MIN
#define LDBL_MAX DBL_MAX
#define _LDBL_RADIX _DBL_RADIX
#define _LDBL_ROUNDS _DBL_ROUNDS
#endif

/* what a handler of SIGFPE is told */
#define _FPE_INVALID 0x81
#define _FPE_DENORMAL 0x82
#define _FPE_ZERODIVIDE 0x83
#define _FPE_OVERFLOW 0x84
#define _FPE_UNDERFLOW 0x85
#define _FPE_INEXACT 0x86
#define _FPE_UNEMULATED 0x87
#define _FPE_SQRTNEG 0x88
#define _FPE_STACKOVERFLOW 0x8a
#define _FPE_STACKUNDERFLOW 0x8b
#define _FPE_EXPLICITGEN 0x8c

/* the two words of the processor for numbers: how it computes, and what happened */
#ifdef _LIB_16
#define _MCW_EM 0x003f                  /* which errors do not stop the program */
#define _EM_INVALID 0x0001
#define _EM_DENORMAL 0x0002
#define _EM_ZERODIVIDE 0x0004
#define _EM_OVERFLOW 0x0008
#define _EM_UNDERFLOW 0x0010
#define _EM_INEXACT 0x0020
#define _MCW_IC 0x1000                  /* infinity: with a sign, or one for all */
#define _IC_AFFINE 0x1000
#define _IC_PROJECTIVE 0x0000
#define _MCW_RC 0x0c00                  /* how a result is rounded: to the nearest, down, up, towards 0 */
#define _RC_NEAR 0x0000
#define _RC_DOWN 0x0400
#define _RC_UP 0x0800
#define _RC_CHOP 0x0c00
#define _MCW_PC 0x0300                  /* with how many bits the processor computes */
#define _PC_24 0x0000
#define _PC_53 0x0200
#define _PC_64 0x0300
#define _SW_INVALID 0x0001              /* what has gone wrong since the last _clear87 */
#define _SW_DENORMAL 0x0002
#define _SW_ZERODIVIDE 0x0004
#define _SW_OVERFLOW 0x0008
#define _SW_UNDERFLOW 0x0010
#define _SW_INEXACT 0x0020
#define _CW_DEFAULT (_IC_AFFINE + _RC_NEAR + _PC_64 + _MCW_EM)
#else
#define _MCW_EM 0x0008001f              /* which errors do not stop the program */
#define _EM_INVALID 0x00000010
#define _EM_DENORMAL 0x00080000
#define _EM_ZERODIVIDE 0x00000008
#define _EM_OVERFLOW 0x00000004
#define _EM_UNDERFLOW 0x00000002
#define _EM_INEXACT 0x00000001
#define _MCW_IC 0x00040000              /* infinity: with a sign, or one for all */
#define _IC_AFFINE 0x00040000
#define _IC_PROJECTIVE 0x00000000
#define _MCW_RC 0x00000300              /* how a result is rounded: to the nearest, down, up, towards 0 */
#define _RC_NEAR 0x00000000
#define _RC_DOWN 0x00000100
#define _RC_UP 0x00000200
#define _RC_CHOP 0x00000300
#define _MCW_PC 0x00030000              /* with how many bits the processor computes */
#define _PC_24 0x00020000
#define _PC_53 0x00010000
#define _PC_64 0x00000000
#define _SW_INVALID 0x00000010          /* what has gone wrong since the last _clear87 */
#define _SW_DENORMAL 0x00080000
#define _SW_ZERODIVIDE 0x00000008
#define _SW_OVERFLOW 0x00000004
#define _SW_UNDERFLOW 0x00000002
#define _SW_INEXACT 0x00000001
#define _CW_DEFAULT (_RC_NEAR + _PC_53 + _EM_INVALID + _EM_ZERODIVIDE + _EM_OVERFLOW + _EM_UNDERFLOW + _EM_INEXACT)
#endif
#define _SW_UNEMULATED 0x0040           /* (only a handler of SIGFPE is told these) */
#define _SW_SQRTNEG 0x0080
#define _SW_STACKOVERFLOW 0x0200
#define _SW_STACKUNDERFLOW 0x0400

/* what _fpclass gives */
#define _FPCLASS_SNAN 0x0001            /* not a number */
#define _FPCLASS_QNAN 0x0002
#define _FPCLASS_NINF 0x0004            /* below 0: without an end, an ordinary one, one too small for all its bits, 0 */
#define _FPCLASS_NN 0x0008
#define _FPCLASS_ND 0x0010
#define _FPCLASS_NZ 0x0020
#define _FPCLASS_PZ 0x0040              /* and above */
#define _FPCLASS_PD 0x0080
#define _FPCLASS_PN 0x0100
#define _FPCLASS_PINF 0x0200

#ifdef __cplusplus
extern "C" {
#endif
void _LIB_CALL _fpreset(void);          /* the processor for numbers as the program found it; a handler of SIGFPE needs it */

/* The bits `which` of the first word become those of `wanted`; it gives the word as it is then, in 16 bits as it was before. The second word; the same, and it is 0 afterwards. */
unsigned int _LIB_CALL _control87(unsigned int wanted, unsigned int which);
#ifdef _LIB_16
unsigned int __cdecl _status87(void);
unsigned int __cdecl _clear87(void);
#else
unsigned int _LIB_CALL _controlfp(unsigned int wanted, unsigned int which);     /* (leaves _EM_DENORMAL alone) */
unsigned int _LIB_CALL _statusfp(void);
unsigned int _LIB_CALL _clearfp(void);
#define _status87 _statusfp
#define _clear87 _clearfp
#endif

int _LIB_CALL _finite(double x);
int _LIB_CALL _isnan(double x);
int _LIB_CALL _fpclass(double x);
double _LIB_CALL _copysign(double x, double sign);
double _LIB_CALL _chgsign(double x);
double _LIB_CALL _logb(double x);                       /* the exponent of 2 */
double _LIB_CALL _scalb(double x, long exponent);       /* x times 2 to that */
double _LIB_CALL _nextafter(double x, double y);        /* the number beside x on the side of y */
#ifdef __cplusplus
}
#endif

#if !__STDC__                           /* the older names */
#define control87 _control87
#define status87 _status87
#define clear87 _clear87
#define MCW_EM _MCW_EM
#define EM_INVALID _EM_INVALID
#define EM_DENORMAL _EM_DENORMAL
#define EM_ZERODIVIDE _EM_ZERODIVIDE
#define EM_OVERFLOW _EM_OVERFLOW
#define EM_UNDERFLOW _EM_UNDERFLOW
#define EM_INEXACT _EM_INEXACT
#define MCW_IC _MCW_IC
#define IC_AFFINE _IC_AFFINE
#define IC_PROJECTIVE _IC_PROJECTIVE
#define MCW_RC _MCW_RC
#define RC_NEAR _RC_NEAR
#define RC_DOWN _RC_DOWN
#define RC_UP _RC_UP
#define RC_CHOP _RC_CHOP
#define MCW_PC _MCW_PC
#define PC_24 _PC_24
#define PC_53 _PC_53
#define PC_64 _PC_64
#define SW_INVALID _SW_INVALID
#define SW_DENORMAL _SW_DENORMAL
#define SW_ZERODIVIDE _SW_ZERODIVIDE
#define SW_OVERFLOW _SW_OVERFLOW
#define SW_UNDERFLOW _SW_UNDERFLOW
#define SW_INEXACT _SW_INEXACT
#define CW_DEFAULT _CW_DEFAULT
#define SW_UNEMULATED _SW_UNEMULATED
#define SW_SQRTNEG _SW_SQRTNEG
#define SW_STACKOVERFLOW _SW_STACKOVERFLOW
#define SW_STACKUNDERFLOW _SW_STACKUNDERFLOW
#define DBL_RADIX _DBL_RADIX
#define DBL_ROUNDS _DBL_ROUNDS
#define LDBL_RADIX _LDBL_RADIX
#define LDBL_ROUNDS _LDBL_ROUNDS
#define FPE_INVALID _FPE_INVALID
#define FPE_DENORMAL _FPE_DENORMAL
#define FPE_ZERODIVIDE _FPE_ZERODIVIDE
#define FPE_OVERFLOW _FPE_OVERFLOW
#define FPE_UNDERFLOW _FPE_UNDERFLOW
#define FPE_INEXACT _FPE_INEXACT
#define FPE_UNEMULATED _FPE_UNEMULATED
#define FPE_SQRTNEG _FPE_SQRTNEG
#define FPE_STACKOVERFLOW _FPE_STACKOVERFLOW
#define FPE_STACKUNDERFLOW _FPE_STACKUNDERFLOW
#define FPE_EXPLICITGEN _FPE_EXPLICITGEN
#endif

#endif
