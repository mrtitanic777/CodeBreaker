/* The whole numbers that printf and scanf know: 64 bits, as two halves. The library for 16 bits knows none longer than a long, and no %I64. */
#ifdef _LIB_16
typedef unsigned long whole;
#define LOW(w) (w)
#define IS_ZERO(w) ((w) == 0)
#define IS_NEGATIVE(w) ((long)(w) < 0)
#define NEGATE(w) ((w) = 0 - (w))
#define SET_WHOLE(w, value, is_negative) ((w) = (value))
#define IS_I64(format) 0
#define IS_64(size) 0
#else
typedef struct {
    unsigned long low, high;
} whole;
#define LOW(w) ((w).low)
#define IS_ZERO(w) (((w).low | (w).high) == 0)
#define IS_NEGATIVE(w) (((w).high & 0x80000000UL) != 0)
#define NEGATE(w) ((w).low = 0 - (w).low, (w).high = ~(w).high + ((w).low == 0))
#define SET_WHOLE(w, value, is_negative) ((w).low = (value), (w).high = (is_negative) ? 0xffffffffUL : 0)
#define IS_I64(format) ((format)[0] == 'I' && (format)[1] == '6' && (format)[2] == '4')
#define IS_64(size) ((size) == '6')
#endif
