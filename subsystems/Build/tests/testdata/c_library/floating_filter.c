/* _fpieee_flt: what a handler is told of a floating exception, and what becomes of its result. Each case names the instruction itself. */
#include <excpt.h>
#include <float.h>
#include <fpieee.h>
#include <stdio.h>
#include <string.h>

static double replacement = 42.5;
static int gives_result, answer, asked;

static void show_value(const char *name, const _FPIEEE_VALUE *v, int is_result) {
    printf(" %s", name);
    if (!v->OperandValid) {
        printf(is_result ? " - %d" : " -", v->Format);
        return;
    }
    printf(" %d", v->Format);
    if (v->Format == _FpFormatFp32) printf(":%g", v->Value.Fp32Value);
    else if (v->Format == _FpFormatFp64 && (v->Value.I64Value.W[1] & 0x7FF00000UL) == 0x7FF00000UL) printf(":%08lx%08lx", v->Value.I64Value.W[1], v->Value.I64Value.W[0]);
    else if (v->Format == _FpFormatFp64) printf(":%g", v->Value.Fp64Value);
    else if (v->Format == _FpFormatFp80) printf(":%04x %04x%04x%04x%04x", v->Value.Fp80Value.W[4], v->Value.Fp80Value.W[3], v->Value.Fp80Value.W[2], v->Value.Fp80Value.W[1], v->Value.Fp80Value.W[0]);
    else if (v->Format == _FpFormatI16) printf(":%d", v->Value.I16Value);
    else if (v->Format == _FpFormatI32) printf(":%d", v->Value.I32Value);
    else if (v->Format == _FpFormatI64) printf(":%08lx%08lx", v->Value.I64Value.W[1], v->Value.I64Value.W[0]);
    else if (v->Format == _FpFormatCompare) printf(":%d", v->Value.CompareValue);
}
static void flags(const char *name, const _FPIEEE_EXCEPTION_FLAGS *f) { printf(" %s %d%d%d%d%d", name, f->InvalidOperation, f->ZeroDivide, f->Overflow, f->Underflow, f->Inexact); }

static int __cdecl handler(_FPIEEE_RECORD *r) {
    ++asked;
    printf("op %d round %d precision %d", r->Operation, r->RoundingMode, r->Precision);
    flags("cause", &r->Cause);
    flags("enable", &r->Enable);
    flags("status", &r->Status);
    show_value("\n   a", &r->Operand1, 0);
    show_value("b", &r->Operand2, 0);
    show_value("result", &r->Result, 1);
    printf("\n");
    if (gives_result) {
        if (r->Result.Format == _FpFormatFp32) r->Result.Value.Fp32Value = (float)replacement;
        else if (r->Result.Format == _FpFormatFp64) r->Result.Value.Fp64Value = replacement;
        else if (r->Result.Format == _FpFormatFp80) {
            /* 42.5 in 80 bits */
            r->Result.Value.Fp80Value.W[0] = r->Result.Value.Fp80Value.W[1] = r->Result.Value.Fp80Value.W[2] = 0;
            r->Result.Value.Fp80Value.W[3] = 0xAA00;
            r->Result.Value.Fp80Value.W[4] = 0x4004;
        } else if (r->Result.Format == _FpFormatI16) r->Result.Value.I16Value = 7;
        else if (r->Result.Format == _FpFormatI32) r->Result.Value.I32Value = 7;
        else if (r->Result.Format == _FpFormatI64) r->Result.Value.I64Value.W[0] = 7, r->Result.Value.I64Value.W[1] = 0;
        else if (r->Result.Format == _FpFormatCompare) r->Result.Value.CompareValue = _FpCompareLess;
    }
    return asked > 3 ? EXCEPTION_EXECUTE_HANDLER : answer;
}

static double x, y, zero = 0.0, one = 1.0, three = 3.0, minus = -4.0, large = 1e308, small = 1e-308;
static float f, fzero = 0.0f, fthree = 3.0f, flarge = 3e38f;
static __int64 i64;
static int i32 = 5, izero = 0;
static short i16;
static int sw, sw2;
static unsigned long nan_bits[2] = {0, 0x7FF80000}, signal_bits[2] = {1, 0x7FF00000};

