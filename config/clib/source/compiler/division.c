/* _alldiv _allrem _aulldiv _aullrem: 64 bits by 64 bits, for the compiler */

typedef unsigned __int64 wide;
#define HIGH(value) ((unsigned long)((value) >> 32))
#define LOW(value) ((unsigned long)(value))

/* The processor's division; the result has 32 bits. `rest`: null or where what is left goes. */
static unsigned long narrow(unsigned long upper, unsigned long lower, unsigned long by, unsigned long *rest) {
    unsigned long result, left;
    __asm {
        mov edx, upper
        mov eax, lower
        div by
        mov result, eax
        mov left, edx
    }
    if (rest != 0) *rest = left;
    return result;
}

static wide divide(wide number, wide by, wide *rest) {
    wide result;
    if (HIGH(by) == 0) {                                        /* (by 0: the processor's error) */
        unsigned long left;
        const unsigned long upper = narrow(0, HIGH(number), LOW(by), &left), lower = narrow(left, LOW(number), LOW(by), &left);
        *rest = left;
        return (wide)upper << 32 | lower;
    }
    /* The upper 32 bits of the divisor, from its first 1 on, give a result that is right or 1 too large; it is made one too small first. */
    {
        int zeros = 0;
        unsigned long digits;
        wide top = number >> 1;
        while ((HIGH(by) << zeros & 0x80000000UL) == 0) ++zeros;
        digits = narrow(HIGH(top), LOW(top), HIGH(by << zeros), 0);
        digits = digits << zeros >> 31 | (zeros == 0 ? 0 : digits >> (32 - zeros) << 1);
        if (digits != 0) --digits;
        result = digits;
    }
    number -= result * by;
    if (number >= by) {
        number -= by;
        ++result;
    }
    *rest = number;
    return result;
}

static wide size_of(__int64 value) { return value < 0 ? 0 - (wide)value : (wide)value; }

static wide __stdcall quotient(wide number, wide by) {
    wide rest;
    return divide(number, by, &rest);
}
static wide __stdcall remainder(wide number, wide by) {
    wide rest;
    divide(number, by, &rest);
    return rest;
}
static wide __stdcall signed_quotient(__int64 number, __int64 by) {
    wide rest;
    const wide result = divide(size_of(number), size_of(by), &rest);
    return (number < 0) != (by < 0) ? 0 - result : result;
}
static wide __stdcall signed_remainder(__int64 number, __int64 by) {
    wide rest;
    divide(size_of(number), size_of(by), &rest);
    return number < 0 ? 0 - rest : rest;
}

/* The numbers are where a function finds its arguments, and each of these takes them off. */
__declspec(naked) void __cdecl _aulldiv(void) { __asm jmp quotient }
__declspec(naked) void __cdecl _aullrem(void) { __asm jmp remainder }
__declspec(naked) void __cdecl _alldiv(void) { __asm jmp signed_quotient }
__declspec(naked) void __cdecl _allrem(void) { __asm jmp signed_remainder }
