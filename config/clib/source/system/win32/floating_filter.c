/* _fpieee_flt: a floating exception for a handler of the program's, and its result in the place of the processor's */
#include <excpt.h>
#include <fpieee.h>
#include <string.h>
#include "win32.h"

typedef unsigned char byte;

/* The coprocessor as an exception finds it. */
struct coprocessor {                    /* FLOATING_SAVE_AREA; the numbers from the top of the stack down */
    DWORD control, status, tags, instruction, code_segment, operand, data_segment;
    _FP80 numbers[8];
    DWORD rest;
};
struct extended {                       /* the same as fxsave writes it; where it is there, Windows takes this one back */
    unsigned short control, status, is_used, opcode;
    DWORD instruction, code_segment, operand, data_segment, more[2];
    struct {
        _FP80 number;
        unsigned short unused[3];
    } numbers[8];
};
struct context {                        /* CONTEXT */
    DWORD parts, debug[6];
    struct coprocessor floating;
    DWORD registers[16];
    struct extended extended;
};
#define HAS_EXTENDED 0x20
struct _EXCEPTION_POINTERS {
    void *record;
    struct context *context;
};

/* The bits of the control and the status word. */
#define INVALID 0x01
#define ZERO_DIVIDE 0x04
#define TOO_LARGE 0x08
#define TOO_SMALL 0x10
#define INEXACT 0x20
#define ERRORS 0x3F
#define PENDING 0x80C0                  /* an error waits; and that of the stack */
#define CONDITIONS 0x4700
#define IS_LESS 0x0100
#define IS_UNORDERED 0x4500
#define IS_EQUAL 0x4000

/* What an instruction does. `a` and `b` are numbers of the stack, ANY_MEMORY its operand in memory, or NONE. */
#define NONE (-1)
#define ANY_MEMORY (-2)
#define PUSHED (-3)
struct instruction {
    int operation;                      /* _FpCode... */
    int a, b, to;
    int memory;                         /* the form of the operand in memory */
    int pops;
};

static int decode(const byte *at, struct instruction *i) {
    static const byte operations[8] = {_FpCodeAdd, _FpCodeMultiply, _FpCodeCompare, _FpCodeCompare, _FpCodeSubtract, _FpCodeSubtract, _FpCodeDivide, _FpCodeDivide};
    int group, kind, n, other;
    while (*at == 0x26 || *at == 0x2E || *at == 0x36 || *at == 0x3E || (*at >= 0x64 && *at <= 0x67)) ++at;
    group = at[0] - 0xD8;
    kind = at[1] >> 3 & 7;
    n = at[1] & 7;
    i->memory = NONE;
    i->b = NONE;
    i->a = i->to = i->pops = 0;
    if (group < 0 || group > 7) return 0;

    if (at[1] < 0xC0 && group % 2 != 0) {
        /* One number from memory or there. */
        static const signed char forms[4][8] = {{_FpFormatFp32, NONE, _FpFormatFp32, _FpFormatFp32, NONE, NONE, NONE, NONE},
                                                {_FpFormatI32, NONE, _FpFormatI32, _FpFormatI32, NONE, _FpFormatFp80, NONE, _FpFormatFp80},
                                                {_FpFormatFp64, NONE, _FpFormatFp64, _FpFormatFp64, NONE, NONE, NONE, NONE},
                                                {_FpFormatI16, NONE, _FpFormatI16, _FpFormatI16, _FpFormatBcd80, _FpFormatI64, _FpFormatBcd80, _FpFormatI64}};
        const int is_load = kind == 0 || kind == 4 || kind == 5;
        i->operation = _FpCodeConvert;
        i->memory = forms[group / 2][kind];
        i->a = is_load ? ANY_MEMORY : 0;
        i->to = is_load ? PUSHED : ANY_MEMORY;
        i->pops = !is_load && kind != 2;
        return i->memory != NONE;
    }
    if (at[1] < 0xC0 || group == 0 || group == 4 || group == 6) {
        /* Two numbers, the first at the top. Of the kinds for subtracting and dividing the odd ones take them the other way round. */
        i->operation = operations[kind];
        other = n;
        if (at[1] < 0xC0) {
            static const byte forms[4] = {_FpFormatFp32, _FpFormatI32, _FpFormatFp64, _FpFormatI16};
            i->memory = forms[group / 2];
            other = ANY_MEMORY;
        } else {
            if (group != 0) i->to = n;
            i->pops = group == 6;
        }
        if (i->operation == _FpCodeCompare) i->pops += kind == 3;
        i->a = kind >= 4 && kind % 2 != 0 ? other : 0;
        i->b = kind >= 4 && kind % 2 != 0 ? 0 : other;
        return 1;
    }
    if ((group == 5 && (kind == 4 || kind == 5)) || (group == 2 && at[1] == 0xE9)) {
        i->operation = _FpCodeCompare;
        i->b = n;
        i->pops = group == 2 ? 2 : kind == 5;
        return 1;
    }
    if (group == 5 && kind == 3) {      /* fstp st(n) */
        i->operation = _FpCodeConvert;
        i->to = n;
        i->pops = 1;
        return 1;
    }
    if (group != 1) return 0;
    switch (at[1]) {
    case 0xF0: i->operation = _FpCodeUnspecified; return 1;     /* f2xm1 */
    case 0xF1:                          /* fyl2x, fyl2xp1 */
    case 0xF9: i->operation = _FpCodeUnspecified; break;
    case 0xF3: i->operation = _FpCodeAtan2; break;
    case 0xF5:
    case 0xF8:
        i->operation = _FpCodeRemainder;
        i->b = 1;
        return 1;
    case 0xFA: i->operation = _FpCodeSquareRoot; return 1;
    case 0xFC: i->operation = _FpCodeRound; return 1;
    case 0xFE: i->operation = _FpCodeSin; return 1;
    case 0xFF: i->operation = _FpCodeCos; return 1;
    default: return 0;                  /* (fptan and fsincos have two results) */
    }
    i->a = 1;                           /* of y and x, in this order, y is below */
    i->b = 0;
    i->to = 1;
    i->pops = 1;
    return 1;
}