#define CASE(name, unmasked, code, after)                                       \
    static void name(void) {                                                    \
        printf("%s: ", #name);                                                  \
        asked = 0;                                                              \
        x = y = 0.0; f = 0.0f; i64 = 0; i16 = 0; sw = sw2 = 0;                   \
        _clearfp();                                                             \
        _controlfp(_MCW_EM & ~(unmasked), _MCW_EM);                             \
        __try {                                                                 \
            code            \
            { __asm fwait }                                                       \
        } __except (_fpieee_flt(GetExceptionCode(), GetExceptionInformation(), handler)) { \
            printf("   caught\n");                                              \
        }                                                                       \
        { __asm fninit }                                                        \
        _fpreset();                                                             \
        _controlfp(_MCW_EM, _MCW_EM);                                           \
        after;                                                                  \
    }
#define COMMA ,                         /* (one that does not end an argument of CASE) */
#define XY printf("   asked %d x %g y %g\n", asked, x, y)

CASE(divide_by_zero, _EM_ZERODIVIDE, { __asm fld one __asm fdiv zero __asm fwait __asm fstp x }, XY)
CASE(divide_float_by_zero, _EM_ZERODIVIDE, { __asm fld one __asm fdiv fzero __asm fwait __asm fstp x }, XY)
CASE(divide_integer_by_zero, _EM_ZERODIVIDE, { __asm fld one __asm fidiv izero __asm fwait __asm fstp x }, XY)
CASE(divide_reversed, _EM_ZERODIVIDE, { __asm fld zero __asm fdivr three __asm fwait __asm fstp x }, XY)
CASE(divide_registers, _EM_ZERODIVIDE, { __asm fld one __asm fld zero __asm fdivp st(1) COMMA st __asm fwait __asm fstp x }, XY)
CASE(divide_registers_reversed, _EM_ZERODIVIDE, { __asm fld zero __asm fld three __asm fdivrp st(1) COMMA st __asm fwait __asm fstp x }, XY)
CASE(divide_st_st1, _EM_ZERODIVIDE, { __asm fld zero __asm fld three __asm fdiv st COMMA st(1) __asm fwait __asm fstp x __asm fstp y }, XY)
CASE(divide_st2_st, _EM_ZERODIVIDE, { __asm fld three __asm fld1 __asm fld zero __asm fdiv st(2) COMMA st __asm fwait __asm fstp x __asm fstp x __asm fstp y }, XY)
CASE(zero_by_zero, _EM_INVALID, { __asm fld zero __asm fdiv zero __asm fwait __asm fstp x }, XY)
CASE(root, _EM_INVALID, { __asm fld minus __asm fsqrt __asm fwait __asm fstp x }, XY)
CASE(add_signal, _EM_INVALID, { __asm fld one __asm fadd qword ptr signal_bits __asm fwait __asm fstp x }, XY)
CASE(compare_nan, _EM_INVALID, { __asm fld one __asm fcomp qword ptr nan_bits __asm fnstsw ax __asm fwait __asm fnstsw ax __asm mov sw COMMA eax }, printf("   asked %d condition %x\n", asked, sw & 0x4500))
CASE(compare_two, _EM_INVALID, { __asm fld qword ptr nan_bits __asm fld one __asm fcompp __asm fwait __asm fnstsw ax __asm mov sw COMMA eax }, printf("   asked %d condition %x top %d\n", asked, sw & 0x4500, sw >> 11 & 7))
CASE(to_integer, _EM_INVALID, { __asm fld large __asm fistp i32 __asm fwait }, printf("   asked %d i32 %d\n", asked, i32))
CASE(to_short, _EM_INVALID, { __asm fld large __asm fistp i16 __asm fwait }, printf("   asked %d i16 %d\n", asked, i16))
CASE(to_int64, _EM_INVALID, { __asm fld large __asm fistp i64 __asm fwait }, printf("   asked %d i64 %ld\n", asked, (long)i64))
CASE(multiply_too_large, _EM_OVERFLOW, { __asm fld large __asm fmul large __asm fstp x __asm fwait }, XY)
CASE(store_too_large, _EM_OVERFLOW, { __asm fld large __asm fstp f __asm fwait }, printf("   asked %d f %g\n", asked, f))
CASE(store_and_keep, _EM_OVERFLOW, { __asm fld large __asm fst f __asm fwait __asm fstp x }, printf("   asked %d f %g x %g\n", asked, f, x))
CASE(store_too_small, _EM_UNDERFLOW, { __asm fld small __asm fstp f __asm fwait }, printf("   asked %d f %g\n", asked, f))
CASE(store_inexact, _EM_INEXACT, { __asm fld one __asm fdiv three __asm fwait __asm fstp x }, XY)
CASE(store_inexact_float, _EM_INEXACT, { __asm fld x __asm fadd qword ptr small __asm fwait __asm fstp f }, printf("   asked %d f %g\n", asked, f))
CASE(remainder, _EM_INVALID, { __asm fld zero __asm fld one __asm fprem __asm fwait __asm fstp x __asm fstp y }, XY)
CASE(load_signal, _EM_INVALID, { __asm fld qword ptr signal_bits __asm fwait __asm fstp x }, XY)
CASE(subtract, _EM_INVALID, { __asm fld one __asm fsubr qword ptr signal_bits __asm fwait __asm fstp x }, XY)
CASE(round, _EM_INEXACT, { __asm fld three __asm fdiv minus __asm frndint __asm fwait __asm fstp x }, XY)

int main(int count, char **words) {
    static void (*const all[])(void) = {divide_by_zero, divide_float_by_zero, divide_integer_by_zero, divide_reversed, divide_registers, divide_registers_reversed, divide_st2_st, zero_by_zero, add_signal,
                                        compare_nan, to_integer, to_short, to_int64, multiply_too_large, store_too_large, store_and_keep, store_too_small, store_inexact, store_inexact_float,
                                        load_signal, subtract};
    /* Of these 2.0 knows no name, or takes the operands for each other. */
    static void (*const others[])(void) = {divide_st_st1, compare_two, root, remainder, round};
    int i;
    /* With an answer of -1 the program goes on with the result. 2.0 then comes back for ever, at least on a Windows of today. */
    if (count > 1) {
        gives_result = 1;
        answer = EXCEPTION_CONTINUE_EXECUTION;
        for (i = 0; i < sizeof(others) / sizeof(others[0]); ++i) others[i]();
    } else answer = EXCEPTION_EXECUTE_HANDLER;
    for (i = 0; i < sizeof(all) / sizeof(all[0]); ++i) all[i]();
    printf("other code %d\n", _fpieee_flt(0xC0000005UL, 0, handler));
    return 0;
}
