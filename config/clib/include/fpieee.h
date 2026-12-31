/* fpieee.h -- a floating exception, as a handler of the program's sees it. 32 bits. */
#ifndef _INC_FPIEEE
#define _INC_FPIEEE

#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the forms of a number */

typedef enum {
    _FpFormatFp32,
    _FpFormatFp64,
    _FpFormatFp80,
    _FpFormatFp128,
    _FpFormatI16,
    _FpFormatI32,
    _FpFormatI64,
    _FpFormatU16,
    _FpFormatU32,
    _FpFormatU64,
    _FpFormatBcd80,
    _FpFormatCompare,                   /* what a comparison gives */
    _FpFormatString
} _FPIEEE_FORMAT;

typedef enum { _FpCompareEqual, _FpCompareGreater, _FpCompareLess, _FpCompareUnordered } _FPIEEE_COMPARE_RESULT;

/* (the lowest part first) */
typedef float _FP32;
typedef double _FP64;
typedef struct {
    unsigned short W[5];
} _FP80;
typedef struct {
    unsigned long W[4];
} _FP128;
typedef short _I16;
typedef int _I32;
typedef struct {
    unsigned long W[2];
} _I64;
typedef unsigned short _U16;
typedef unsigned int _U32;
typedef struct {
    unsigned long W[2];
} _U64;
typedef struct {
    unsigned short W[5];
} _BCD80;

typedef struct {
    union {
        _FP32 Fp32Value;
        _FP64 Fp64Value;
        _FP80 Fp80Value;
        _FP128 Fp128Value;
        _I16 I16Value;
        _I32 I32Value;
        _I64 I64Value;
        _U16 U16Value;
        _U32 U32Value;
        _U64 U64Value;
        _BCD80 Bcd80Value;
        char *StringValue;
        int CompareValue;
    } Value;
    unsigned int OperandValid : 1;
    unsigned int Format : 4;            /* _FpFormat... */
} _FPIEEE_VALUE;

/* ---- the exception */

typedef enum {
    _FpCodeUnspecified,
    _FpCodeAdd,
    _FpCodeSubtract,
    _FpCodeMultiply,
    _FpCodeDivide,
    _FpCodeSquareRoot,
    _FpCodeRemainder,
    _FpCodeCompare,
    _FpCodeConvert,
    _FpCodeRound,
    _FpCodeTruncate,
    _FpCodeFloor,
    _FpCodeCeil,
    _FpCodeAcos,
    _FpCodeAsin,
    _FpCodeAtan,
    _FpCodeAtan2,
    _FpCodeCabs,
    _FpCodeCos,
    _FpCodeCosh,
    _FpCodeExp,
    _FpCodeFabs,
    _FpCodeFmod,
    _FpCodeFrexp,
    _FpCodeHypot,
    _FpCodeLdexp,
    _FpCodeLog,
    _FpCodeLog10,
    _FpCodeModf,
    _FpCodePow,
    _FpCodeSin,
    _FpCodeSinh,
    _FpCodeTan,
    _FpCodeTanh,
    _FpCodeY0,
    _FpCodeY1,
    _FpCodeYn,
    _FpCodeLogb,
    _FpCodeNextafter,
    _FpCodeNegate
} _FP_OPERATION_CODE;

typedef enum { _FpRoundNearest, _FpRoundMinusInfinity, _FpRoundPlusInfinity, _FpRoundChopped } _FPIEEE_ROUNDING_MODE;
typedef enum { _FpPrecisionFull, _FpPrecision53, _FpPrecision24 } _FPIEEE_PRECISION;

typedef struct {
    unsigned int Inexact : 1;
    unsigned int Underflow : 1;
    unsigned int Overflow : 1;
    unsigned int ZeroDivide : 1;
    unsigned int InvalidOperation : 1;
} _FPIEEE_EXCEPTION_FLAGS;

typedef struct {
    unsigned int RoundingMode : 2;      /* _FpRound... */
    unsigned int Precision : 3;         /* _FpPrecision... */
    unsigned int Operation : 12;        /* _FpCode... */
    _FPIEEE_EXCEPTION_FLAGS Cause;      /* this one */
    _FPIEEE_EXCEPTION_FLAGS Enable;     /* those that interrupt the program */
    _FPIEEE_EXCEPTION_FLAGS Status;     /* all that happened */
    _FPIEEE_VALUE Operand1;
    _FPIEEE_VALUE Operand2;
    _FPIEEE_VALUE Result;               /* its Format says what a handler that wants to go on has to put there */
} _FPIEEE_RECORD;

/* For the expression of __except: calls `handler`, if it is a floating exception, and gives what that gives. With EXCEPTION_CONTINUE_EXECUTION the program
   goes on with the handler's result, way of rounding, precision and Enable. */
struct _EXCEPTION_POINTERS;
int _LIB_CALL _fpieee_flt(unsigned long code, struct _EXCEPTION_POINTERS *what, int(_LIB_CALL *handler)(_FPIEEE_RECORD *));

#ifdef __cplusplus
}
#endif

#endif
