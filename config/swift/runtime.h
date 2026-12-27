/* config/swift/runtime.h -- what a Swift program compiled by CodeBreaker stands on.

   The compiler writes a program as C (frontends/swift/lower.hpp) in these terms; runtime.c has the functions. Both are plain C with
   `long long`, and use nothing but kernel32, so that a program needs no C library.

   Who owns what: a function's parameters are lent to it, its result is given. A counted object begins with sw_obj. */
#ifndef SW_RUNTIME_H
#define SW_RUNTIME_H

typedef long long sw_int;
typedef unsigned long long sw_uint;
#ifdef _WIN64
#define SW_SIZE unsigned long long
#else
#define SW_SIZE unsigned
#endif
typedef struct sw_type sw_type;
typedef struct sw_obj sw_obj;
typedef struct sw_string sw_string;
typedef struct sw_buffer sw_buffer;
typedef struct sw_any sw_any;
typedef struct sw_closure sw_closure;
typedef struct sw_weak_box sw_weak_box;
typedef struct sw_table_of sw_table_of;

struct sw_obj {
    sw_type* type;
    int rc;         /* SW_FOREVER and more: never let go */
    int weak;       /* the weak references to it */
    int room;       /* the allocator's: which list its memory goes back to */
};
#define SW_FOREVER 0x40000000
#define SW_ENDING 0x20000000    /* the count of an object whose deinit runs */

enum { SW_VALUE = 0, SW_CLASS = 1, SW_BUFFER = 2, SW_OTHER = 5 };
struct sw_type {
    char* name;
    char* path;                                         /* with its module */
    sw_type* base;
    int size;                                           /* of the object */
    int value_size;                                     /* of the value in it; of a buffer, an element's */
    int kind;
    void** slots;                                       /* a class's methods */
    sw_table_of* tables;                                /* what a value of a protocol calls, by the protocol's number */
    void (*drop)(void* object);                         /* lets go what it holds; of a buffer, one element */
    void (*copy)(void* value);                          /* counts once more what a copied value holds */
    void (*show)(sw_string** out, void* value, int debug);
    int (*equal)(void* a, void* b);
    sw_int (*hash)(void* value);
};
struct sw_table_of {
    int id;                                             /* 0: the last */
    void** table;
};
struct sw_string {                                      /* UTF-8; the null pointer is "" */
    sw_obj head;
    int size;
    int room;
    char text[8];
};
struct sw_buffer {                                      /* its elements follow; the null pointer has none */
    sw_obj head;
    int count;
    int capacity;
};
struct sw_any {                                         /* a value of a protocol */
    sw_obj* box;
    void** table;
};
struct sw_closure {
    sw_obj head;
    void* code;                                         /* is given the closure first */
};
struct sw_weak_box {
    sw_obj head;
    sw_obj* value;
};

extern sw_type sw_string_type, sw_function_type, sw_weak_box_type;
extern sw_any sw_error;                                 /* what was thrown; no box: nothing */

/* the program's */
void sw_main(void);

/* counting */
void sw_end(sw_obj* object);
static __inline void sw_retain(void* p) {
    if (p != 0 && ((sw_obj*)p)->rc < SW_FOREVER) ++((sw_obj*)p)->rc;
}
static __inline void sw_release(void* p) {
    if (p != 0 && ((sw_obj*)p)->rc < SW_FOREVER && --((sw_obj*)p)->rc == 0) sw_end((sw_obj*)p);
}
sw_obj* sw_new(sw_type* type);                          /* zeros, and a count of 1 */
void sw_clear(void* p, int size);
void sw_drop_pointer_box(void* box);
sw_obj* sw_weak_make(void* object);
sw_obj* sw_weak_load(sw_obj* weak);                     /* null when it is gone */
sw_obj* sw_unowned_load(sw_obj* weak);
void sw_weak_store(sw_obj** place, void* object);
void sw_weak_retain(void* weak);
void sw_weak_release(void* weak);

/* buffers */
#define sw_items(b) ((void*)((sw_buffer*)(b) + 1))
#define sw_count(b) ((b) != 0 ? (b)->count : 0)
#define sw_capacity(b) ((b) != 0 ? (b)->capacity : 0)
sw_buffer* sw_buffer_make(sw_type* type, sw_int capacity);
void sw_set_count(sw_buffer* b, sw_int count);
int sw_unique(sw_buffer* b);
void sw_move(sw_buffer* to, sw_int at, sw_buffer* from, sw_int from_at, sw_int count, int size);