static size_t size_of(int form) {
    switch (form) {
    case _FpFormatI16: return 2;
    case _FpFormatFp32:
    case _FpFormatI32: return 4;
    case _FpFormatFp64:
    case _FpFormatI64: return 8;
    default: return sizeof(_FP80);
    }
}

/* A number that has no place in the form, as IEEE 754 wants it for a handler: with 2 to the power of `scale` more. */
static void convert(const _FP80 *from, int scale, _FPIEEE_VALUE *to) {
    void *const place = &to->Value;
    const int form = to->Format;
    __asm {
        fild    scale
        mov     eax, from
        fld     tbyte ptr [eax]
        fscale
        fstp    st(1)
        mov     eax, place
        cmp     form, _FpFormatFp32
        je      is_float
        cmp     form, _FpFormatFp64
        je      is_double
        fstp    tbyte ptr [eax]
        jmp     done
    is_float:
        fstp    dword ptr [eax]
        jmp     done
    is_double:
        fstp    qword ptr [eax]
    done:
    }
}

static void take(const struct context *c, const struct instruction *i, int which, _FPIEEE_VALUE *to) {
    if (which == NONE) return;
    to->OperandValid = 1;
    to->Format = which == ANY_MEMORY ? i->memory : _FpFormatFp80;
    if (which == ANY_MEMORY) memcpy(&to->Value, (const void *)c->floating.operand, size_of(i->memory));
    else to->Value.Fp80Value = c->floating.numbers[which];
}

/* One number more or fewer. The two words for what is in use go by the registers' own numbers. */
static void push(struct context *c) {
    const int top = (c->floating.status >> 11) - 1 & 7;
    memmove(c->floating.numbers + 1, c->floating.numbers, 7 * sizeof(_FP80));
    c->floating.status = c->floating.status & ~0x3800UL | (DWORD)top << 11;
    c->floating.tags &= ~(3UL << top * 2);
}
static void pop(struct context *c) {
    const int top = c->floating.status >> 11 & 7;
    const _FP80 first = c->floating.numbers[0];
    memmove(c->floating.numbers, c->floating.numbers + 1, 7 * sizeof(_FP80));
    c->floating.numbers[7] = first;
    c->floating.status = c->floating.status & ~0x3800UL | (DWORD)(top + 1 & 7) << 11;
    c->floating.tags |= 3UL << top * 2;
}

static void set_flags(_FPIEEE_EXCEPTION_FLAGS *to, unsigned bits) {
    to->InvalidOperation = (bits & INVALID) != 0;
    to->ZeroDivide = (bits & ZERO_DIVIDE) != 0;
    to->Overflow = (bits & TOO_LARGE) != 0;
    to->Underflow = (bits & TOO_SMALL) != 0;
    to->Inexact = (bits & INEXACT) != 0;
}
static unsigned bits_of(const _FPIEEE_EXCEPTION_FLAGS *f) {
    return (f->InvalidOperation ? INVALID : 0) | (f->ZeroDivide ? ZERO_DIVIDE : 0) | (f->Overflow ? TOO_LARGE : 0) | (f->Underflow ? TOO_SMALL : 0) | (f->Inexact ? INEXACT : 0);
}