/* what any value can be asked */
void sw_show_text(sw_string** out, char* text);
void sw_show_items(sw_string** out, sw_buffer* b, void* show, int size);
void sw_show_some(sw_string** out, sw_buffer* b, sw_int from, sw_int to, void* show, int size);
void sw_show_pairs(sw_string** out, sw_buffer* keys, void* show_key, int key_size, sw_buffer* values, void* show_value, int value_size);
void sw_show_any(sw_string** out, sw_any* any, int debug);
int sw_equal_any(sw_any* a, sw_any* b);
sw_int sw_hash_any(sw_any* any);
sw_int sw_hash_pointer(void* p);
sw_int sw_mix(sw_int h, sw_int x);
#define SW_OF_TYPE(name)                                             \
    void sw_show_##name(sw_string** out, void* value, int debug);    \
    int sw_equal_##name(void* a, void* b);                           \
    sw_int sw_hash_##name(void* value);
SW_OF_TYPE(bool)
SW_OF_TYPE(i8)
SW_OF_TYPE(i16)
SW_OF_TYPE(i32)
SW_OF_TYPE(i64)
SW_OF_TYPE(u8)
SW_OF_TYPE(u16)
SW_OF_TYPE(u32)
SW_OF_TYPE(u64)
SW_OF_TYPE(f32)
SW_OF_TYPE(f64)
SW_OF_TYPE(string)
SW_OF_TYPE(character)

/* protocols and classes */
void** sw_find_table(sw_type* type, int id);
int sw_conforms(sw_type* type, int id);
int sw_derives(sw_type* type, sw_type* base);
void* sw_value(sw_any* any);
void sw_own_any(sw_any* any);                           /* its value is no one else's from here on */
sw_uint sw_object_number(void* object);

/* what stops a program */
void sw_fatal(sw_string* kind, sw_string* message);
void sw_overflow(void);
void sw_divide_by_zero(void);
void sw_remainder_by_zero(void);
void sw_number_fault(void);
void sw_index_fault(void);
void sw_nil_fault(void);
void sw_range_fault(void);
void sw_cast_fault(char* to);
void sw_try_fault(void);
void sw_uncaught(void);
void sw_forget_error(void);
void sw_exit(int code);

/* numbers */
sw_int sw_mul(sw_int a, sw_int b);
sw_uint sw_mul_unsigned(sw_uint a, sw_uint b);
sw_int sw_shift(sw_int x, sw_int left, int bits);       /* negative: to the right */
sw_uint sw_shift_unsigned(sw_uint x, sw_int left, int bits);
sw_int sw_shift_count(sw_uint n);
sw_int sw_to_integer(double x);
sw_uint sw_to_unsigned(double x);
sw_uint sw_random(void);
sw_uint sw_double_bits(double x);
double sw_double_of_bits(sw_uint x);
unsigned sw_float_bits(float x);
float sw_float_of_bits(unsigned x);
double sw_sqrt(double x);
double sw_floor(double x);
double sw_ceil(double x);
double sw_trunc(double x);
double sw_sin(double x);
double sw_cos(double x);
double sw_tan(double x);
double sw_atan2(double y, double x);
double sw_exp(double x);
double sw_log(double x);
double sw_fmod(double x, double y);
double sw_pow(double x, double y);
double sw_parse_double(sw_string* text);
unsigned char sw_is_number(sw_string* text);
sw_string* sw_integer_text(sw_uint magnitude, unsigned char negative, sw_int radix, unsigned char uppercase);
sw_string* sw_fixed_text(double x, sw_int decimals, unsigned char form);   /* form: 'f', 'e', 'g' or a capital */

/* strings; places in them are bytes */
void sw_string_append(sw_string** s, sw_string* t);
int sw_string_equal(sw_string* a, sw_string* b);
int sw_string_less(sw_string* a, sw_string* b);
sw_int sw_string_size(sw_string* s);
unsigned char sw_string_byte(sw_string* s, sw_int at);
sw_int sw_string_count(sw_string* s);                   /* of characters */
sw_int sw_string_next(sw_string* s, sw_int at);         /* the next character's place */
sw_int sw_string_before(sw_string* s, sw_int at);
sw_string* sw_string_part(sw_string* s, sw_int from, sw_int to);
sw_int sw_string_find(sw_string* s, sw_string* what, sw_int from);   /* -1: nowhere */
sw_string* sw_string_upper(sw_string* s);
sw_string* sw_string_lower(sw_string* s);
sw_string* sw_string_quoted(sw_string* s);
sw_string* sw_string_of_bytes(unsigned char* bytes, sw_int count);
unsigned char sw_string_is_utf8(sw_string* s);
unsigned sw_scalar_at(sw_string* s, sw_int at);
sw_int sw_scalar_after(sw_string* s, sw_int at);
sw_string* sw_scalar_text(unsigned value);

/* input and output */
void sw_print(sw_string* s);
void sw_print_line(sw_string* s);
sw_string* sw_read_line(void);
unsigned char sw_line_read(void);                       /* whether there was a line */
sw_string* sw_arguments(void);                          /* with "\1" between them */

#endif