/* The instruction ends as the handler wants it. `is_done`: the processor did all of it, only the number is another. */
static void finish(struct context *c, const struct instruction *i, const _FPIEEE_RECORD *r, int is_done) {
    static const unsigned short conditions[4] = {IS_EQUAL, 0, IS_LESS, IS_UNORDERED};
    static const DWORD precisions[4] = {0x300, 0x200, 0x000, 0x300};
    const DWORD enabled = bits_of(&r->Enable);
    int n;
    if (i->operation == _FpCodeCompare) c->floating.status = c->floating.status & ~(DWORD)CONDITIONS | conditions[r->Result.Value.CompareValue & 3];
    else if (i->to == ANY_MEMORY) memcpy((void *)c->floating.operand, &r->Result.Value, size_of(i->memory));
    else {
        if (i->to == PUSHED && !is_done) push(c);
        c->floating.numbers[i->to == PUSHED ? 0 : is_done ? i->to - i->pops : i->to] = r->Result.Value.Fp80Value;
        if (i->operation == _FpCodeRemainder && !is_done) c->floating.status &= ~(DWORD)CONDITIONS;     /* (nothing is left to do) */
    }
    for (n = 0; n < i->pops && !is_done; ++n) pop(c);
    c->floating.control = c->floating.control & ~(DWORD)(ERRORS & ~2 | 0xF00) | (ERRORS & ~2 & ~enabled) | precisions[r->Precision & 3] | (DWORD)r->RoundingMode << 10;
    c->floating.status = c->floating.status & ~(DWORD)(ERRORS | PENDING) | (bits_of(&r->Status) & ~enabled);
    if (c->parts & HAS_EXTENDED) {
        struct extended *const e = &c->extended;
        e->control = (unsigned short)c->floating.control;
        e->status = (unsigned short)c->floating.status;
        e->is_used = 0;
        for (n = 0; n < 8; ++n) {
            if ((c->floating.tags >> n * 2 & 3) != 3) e->is_used |= 1 << n;
            e->numbers[n].number = c->floating.numbers[n];
        }
    }
}

int __cdecl _fpieee_flt(unsigned long code, struct _EXCEPTION_POINTERS *what, int(__cdecl *handler)(_FPIEEE_RECORD *)) {
    static const struct {
        unsigned long code;
        unsigned bit;
    } known[] = {{0xC000008EUL, ZERO_DIVIDE}, {0xC000008FUL, INEXACT}, {0xC0000090UL, INVALID}, {0xC0000091UL, TOO_LARGE}, {0xC0000093UL, TOO_SMALL}};
    static const unsigned short quiet = 0x37F;
    unsigned short before;
    struct context *c;
    struct instruction i;
    _FPIEEE_RECORD r;
    unsigned cause = 0;
    int n, is_done, answer;
    for (n = 0; n < sizeof(known) / sizeof(known[0]); ++n)
        if (known[n].code == code) cause = known[n].bit;
    if (cause == 0) return EXCEPTION_CONTINUE_SEARCH;
    c = what->context;
    if (!decode((const byte *)c->floating.instruction, &i)) return EXCEPTION_CONTINUE_SEARCH;
    /* A wrong operand stops an instruction before it changes anything, and a number without a place in memory before it is written. All else is done. */
    is_done = cause == INEXACT || ((cause == TOO_LARGE || cause == TOO_SMALL) && i.to != ANY_MEMORY);

    memset(&r, 0, sizeof(r));
    r.Operation = i.operation;
    r.RoundingMode = c->floating.control >> 10 & 3;
    r.Precision = (c->floating.control & 0x300) == 0x300 ? _FpPrecisionFull : (c->floating.control & 0x300) == 0x200 ? _FpPrecision53 : _FpPrecision24;
    set_flags(&r.Cause, cause);
    set_flags(&r.Enable, ~(unsigned)c->floating.control);
    set_flags(&r.Status, (unsigned)c->floating.status);
    r.Result.Format = i.operation == _FpCodeCompare ? _FpFormatCompare : i.to == ANY_MEMORY ? i.memory : _FpFormatFp80;

    __asm {
        fnclex
        fnstcw  before
        fldcw   quiet
    }
    if (!is_done) {
        take(c, &i, i.a, &r.Operand1);
        take(c, &i, i.b, &r.Operand2);
        if (cause == TOO_LARGE || cause == TOO_SMALL) {
            const int scale = i.memory == _FpFormatFp32 ? 192 : i.memory == _FpFormatFp64 ? 1536 : 0;
            r.Result.OperandValid = 1;
            convert(c->floating.numbers, cause == TOO_LARGE ? -scale : scale, &r.Result);
        }
    } else {
        /* The result stands where one of the operands was; one in memory is still there. */
        if (i.a == ANY_MEMORY) take(c, &i, i.a, &r.Operand1);
        if (i.b == ANY_MEMORY) take(c, &i, i.b, &r.Operand2);
        r.Result.OperandValid = 1;
        if (i.to == ANY_MEMORY) memcpy(&r.Result.Value, (const void *)c->floating.operand, size_of(i.memory));
        else r.Result.Value.Fp80Value = c->floating.numbers[i.to == PUSHED ? 0 : i.to - i.pops];
    }

    answer = handler(&r);
    if (answer == EXCEPTION_CONTINUE_EXECUTION) finish(c, &i, &r, is_done);
    __asm {
        fnclex
        fldcw   before
    }
    return answer;
}
