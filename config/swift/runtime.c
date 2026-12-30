/* config/swift/runtime.c -- see runtime.h. */
#include "runtime.h"

#define SW_API __declspec(dllimport)
#define SW_CALL __stdcall
SW_API void* SW_CALL GetStdHandle(unsigned long which);
SW_API int SW_CALL WriteFile(void* file, const void* bytes, unsigned long count, unsigned long* written, void* overlapped);
SW_API int SW_CALL ReadFile(void* file, void* bytes, unsigned long count, unsigned long* read, void* overlapped);
SW_API int SW_CALL GetConsoleMode(void* file, unsigned long* mode);
SW_API int SW_CALL WriteConsoleW(void* console, const void* text, unsigned long count, unsigned long* written, void* reserved);
SW_API void* SW_CALL GetProcessHeap(void);
SW_API void* SW_CALL HeapAlloc(void* heap, unsigned long flags, SW_SIZE size);
SW_API int SW_CALL HeapFree(void* heap, unsigned long flags, void* p);
SW_API void SW_CALL ExitProcess(unsigned code);
SW_API unsigned short* SW_CALL GetCommandLineW(void);
SW_API unsigned long SW_CALL GetEnvironmentVariableA(const char* name, char* text, unsigned long size);
SW_API unsigned long SW_CALL GetTickCount(void);
SW_API int SW_CALL QueryPerformanceCounter(sw_int* count);

#define NOTHING ((void*)0)

/* ---- what the compiler itself calls */

#ifdef __WATCOMC__
int _fltused_ = 0;
int _8087 = 3;
int _real87 = 3;
#pragma aux _fltused_ "*"
#pragma aux _8087 "_*"
#pragma aux _real87 "_*"

void __U8D(void);
void __I8D(void);
void __U8M(void);
void __I8M(void);
void __U8LS(void);
void __I8LS(void);
void __U8RS(void);
void __I8RS(void);
void __CHP(void);
void __FDU87(void);
void __U8FD7(void);
void __U8FS7(void);
#pragma aux __U8D "*"
#pragma aux __I8D "*"
#pragma aux __U8M "*"
#pragma aux __I8M "*"
#pragma aux __U8LS "*"
#pragma aux __I8LS "*"
#pragma aux __U8RS "*"
#pragma aux __I8RS "*"
#pragma aux __CHP "*"
#pragma aux __FDU87 "*"
#pragma aux __U8FD7 "*"
#pragma aux __U8FS7 "*"

/* edx:eax / ecx:ebx gives edx:eax, and ecx:ebx is left over */
__declspec(naked) void __U8D(void) {
    __asm {
        or ecx, ecx
        jnz wide
        cmp edx, ebx
        jae twice
        div ebx
        mov ebx, edx
        xor edx, edx
        ret
    twice:
        mov ecx, eax
        mov eax, edx
        xor edx, edx
        div ebx
        xchg eax, ecx
        div ebx
        mov ebx, edx
        mov edx, ecx
        xor ecx, ecx
        ret
    wide:
        push ebp
        push esi
        push edi
        push edx
        push eax
        push ecx
        push ebx
        mov esi, ecx
        mov edi, ebx
        bsr ecx, esi
        inc ecx
        cmp ecx, 32
        je all
        shrd edi, esi, cl
        shrd eax, edx, cl
        shr edx, cl
        jmp short guess
    all:
        mov edi, esi
        mov eax, edx
        xor edx, edx
    guess:
        div edi
        mov esi, eax
        mul dword ptr 4[esp]
        mov ecx, eax
        mov eax, esi
        mul dword ptr [esp]
        add edx, ecx
        jc over
        cmp edx, 12[esp]
        ja over
        jb good
        cmp eax, 8[esp]
        jbe good
    over:
        dec esi
        sub eax, [esp]
        sbb edx, 4[esp]
    good:
        mov ebx, 8[esp]
        mov ecx, 12[esp]
        sub ebx, eax
        sbb ecx, edx
        mov eax, esi
        xor edx, edx
        add esp, 16
        pop edi
        pop esi
        pop ebp
        ret
    }
}
__declspec(naked) void __I8D(void) {
    __asm {
        or edx, edx
        js below
        or ecx, ecx
        js by_negative
        jmp __U8D
    by_negative:
        neg ecx
        neg ebx
        sbb ecx, 0
        call __U8D
        neg edx
        neg eax
        sbb edx, 0
        ret
    below:
        neg edx
        neg eax
        sbb edx, 0
        or ecx, ecx
        jns by_positive
        neg ecx
        neg ebx
        sbb ecx, 0
        call __U8D
        neg ecx
        neg ebx
        sbb ecx, 0
        ret
    by_positive:
        call __U8D
        neg ecx
        neg ebx
        sbb ecx, 0
        neg edx
        neg eax
        sbb edx, 0
        ret
    }
}
#define SW_MULTIPLY              \
    __asm { push eax }           \
    __asm { push edx }           \
    __asm { mul ecx }            \
    __asm { mov ecx, eax }       \
    __asm { pop eax }            \
    __asm { mul ebx }            \
    __asm { add ecx, eax }       \
    __asm { pop eax }            \
    __asm { mul ebx }            \
    __asm { add edx, ecx }       \
    __asm { ret }
__declspec(naked) void __U8M(void) { SW_MULTIPLY }
__declspec(naked) void __I8M(void) { SW_MULTIPLY }
/* edx:eax by bl */
__declspec(naked) void __U8LS(void) {
    __asm {
        mov ecx, ebx
        test cl, 32
        jnz far_
        shld edx, eax, cl
        shl eax, cl
        ret
    far_:
        mov edx, eax
        xor eax, eax
        shl edx, cl
        ret
    }
}
__declspec(naked) void __I8LS(void) {
    __asm { jmp __U8LS }
}
__declspec(naked) void __U8RS(void) {
    __asm {
        mov ecx, ebx
        test cl, 32
        jnz far_
        shrd eax, edx, cl
        shr edx, cl
        ret
    far_:
        mov eax, edx
        xor edx, edx
        shr eax, cl
        ret
    }
}
__declspec(naked) void __I8RS(void) {
    __asm {
        mov ecx, ebx
        test cl, 32
        jnz far_
        shrd eax, edx, cl
        sar edx, cl
        ret
    far_:
        mov eax, edx
        sar edx, 31
        sar eax, cl
        ret
    }
}
/* st(0) without what comes after the point */
__declspec(naked) void __CHP(void) {
    __asm {
        push eax
        push eax
        fnstcw [esp]
        mov eax, [esp]
        or ah, 0ch
        mov 4[esp], eax
        fldcw 4[esp]
        frndint
        fldcw [esp]
        add esp, 4
        pop eax
        ret
    }
}
static const float two_to_63 = 9223372036854775808.0f;
static const float two_to_64 = 18446744073709551616.0f;
/* the double edx:eax as an unsigned edx:eax (sw_to_unsigned has seen to its size) */
__declspec(naked) void __FDU87(void) {
    __asm {
        push edx
        push eax
        fld qword ptr [esp]
        fcom two_to_63
        fnstsw ax
        sahf
        jae high
        call __CHP
        fistp qword ptr [esp]
        pop eax
        pop edx
        ret
    high:
        fsub two_to_63
        fistp qword ptr [esp]
        pop eax
        pop edx
        xor edx, 80000000h
        ret
    }
}
__declspec(naked) void __U8FD7(void) {
    __asm {
        push edx
        push eax
        fild qword ptr [esp]
        or edx, edx
        jns done
        fadd two_to_64
    done:
        fstp qword ptr [esp]
        pop eax
        pop edx
        ret
    }
}
__declspec(naked) void __U8FS7(void) {
    __asm {
        push edx
        push eax
        fild qword ptr [esp]
        or edx, edx
        jns done
        fadd two_to_64
    done:
        fstp dword ptr [esp]
        pop eax
        pop edx
        ret
    }
}
#endif

static void copy_bytes(void* to, const void* from, int n) {
    unsigned* a = (unsigned*)to;
    const unsigned* b = (const unsigned*)from;
    unsigned char* c;
    const unsigned char* d;
    for (; n >= 4; n -= 4) *a++ = *b++;
    c = (unsigned char*)a;
    d = (const unsigned char*)b;
    while (n-- > 0) *c++ = *d++;
}
static void move_bytes(void* to, const void* from, int n) {
    if ((char*)to <= (const char*)from || (char*)to >= (const char*)from + n) copy_bytes(to, from, n);
    else {
        unsigned char* a = (unsigned char*)to + n;
        const unsigned char* b = (const unsigned char*)from + n;
        for (; n >= 4; n -= 4) {
            a -= 4;
            b -= 4;
            *(unsigned*)a = *(const unsigned*)b;
        }
        while (n-- > 0) *--a = *--b;
    }
}
void sw_clear(void* p, int size) {
    unsigned* a = (unsigned*)p;
    unsigned char* c;
    for (; size >= 4; size -= 4) *a++ = 0;
    c = (unsigned char*)a;
    while (size-- > 0) *c++ = 0;
}
static int same_bytes(const char* a, const char* b, int n) {
    for (; n >= 4; n -= 4, a += 4, b += 4)
        if (*(const unsigned*)a != *(const unsigned*)b) return 0;
    while (n-- > 0)
        if (*a++ != *b++) return 0;
    return 1;
}
static int length(const char* s) {
    int n = 0;
    while (s[n] != 0) ++n;
    return n;
}

/* ---- output: kept back until there is enough of it, or someone is to read it */

static char pending[8192];
static int pending_size = 0;
static void* output = NOTHING;
static int output_kind = 0;                             /* 1: a file or a pipe, 2: a console */
static void stop(unsigned code);

static unsigned scalar(const char* s, int size, int at, int* width);
static void write_out(void* file, int console, const char* s, int n) {
    unsigned long done;
    if (!console) {
        while (n > 0 && WriteFile(file, s, (unsigned long)n, &done, NOTHING) && done > 0) {
            s += done;
            n -= (int)done;
        }
        return;
    }
    while (n > 0) {                                     /* a console is given UTF-16, whatever its code page */
        unsigned short wide[512];
        int at = 0, count = 0;
        while (at < n && count < 510) {
            int width;
            const unsigned c = scalar(s, n, at, &width);
            at += width;
            if (c < 0x10000) wide[count++] = (unsigned short)c;
            else {
                wide[count++] = (unsigned short)(0xd800 + ((c - 0x10000) >> 10));
                wide[count++] = (unsigned short)(0xdc00 + ((c - 0x10000) & 0x3ff));
            }
        }
        if (!WriteConsoleW(file, wide, (unsigned long)count, &done, NOTHING)) {
            write_out(file, 0, s, n);
            return;
        }
        s += at;
        n -= at;
    }
}
static void flush(void) {
    const int n = pending_size;
    pending_size = 0;
    if (n > 0) write_out(output, output_kind == 2, pending, n);
}
static void put(const char* s, int n) {
    if (output_kind == 0) {
        unsigned long mode;
        output = GetStdHandle((unsigned long)-11);
        output_kind = GetConsoleMode(output, &mode) ? 2 : 1;
    }
    if (pending_size + n > (int)sizeof pending) flush();
    if (n > (int)sizeof pending) write_out(output, output_kind == 2, s, n);
    else {
        copy_bytes(pending + pending_size, s, n);
        pending_size += n;
    }
}
void sw_print(sw_string* s) {
    if (s != NOTHING) put(s->text, s->size);
    if (output_kind == 2) flush();
}
void sw_print_line(sw_string* s) {
    if (s != NOTHING) put(s->text, s->size);
    put("\n", 1);
    if (output_kind == 2) flush();
}
static void complain(const char* s) {
    unsigned long mode;
    void* file = GetStdHandle((unsigned long)-12);
    write_out(file, GetConsoleMode(file, &mode), s, length(s));
}

/* ---- memory: small objects come from lists by size, large ones from Windows */

enum { STEP = 16, LISTS = 33, CHUNK = 65536 };
static void* heap = NOTHING;
static void* lists[LISTS];
static char* chunk = NOTHING;
static int chunk_left = 0;
static int living = 0;

static void no_memory(void) {
    flush();
    complain("Fatal error: there is no memory left\n");
    ExitProcess(3);
}
static sw_obj* allocate(sw_type* type, sw_uint size) {
    sw_obj* o;
    int list = 0;
    if (size <= STEP * (LISTS - 1)) {
        list = ((int)size + STEP - 1) / STEP;
        o = (sw_obj*)lists[list];
        if (o != NOTHING) lists[list] = *(void**)o;
        else {
            const int n = list * STEP;
            if (chunk_left < n) {
                chunk = (char*)HeapAlloc(heap, 0, CHUNK);
                if (chunk == NOTHING) no_memory();
                chunk_left = CHUNK;
            }
            o = (sw_obj*)chunk;
            chunk += n;
            chunk_left -= n;
        }
    } else {
        if (size > 0x7ff00000) no_memory();
        o = (sw_obj*)HeapAlloc(heap, 0, (SW_SIZE)size);
        if (o == NOTHING) no_memory();
    }
    ++living;
    o->type = type;
    o->rc = 1;
    o->weak = 0;
    o->room = list;
    return o;
}
static void give_back(sw_obj* o) {
    const int list = o->room;
    --living;
    if (list == 0) HeapFree(heap, 0, o);
    else {
        *(void**)o = lists[list];
        lists[list] = o;
    }
}

sw_type sw_string_type = {"String", "String", 0, 0, 0, SW_OTHER};
sw_type sw_function_type = {"(Function)", "(Function)", 0, 0, 0, SW_OTHER};
static void drop_weak_box(void* box) { sw_weak_release(((sw_weak_box*)box)->value); }
sw_type sw_weak_box_type = {"weak", "weak", 0, sizeof(sw_weak_box), 0, SW_OTHER, 0, 0, drop_weak_box};
void sw_drop_pointer_box(void* box) { sw_release(((sw_weak_box*)box)->value); }

sw_obj* sw_new(sw_type* type) {
    sw_obj* o = allocate(type, (sw_uint)type->size);
    sw_clear(o + 1, type->size - (int)sizeof(sw_obj));
    return o;
}
void sw_end(sw_obj* o) {
    sw_type* t = o->type;
    if (t->drop != 0) {
        o->rc = SW_ENDING;                              /* (its deinit may count it, but not end it again) */
        if (t->kind == SW_BUFFER) {
            char* at = (char*)((sw_buffer*)o + 1);
            int n = ((sw_buffer*)o)->count;
            for (; n > 0; --n, at += t->value_size) t->drop(at);
        } else t->drop(o);
    }
    o->rc = 0;
    if (o->weak == 0) give_back(o);
}

static int alive(sw_obj* o) { return o->rc > 0 && (o->rc < SW_ENDING / 2 || o->rc >= SW_FOREVER); }
sw_obj* sw_weak_make(void* object) {
    sw_weak_retain(object);
    return (sw_obj*)object;
}
sw_obj* sw_weak_load(sw_obj* o) {
    if (o == NOTHING || !alive(o)) return (sw_obj*)NOTHING;
    sw_retain(o);
    return o;
}
static void fault(const char* message);
sw_obj* sw_unowned_load(sw_obj* o) {
    if (o != NOTHING && !alive(o)) fault("Attempted to read an unowned reference but the object was already deallocated");
    sw_retain(o);
    return o;
}
void sw_weak_retain(void* o) {
    if (o != NOTHING && ((sw_obj*)o)->rc < SW_FOREVER) ++((sw_obj*)o)->weak;
}
void sw_weak_release(void* p) {
    sw_obj* o = (sw_obj*)p;
    if (o != NOTHING && o->rc < SW_FOREVER && --o->weak == 0 && o->rc == 0) give_back(o);
}
void sw_weak_store(sw_obj** place, void* object) {
    sw_obj* before = *place;
    *place = sw_weak_make(object);
    sw_weak_release(before);
}

/* ---- buffers */

sw_buffer* sw_buffer_make(sw_type* type, sw_int capacity) {
    sw_buffer* b;
    if (capacity <= 0) return (sw_buffer*)NOTHING;
    if (capacity > 0x7fffffff) no_memory();
    b = (sw_buffer*)allocate(type, sizeof(sw_buffer) + (sw_uint)capacity * (unsigned)type->value_size);
    b->count = 0;
    b->capacity = b->head.room != 0 ? (int)(((unsigned)b->head.room * STEP - (unsigned)sizeof(sw_buffer)) / (unsigned)type->value_size) : (int)capacity;
    return b;
}
void sw_set_count(sw_buffer* b, sw_int count) {
    if (b != NOTHING) b->count = (int)count;
}
int sw_unique(sw_buffer* b) { return b == NOTHING || b->head.rc == 1; }
void sw_move(sw_buffer* to, sw_int at, sw_buffer* from, sw_int from_at, sw_int count, int size) {
    if (count > 0) move_bytes((char*)(to + 1) + (int)at * size, (char*)(from + 1) + (int)from_at * size, (int)count * size);
}

/* ---- strings */

static sw_string* new_string(int size, int room) {      /* its text is the caller's to write */
    sw_string* s = (sw_string*)allocate(&sw_string_type, sizeof(sw_string) - 8 + (sw_uint)room + 1);
    s->size = size;
    s->room = s->head.room != 0 ? s->head.room * STEP - (int)sizeof(sw_string) + 7 : room;
    s->text[size] = 0;
    return s;
}
static sw_string* string_of(const char* text, int size) {
    sw_string* s;
    if (size <= 0) return (sw_string*)NOTHING;
    s = new_string(size, size);
    copy_bytes(s->text, text, size);
    return s;
}
static void add(sw_string** place, const char* text, int n) {
    sw_string* s = *place;
    int size, room;
    if (n <= 0) return;
    size = s != NOTHING ? s->size : 0;
    if (n > 0x7fffffff - 64 - size) no_memory();
    if (s == NOTHING || s->head.rc != 1 || s->room < size + n) {
        sw_string* bigger;
        room = size + n;
        if (s != NOTHING && room < size * 2 && size < 0x20000000) room = size * 2;
        bigger = new_string(size + n, room);
        if (s != NOTHING) copy_bytes(bigger->text, s->text, size);
        copy_bytes(bigger->text + size, text, n);       /* (before the old one goes: `s += s`) */
        *place = bigger;
        sw_release(s);
        return;
    }
    copy_bytes(s->text + size, text, n);
    s->size = size + n;
    s->text[size + n] = 0;
}
void sw_string_append(sw_string** place, sw_string* t) {
    if (t == NOTHING) return;
    if (*place == NOTHING) {
        sw_retain(t);
        *place = t;
    } else add(place, t->text, t->size);
}
int sw_string_equal(sw_string* a, sw_string* b) {
    if (a == b) return 1;
    if (a == NOTHING) return b->size == 0;
    if (b == NOTHING) return a->size == 0;
    return a->size == b->size && same_bytes(a->text, b->text, a->size);
}
int sw_string_less(sw_string* a, sw_string* b) {
    const int m = a != NOTHING ? a->size : 0, n = b != NOTHING ? b->size : 0;
    int i;
    for (i = 0; i < m && i < n; ++i)
        if (a->text[i] != b->text[i]) return (unsigned char)a->text[i] < (unsigned char)b->text[i];
    return m < n;
}
sw_int sw_string_size(sw_string* s) { return s != NOTHING ? s->size : 0; }
static void text_fault(void) { fault("String index is out of bounds"); }
unsigned char sw_string_byte(sw_string* s, sw_int at) {
    if (s == NOTHING || (sw_uint)at >= (sw_uint)(sw_int)s->size) fault("Index out of range");
    return (unsigned char)s->text[(int)at];
}
sw_string* sw_string_part(sw_string* s, sw_int from, sw_int to) {
    if (from < 0 || to < from || to > sw_string_size(s)) text_fault();
    if (from == to) return (sw_string*)NOTHING;
    if (from == 0 && to == s->size) {
        sw_retain(s);
        return s;
    }
    return string_of(s->text + (int)from, (int)(to - from));
}
sw_int sw_string_find(sw_string* s, sw_string* what, sw_int from) {
    const int size = s != NOTHING ? s->size : 0, n = what != NOTHING ? what->size : 0;
    int i;
    if (n == 0) return from <= size ? from : -1;
    for (i = (int)from; i <= size - n; ++i)
        if (s->text[i] == what->text[0] && same_bytes(s->text + i, what->text, n)) return i;
    return -1;
}

/* one scalar of UTF-8; what is not UTF-8 is U+FFFD, a byte at a time */
static unsigned scalar(const char* s, int size, int at, int* width) {
    const unsigned char* p = (const unsigned char*)s + at;
    const unsigned c = p[0];
    int n, i;
    unsigned v;
    *width = 1;
    if (c < 0x80) return c;
    if (c >= 0xc2 && c < 0xe0) n = 2, v = c & 0x1f;
    else if (c >= 0xe0 && c < 0xf0) n = 3, v = c & 0x0f;
    else if (c >= 0xf0 && c < 0xf5) n = 4, v = c & 0x07;
    else return 0xfffd;
    if (at + n > size) return 0xfffd;
    for (i = 1; i < n; ++i) {
        if ((p[i] & 0xc0) != 0x80) return 0xfffd;
        v = v << 6 | (p[i] & 0x3f);
    }
    if ((n == 3 && (v < 0x800 || (v >= 0xd800 && v < 0xe000))) || (n == 4 && (v < 0x10000 || v > 0x10ffff))) return 0xfffd;
    *width = n;
    return v;
}
static int write_scalar(char* to, unsigned v) {
    if (v < 0x80) {
        to[0] = (char)v;
        return 1;
    }
    if (v < 0x800) {
        to[0] = (char)(0xc0 | v >> 6);
        to[1] = (char)(0x80 | (v & 0x3f));
        return 2;
    }
    if (v < 0x10000) {
        to[0] = (char)(0xe0 | v >> 12);
        to[1] = (char)(0x80 | (v >> 6 & 0x3f));
        to[2] = (char)(0x80 | (v & 0x3f));
        return 3;
    }
    to[0] = (char)(0xf0 | v >> 18);
    to[1] = (char)(0x80 | (v >> 12 & 0x3f));
    to[2] = (char)(0x80 | (v >> 6 & 0x3f));
    to[3] = (char)(0x80 | (v & 0x3f));
    return 4;
}
static int extends(unsigned c) {                        /* belongs to the character before it */
    return (c >= 0x300 && c <= 0x36f) || (c >= 0x483 && c <= 0x489) || (c >= 0x591 && c <= 0x5bd) || (c >= 0x64b && c <= 0x65f) || (c >= 0x93a && c <= 0x94f && c != 0x93d) || (c >= 0x1ab0 && c <= 0x1aff) || (c >= 0x1dc0 && c <= 0x1dff) || c == 0x200c || c == 0x200d || (c >= 0x20d0 && c <= 0x20ff) || (c >= 0x3099 && c <= 0x309a) || (c >= 0xfe00 && c <= 0xfe0f) || (c >= 0xfe20 && c <= 0xfe2f) || (c >= 0x1f3fb && c <= 0x1f3ff) || (c >= 0xe0020 && c <= 0xe007f);
}
static int is_picture(unsigned c) { return (c >= 0x2190 && c <= 0x2bff) || (c >= 0x1f000 && c <= 0x1faff) || c == 0xa9 || c == 0xae; }
static int is_flag_letter(unsigned c) { return c >= 0x1f1e6 && c <= 0x1f1ff; }
static int next_character(const char* s, int size, int at) {
    int width;
    unsigned c, first;
    if (at + 1 < size && !((s[at] | s[at + 1]) & 0x80)) return at + (s[at] == '\r' && s[at + 1] == '\n' ? 2 : 1);
    first = c = scalar(s, size, at, &width);
    at += width;
    if (first < 32) return at;
    if (is_flag_letter(first) && at < size && is_flag_letter(scalar(s, size, at, &width))) at += width;
    while (at < size) {
        const unsigned next = scalar(s, size, at, &width);
        const int joined = c == 0x200d && is_picture(next) && is_picture(first);
        const int syllable = (c >= 0x1100 && c <= 0x115f && ((next >= 0x1100 && next <= 0x11a7) || (next >= 0xac00 && next <= 0xd7a3))) || (((c >= 0x1160 && c <= 0x11ff) || (c >= 0xac00 && c <= 0xd7a3)) && next >= 0x1160 && next <= 0x11ff);
        if (!extends(next) && !joined && !syllable) break;
        c = next;
        at += width;
    }
    return at;
}
sw_int sw_string_count(sw_string* s) {
    int at = 0, n = 0;
    if (s == NOTHING) return 0;
    while (at < s->size) {
        at = next_character(s->text, s->size, at);
        ++n;
    }
    return n;
}
sw_int sw_string_next(sw_string* s, sw_int at) {
    if (at < 0 || at >= sw_string_size(s)) text_fault();
    return next_character(s->text, s->size, (int)at);
}
sw_int sw_string_before(sw_string* s, sw_int place) {
    const int at = (int)place;
    int from, next;
    if (place <= 0 || place > sw_string_size(s)) text_fault();
    if (at == 1) return 0;
    if (!((s->text[at - 1] | s->text[at - 2]) & 0x80) && s->text[at - 1] != '\n') return at - 1;
    /* from the last place where a character certainly begins */
    from = at - 1;
    while (from > 0 && ((s->text[from] & 0x80) || (s->text[from - 1] & 0x80) || s->text[from] == '\n')) --from;
    while ((next = next_character(s->text, s->size, from)) < at) from = next;
    return from;
}
unsigned sw_scalar_at(sw_string* s, sw_int at) {
    int width;
    if (at < 0 || at >= sw_string_size(s)) text_fault();
    return scalar(s->text, s->size, (int)at, &width);
}
sw_int sw_scalar_after(sw_string* s, sw_int at) {
    int width;
    if (at < 0 || at >= sw_string_size(s)) text_fault();
    (void)scalar(s->text, s->size, (int)at, &width);
    return at + width;
}
sw_string* sw_scalar_text(unsigned value) {
    char text[4];
    return string_of(text, write_scalar(text, value));
}
sw_string* sw_string_of_bytes(unsigned char* bytes, sw_int count) {
    sw_string* out = (sw_string*)NOTHING;
    int at = 0, good = 0, width;
    const int size = (int)count;
    while (at < size) {                                 /* what is not UTF-8 is written as U+FFFD */
        if (scalar((const char*)bytes, size, at, &width) == 0xfffd && width == 1) {
            add(&out, (const char*)bytes + good, at - good);
            add(&out, "\357\277\275", 3);
            good = at + 1;
        }
        at += width;
    }
    add(&out, (const char*)bytes + good, size - good);
    return out;
}
unsigned char sw_string_is_utf8(sw_string* s) {         /* (sw_string_of_bytes left U+FFFD where it was not) */
    int at = 0, width;
    if (s == NOTHING) return 1;
    for (; at < s->size; at += width)
        if (scalar(s->text, s->size, at, &width) == 0xfffd) return 0;
    return 1;
}
static unsigned upper(unsigned c) {
    if (c < 0x80) return c >= 'a' && c <= 'z' ? c - 32 : c;
    if ((c >= 0xe0 && c <= 0xfe && c != 0xf7)) return c - 32;
    if (c == 0xff) return 0x178;
    if (c == 0xb5) return 0x39c;
    if ((c >= 0x100 && c <= 0x137 && c != 0x131) || (c >= 0x14a && c <= 0x177)) return c & ~1u;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e)) return (c & 1) ? c : c - 1;
    if (c == 0x131) return 'I';
    if (c >= 0x3b1 && c <= 0x3c9) return c == 0x3c2 ? 0x3a3 : c - 32;
    if (c == 0x3ac) return 0x386;
    if (c >= 0x3ad && c <= 0x3af) return c - 37;
    if (c == 0x3cc) return 0x38c;
    if (c == 0x3cd || c == 0x3ce) return c - 63;
    if (c >= 0x430 && c <= 0x44f) return c - 32;
    if (c >= 0x450 && c <= 0x45f) return c - 80;
    if (c >= 0x460 && c <= 0x481) return c & ~1u;
    if (c >= 0x1e00 && c <= 0x1e95) return c & ~1u;
    return c;
}
static unsigned lower(unsigned c) {
    if (c < 0x80) return c >= 'A' && c <= 'Z' ? c + 32 : c;
    if ((c >= 0xc0 && c <= 0xde && c != 0xd7)) return c + 32;
    if (c == 0x178) return 0xff;
    if ((c >= 0x100 && c <= 0x137 && c != 0x130) || (c >= 0x14a && c <= 0x177)) return c | 1;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e)) return (c & 1) ? c + 1 : c;
    if (c >= 0x391 && c <= 0x3a9) return c + 32;
    if (c == 0x386) return 0x3ac;
    if (c >= 0x388 && c <= 0x38a) return c + 37;
    if (c == 0x38c) return 0x3cc;
    if (c == 0x38e || c == 0x38f) return c + 63;
    if (c >= 0x410 && c <= 0x42f) return c + 32;
    if (c >= 0x400 && c <= 0x40f) return c + 80;
    if (c >= 0x460 && c <= 0x481) return c | 1;
    if (c >= 0x1e00 && c <= 0x1e95) return c | 1;
    return c;
}
static sw_string* in_case(sw_string* s, int up) {
    sw_string* out = (sw_string*)NOTHING;
    char text[260];
    int at = 0, n = 0, width;
    if (s == NOTHING) return out;
    while (at < s->size) {
        const unsigned c = scalar(s->text, s->size, at, &width);
        at += width;
        if (up && c == 0xdf) {
            text[n++] = 'S';
            text[n++] = 'S';
        } else n += write_scalar(text + n, up ? upper(c) : lower(c));
        if (n >= 250) {
            add(&out, text, n);
            n = 0;
        }
    }
    add(&out, text, n);
    return out;
}
sw_string* sw_string_upper(sw_string* s) { return in_case(s, 1); }
sw_string* sw_string_lower(sw_string* s) { return in_case(s, 0); }

static void quote(sw_string** out, sw_string* s) {
    static const char digits[] = "0123456789ABCDEF";
    int i, from = 0;
    add(out, "\"", 1);
    if (s != NOTHING) {
        for (i = 0; i < s->size; ++i) {
            const unsigned char c = (unsigned char)s->text[i];
            char text[8];
            int n = 0;
            if (c >= 32 && c != '"' && c != '\\' && c != 127) continue;
            text[n++] = '\\';
            if (c == '\n') text[n++] = 'n';
            else if (c == '\t') text[n++] = 't';
            else if (c == '\r') text[n++] = 'r';
            else if (c == 0) text[n++] = '0';
            else if (c == '"' || c == '\\') text[n++] = (char)c;
            else {
                text[n++] = 'u';
                text[n++] = '{';
                if (c >= 16) text[n++] = digits[c >> 4];
                text[n++] = digits[c & 15];
                text[n++] = '}';
            }
            add(out, s->text + from, i - from);
            add(out, text, n);
            from = i + 1;
        }
        add(out, s->text + from, s->size - from);
    }
    add(out, "\"", 1);
}
sw_string* sw_string_quoted(sw_string* s) {
    sw_string* out = (sw_string*)NOTHING;
    quote(&out, s);
    return out;
}

/* ---- numbers as text */

static int unsigned_text(char* end, sw_uint v) {        /* written before `end`; its length */
    char* p = end;
    unsigned low;
    while (v >> 32 != 0) {
        const sw_uint rest = v / 1000000000u;
        int i;
        low = (unsigned)(v - rest * 1000000000u);
        for (i = 0; i < 9; ++i) {
            *--p = (char)('0' + low % 10);
            low /= 10;
        }
        v = rest;
    }
    low = (unsigned)v;
    do {
        *--p = (char)('0' + low % 10);
        low /= 10;
    } while (low != 0);
    return (int)(end - p);
}
static void add_unsigned(sw_string** out, sw_uint v, int negative) {
    char text[24];
    int n = unsigned_text(text + 24, v);
    if (negative) text[24 - ++n] = '-';
    add(out, text + 24 - n, n);
}
static void add_signed(sw_string** out, sw_int v) { add_unsigned(out, v < 0 ? 0 - (sw_uint)v : (sw_uint)v, v < 0); }
sw_string* sw_integer_text(sw_uint v, unsigned char negative, sw_int radix, unsigned char uppercase) {
    sw_string* out = (sw_string*)NOTHING;
    char text[72];
    int n = 72;
    const unsigned base = (unsigned)radix;
    if (radix < 2 || radix > 36) fault("Radix must be between 2 and 36");
    do {
        const unsigned d = (unsigned)(v % base);
        v /= base;
        text[--n] = (char)(d < 10 ? '0' + d : (uppercase ? 'A' : 'a') + d - 10);
    } while (v != 0);
    if (negative) text[--n] = '-';
    add(&out, text + n, 72 - n);
    return out;
}

/* A number as large as it needs to be: the exact value of a double has up to 767 digits. */
enum { PARTS = 160 };
typedef struct {
    int n;
    unsigned part[PARTS];
} big;
static void big_set(big* b, sw_uint v) {
    b->n = 0;
    while (v != 0) {
        b->part[b->n++] = (unsigned)v;
        v >>= 32;
    }
}
static void big_scale(big* b, unsigned by, unsigned plus) {
    sw_uint carry = plus;
    int i;
    for (i = 0; i < b->n; ++i) {
        carry += (sw_uint)b->part[i] * by;
        b->part[i] = (unsigned)carry;
        carry >>= 32;
    }
    if (carry != 0 && b->n < PARTS) b->part[b->n++] = (unsigned)carry;
}
static void big_scale_5(big* b, int times) {
    for (; times >= 13; times -= 13) big_scale(b, 1220703125u, 0);
    while (times-- > 0) big_scale(b, 5, 0);
}
static void big_shift(big* b, int bits) {
    const int whole = bits / 32, rest = bits % 32;
    int i;
    if (b->n == 0) return;
    if (whole > 0) {
        for (i = b->n - 1; i >= 0; --i) b->part[i + whole] = b->part[i];
        for (i = 0; i < whole; ++i) b->part[i] = 0;
        b->n += whole;
    }
    if (rest > 0) {
        unsigned carry = 0;
        for (i = whole; i < b->n; ++i) {
            const unsigned x = b->part[i];
            b->part[i] = x << rest | carry;
            carry = x >> (32 - rest);
        }
        if (carry != 0) b->part[b->n++] = carry;
    }
}
static int big_compare(const big* a, const big* b) {
    int i;
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    for (i = a->n - 1; i >= 0; --i)
        if (a->part[i] != b->part[i]) return a->part[i] < b->part[i] ? -1 : 1;
    return 0;
}
static unsigned big_take(big* b) {                      /* divides by 10^9 and gives what is left over */
    sw_uint rest = 0;
    int i;
    for (i = b->n - 1; i >= 0; --i) {
        rest = rest << 32 | b->part[i];
        b->part[i] = (unsigned)(rest / 1000000000u);
        rest -= (sw_uint)b->part[i] * 1000000000u;
    }
    while (b->n > 0 && b->part[b->n - 1] == 0) --b->n;
    return (unsigned)rest;
}

sw_uint sw_double_bits(double x) { return *(sw_uint*)(void*)&x; }
double sw_double_of_bits(sw_uint x) { return *(double*)(void*)&x; }
unsigned sw_float_bits(float x) { return *(unsigned*)(void*)&x; }
float sw_float_of_bits(unsigned x) { return *(float*)(void*)&x; }

/* The value of a double, exactly: 0.d1d2d3... * 10^point. Gives how many digits. */
static int exact_digits(double x, char* digits, int* point) {
    static big b;
    const sw_uint bits = sw_double_bits(x);
    const int e = (int)(bits >> 52 & 0x7ff);
    const sw_uint m = (bits & 0xfffffffffffffull) | (e != 0 ? 0x10000000000000ull : 0);
    int power = (e != 0 ? e : 1) - 1075, n = 0, i, from = 0;
    static char text[1200];
    char* p = text + sizeof text;
    if (m == 0) {
        digits[0] = '0';
        *point = 1;
        return 1;
    }
    big_set(&b, m);
    if (power >= 0) big_shift(&b, power);
    else big_scale_5(&b, -power);                       /* m / 2^k is m * 5^k / 10^k */
    while (b.n > 0) {
        unsigned low = big_take(&b);
        for (i = 0; i < 9; ++i) {
            *--p = (char)('0' + low % 10);
            low /= 10;
        }
    }
    while (p[from] == '0') ++from;
    n = (int)(text + sizeof text - p) - from;
    *point = power < 0 ? n + power : n;
    while (n > 1 && p[from + n - 1] == '0') --n;
    copy_bytes(digits, p + from, n);
    return n;
}
/* leaves `want` digits, the nearest; up: the next one away from 0 */
static int round_digits(char* digits, int n, int* point, int want, int up) {
    int i, more;
    if (want >= n) return n;
    if (want < 0) {
        digits[0] = '0';
        *point = 1;
        return 0;
    }
    more = up || digits[want] > '5' || (digits[want] == '5' && (want + 1 < n || (want > 0 && ((digits[want - 1] - '0') & 1))));
    n = want;
    if (more) {
        for (i = want - 1; i >= 0 && digits[i] == '9'; --i) digits[i] = '0';
        if (i >= 0) ++digits[i];
        else {
            for (i = want; i > 0; --i) digits[i] = digits[i - 1];
            digits[0] = '1';
            ++*point;
            n = want + 1;
        }
    }
    return n;
}

static const double tens[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};

/* 0.d1d2... * 10^point as the nearest double */
static double from_digits(const char* digits, int n, int point) {
    static big a, b;
    volatile double x = 0;
    sw_uint first = 0;
    int i, e;
    while (n > 0 && digits[0] == '0') {
        ++digits;
        --n;
        --point;
    }
    while (n > 0 && digits[n - 1] == '0') --n;
    if (n == 0 || point < -330) return 0;
    if (point > 310) return sw_double_of_bits(0x7ff0000000000000ull);
    for (i = 0; i < n && i < 18; ++i) first = first * 10 + (unsigned)(digits[i] - '0');
    e = point - i;
    x = (double)(sw_int)first;
    if (n <= 15 && e >= -22 && e <= 22) {
        if (e < 0) x /= tens[-e];
        else x *= tens[e];
        return x;
    }
    for (; e > 0; e -= i) x *= tens[i = e > 22 ? 22 : e];
    for (; e < 0; e += i) x /= tens[i = -e > 22 ? 22 : -e];
    if (n > 780) n = 780;                               /* (more digits than any halfway point has) */
    /* near it: its neighbours are looked at until it is the nearest */
    for (;;) {
        sw_uint bits = sw_double_bits(x);
        sw_uint m;
        int power, side, down;
        if (bits >= 0x7ff0000000000000ull) x = sw_double_of_bits(bits = 0x7fefffffffffffffull);
        m = bits & 0xfffffffffffffull;
        power = (int)(bits >> 52);
        if (power != 0) m |= 0x10000000000000ull;
        else power = 1;
        power -= 1075;
        for (side = 0; side < 2; ++side) {              /* halfway to the one below, then to the one above */
            int c, ten = point - n, two;
            down = side == 0;
            if (down && bits == 0) continue;
            big_set(&a, 0);
            for (i = 0; i < n; ++i) {
                if (a.n == 0) big_set(&a, (sw_uint)(digits[i] - '0'));
                else big_scale(&a, 10, (unsigned)(digits[i] - '0'));
            }
            two = power - 1;
            if (down && m == 0x10000000000000ull && power > -1074) {
                big_set(&b, 4 * m - 1);
                two = power - 2;
            } else big_set(&b, down ? 2 * m - 1 : 2 * m + 1);
            /* a * 10^ten against b * 2^two */
            if (ten >= 0) big_scale_5(&a, ten);
            else big_scale_5(&b, -ten);
            two -= ten;
            if (two >= 0) big_shift(&b, two);
            else big_shift(&a, -two);
            c = big_compare(&a, &b);
            if (down ? c < 0 || (c == 0 && (m & 1)) : c > 0 || (c == 0 && (m & 1))) break;
        }
        if (side == 2) return x;
        x = sw_double_of_bits(down ? bits - 1 : bits + 1);
        if (!down && bits == 0x7fefffffffffffffull) return x;
    }
}

/* The fewest digits that read back as the same number. */
static int short_digits(double x, int single, char* digits, int* point) {
    static char all[800];
    const int least = single ? 6 : 15, most = single ? 9 : 17;
    int n, want, k, exact;
    /* most numbers have a few places after the point */
    if (x < 1e15 && x >= 1e-3) {
        for (k = 0; k <= 12; ++k) {
            volatile double scaled = x * tens[k], back;
            sw_int whole;
            volatile float small;
            if (scaled >= (single ? 1e6 : 1e15)) break;
            whole = (sw_int)(scaled + 0.5);
            back = (double)whole / tens[k];
            small = (float)back;
            if (single ? small == (float)x : back == x) {
                char text[24];
                n = unsigned_text(text + 24, (sw_uint)whole);
                copy_bytes(digits, text + 24 - n, n);
                *point = n - k;
                while (n > 1 && digits[n - 1] == '0') --n;
                return n;
            }
        }
    }
    exact = exact_digits(x, all, point);
    want = x < (single ? 1.2e-38 : 2.3e-308) ? 1 : least;
    for (;; ++want) {
        int up;
        for (up = 0; up < 2; ++up) {
            int at = *point;
            volatile double back;                       /* (volatile: not in a register, which holds more digits) */
            volatile float small;
            copy_bytes(digits, all, exact < 24 ? exact : 24);
            if (exact > 24) digits[24] = '1';           /* (only whether something follows matters) */
            n = round_digits(digits, exact > 24 ? 25 : exact, &at, want, up);
            back = from_digits(digits, n, at);
            small = (float)back;
            if (want >= most || (single ? small == (float)x : back == x)) {
                while (n > 1 && digits[n - 1] == '0') --n;
                *point = at;
                return n;
            }
        }
    }
}
static int special(double x, char* text) {              /* "nan", "inf"; 0: a number */
    const sw_uint bits = sw_double_bits(x);
    int n = 0;
    if ((bits & 0x7ff0000000000000ull) != 0x7ff0000000000000ull) return 0;
    if (bits & 0xfffffffffffffull) {
        copy_bytes(text, "nan", 3);
        return 3;
    }
    if (bits >> 63) text[n++] = '-';
    copy_bytes(text + n, "inf", 3);
    return n + 3;
}
static int exponent_text(char* text, int e) {
    int n = 0;
    text[n++] = e < 0 ? '-' : '+';
    if (e < 0) e = -e;
    if (e >= 100) text[n++] = (char)('0' + e / 100);
    text[n++] = (char)('0' + e / 10 % 10);
    text[n++] = (char)('0' + e % 10);
    return n;
}
static void add_float(sw_string** out, double x, int single) {
    char text[64], digits[40];
    int n = special(x, text), count, point, i;
    if (n > 0) {
        add(out, text, n);
        return;
    }
    if (sw_double_bits(x) >> 63) {
        text[n++] = '-';
        x = -x;
    }
    if (x == 0) {
        copy_bytes(text + n, "0.0", 3);
        add(out, text, n + 3);
        return;
    }
    count = short_digits(x, single, digits, &point);
    if (x <= (single ? 16777216.0 : 18014398509481984.0) && point > -4) {
        if (point <= 0) {
            text[n++] = '0';
            text[n++] = '.';
            for (i = point; i < 0; ++i) text[n++] = '0';
            for (i = 0; i < count; ++i) text[n++] = digits[i];
        } else {
            for (i = 0; i < point; ++i) text[n++] = i < count ? digits[i] : '0';
            text[n++] = '.';
            if (count <= point) text[n++] = '0';
            for (; i < count; ++i) text[n++] = digits[i];
        }
    } else {
        text[n++] = digits[0];
        if (count > 1) text[n++] = '.';
        for (i = 1; i < count; ++i) text[n++] = digits[i];
        text[n++] = 'e';
        n += exponent_text(text + n, point - 1);
    }
    add(out, text, n);
}
sw_string* sw_fixed_text(double x, sw_int decimals, unsigned char form) {
    static char digits[800];
    sw_string* out = (sw_string*)NOTHING;
    char text[16];
    int n = special(x, text), point, i, places = decimals > 1000 ? 1000 : (int)decimals;
    const int capital = form < 'a', kind = capital ? form + 32 : form;
    int trims = 0, exponent = kind == 'e';
    if (n > 0) {
        add(&out, text, n);
        return out;
    }
    n = exact_digits(x, digits, &point);
    if (kind == 'g') {
        if (places == 0) places = 1;
        n = round_digits(digits, n, &point, places, 0);
        trims = 1;
        exponent = x != 0 && (point - 1 < -4 || point - 1 >= places);
        while (n > 1 && digits[n - 1] == '0') --n;
        places = exponent ? n - 1 : n - point;
        if (places < 0) places = 0;
    } else if (kind == 'e') n = round_digits(digits, n, &point, places + 1, 0);
    else {
        n = round_digits(digits, n, &point, point + places, 0);
        if (n == 0) {
            digits[0] = '0';
            n = 1;
            point = 1;
        }
    }
    (void)trims;
    if (exponent) {
        add(&out, digits, 1);
        if (places > 0) add(&out, ".", 1);
        for (i = 1; i <= places; ++i) add(&out, i < n ? digits + i : "0", 1);
        text[0] = capital ? 'E' : 'e';
        add(&out, text, 1 + exponent_text(text + 1, x != 0 ? point - 1 : 0));
        return out;
    }
    if (point <= 0) add(&out, "0", 1);
    for (i = 0; i < point; ++i) add(&out, i < n ? digits + i : "0", 1);
    if (places > 0) add(&out, ".", 1);
    for (i = 0; i < places; ++i) add(&out, point + i >= 0 && point + i < n ? digits + point + i : "0", 1);
    return out;
}

static int is_word(const char* s, int n, const char* word) {
    int i;
    if (n != length(word)) return 0;
    for (i = 0; i < n; ++i)
        if (((unsigned char)s[i] | 32) != (unsigned char)word[i]) return 0;
    return 1;
}
/* `text` as a number; 0: it is none */
static int parse(sw_string* text, double* value) {
    static char digits[800];
    const char* s;
    int n, i = 0, count = 0, point = 0, any = 0, negative = 0, dot = 0;
    *value = 0;
    if (text == NOTHING) return 0;
    s = text->text;
    n = text->size;
    if (i < n && (s[i] == '-' || s[i] == '+')) negative = s[i++] == '-';
    if (is_word(s + i, n - i, "inf") || is_word(s + i, n - i, "infinity")) *value = sw_double_of_bits(0x7ff0000000000000ull);
    else if (is_word(s + i, n - i, "nan")) *value = sw_double_of_bits(0x7ff8000000000000ull);
    else if (i + 2 < n && s[i] == '0' && (s[i + 1] | 32) == 'x') {
        for (i += 2; i < n; ++i) {
            const int c = s[i] | 32;
            if (s[i] >= '0' && s[i] <= '9') *value = *value * 16 + (s[i] - '0');
            else if (c >= 'a' && c <= 'f') *value = *value * 16 + (c - 'a' + 10);
            else return 0;
        }
    } else {
        for (; i < n; ++i) {
            const char c = s[i];
            if (c == '.' && !dot) {
                dot = 1;
                continue;
            }
            if (c < '0' || c > '9') break;
            any = 1;
            if (count == 0 && c == '0') {
                if (dot) --point;
                continue;
            }
            if (count < 780) digits[count++] = c;
            else if (c != '0') digits[779] = '1';
            if (!dot) ++point;
        }
        if (!any) return 0;
        if (i < n && (s[i] | 32) == 'e') {
            int e = 0, below = 0, some = 0;
            ++i;
            if (i < n && (s[i] == '-' || s[i] == '+')) below = s[i++] == '-';
            for (; i < n && s[i] >= '0' && s[i] <= '9'; ++i) {
                some = 1;
                if (e < 100000) e = e * 10 + (s[i] - '0');
            }
            if (!some) return 0;
            point += below ? -e : e;
        }
        if (i < n) return 0;
        if (count > 0) *value = from_digits(digits, count, point);
    }
    if (negative) *value = -*value;
    return 1;
}
double sw_parse_double(sw_string* text) {
    double x;
    (void)parse(text, &x);
    return x;
}
unsigned char sw_is_number(sw_string* text) {
    double x;
    return (unsigned char)parse(text, &x);
}

/* ---- what any value can be asked */

void sw_show_text(sw_string** out, char* text) { add(out, text, length(text)); }
typedef void show_function(sw_string** out, void* value, int debug);
void sw_show_some(sw_string** out, sw_buffer* b, sw_int from, sw_int to, void* show, int size) {
    sw_int i;
    for (i = from; i < to; ++i) {
        if (i > from) add(out, ", ", 2);
        ((show_function*)show)(out, (char*)(b + 1) + (int)i * size, 1);
    }
}
void sw_show_items(sw_string** out, sw_buffer* b, void* show, int size) { sw_show_some(out, b, 0, sw_count(b), show, size); }
void sw_show_pairs(sw_string** out, sw_buffer* keys, void* show_key, int key_size, sw_buffer* values, void* show_value, int value_size) {
    int i;
    const int n = sw_count(keys);
    add(out, "[", 1);
    if (n == 0) add(out, ":", 1);
    for (i = 0; i < n; ++i) {
        if (i > 0) add(out, ", ", 2);
        ((show_function*)show_key)(out, (char*)(keys + 1) + i * key_size, 1);
        add(out, ": ", 2);
        ((show_function*)show_value)(out, (char*)(values + 1) + i * value_size, 1);
    }
    add(out, "]", 1);
}
void* sw_value(sw_any* any) { return any->box->type->kind == SW_CLASS ? (void*)&any->box : (void*)(any->box + 1); }
void sw_show_any(sw_string** out, sw_any* any, int debug) {
    if (any->box == 0) add(out, "nil", 3);
    else any->box->type->show(out, sw_value(any), debug);
}
int sw_equal_any(sw_any* a, sw_any* b) {
    if (a->box == b->box) return 1;
    if (a->box == 0 || b->box == 0 || a->box->type != b->box->type || a->box->type->equal == 0) return 0;
    return a->box->type->equal(sw_value(a), sw_value(b));
}
sw_int sw_hash_any(sw_any* any) { return any->box != 0 && any->box->type->hash != 0 ? any->box->type->hash(sw_value(any)) : 0; }
sw_int sw_mix(sw_int state, sw_int x) {                 /* (as the prelude's Hasher does it) */
    sw_uint h = (sw_uint)(state ^ x);
    h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ull;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebull;
    return (sw_int)(h ^ (h >> 31));
}
sw_int sw_hash_pointer(void* p) { return sw_mix(0x1505, (sw_int)sw_object_number(p)); }
sw_uint sw_object_number(void* p) { return (sw_uint)(SW_SIZE)p; }

#define SW_INTEGER(name, type, wide, put_)                                                    \
    void sw_show_##name(sw_string** out, void* v, int debug) {                                \
        (void)debug;                                                                          \
        put_;                                                                                 \
    }                                                                                         \
    int sw_equal_##name(void* a, void* b) { return *(type*)a == *(type*)b; }                  \
    sw_int sw_hash_##name(void* v) { return sw_mix(0x1505, (sw_int)(wide)*(type*)v); }
SW_INTEGER(i8, signed char, sw_int, add_signed(out, *(signed char*)v))
SW_INTEGER(i16, short, sw_int, add_signed(out, *(short*)v))
SW_INTEGER(i32, int, sw_int, add_signed(out, *(int*)v))
SW_INTEGER(i64, sw_int, sw_int, add_signed(out, *(sw_int*)v))
SW_INTEGER(u8, unsigned char, sw_uint, add_unsigned(out, *(unsigned char*)v, 0))
SW_INTEGER(u16, unsigned short, sw_uint, add_unsigned(out, *(unsigned short*)v, 0))
SW_INTEGER(u32, unsigned, sw_uint, add_unsigned(out, *(unsigned*)v, 0))
SW_INTEGER(u64, sw_uint, sw_uint, add_unsigned(out, *(sw_uint*)v, 0))
SW_INTEGER(bool, unsigned char, sw_uint, sw_show_text(out, *(unsigned char*)v ? "true" : "false"))
void sw_show_f64(sw_string** out, void* v, int debug) {
    (void)debug;
    add_float(out, *(double*)v, 0);
}
void sw_show_f32(sw_string** out, void* v, int debug) {
    (void)debug;
    add_float(out, *(float*)v, 1);
}
int sw_equal_f64(void* a, void* b) { return *(double*)a == *(double*)b; }
int sw_equal_f32(void* a, void* b) { return *(float*)a == *(float*)b; }
sw_int sw_hash_f64(void* v) { return sw_mix(0x1505, *(double*)v == 0 ? 0 : (sw_int)sw_double_bits(*(double*)v)); }
sw_int sw_hash_f32(void* v) { return sw_mix(0x1505, *(float*)v == 0 ? 0 : (sw_int)sw_float_bits(*(float*)v)); }
void sw_show_string(sw_string** out, void* v, int debug) {
    if (debug) quote(out, *(sw_string**)v);
    else sw_string_append(out, *(sw_string**)v);
}
int sw_equal_string(void* a, void* b) { return sw_string_equal(*(sw_string**)a, *(sw_string**)b); }
sw_int sw_hash_string(void* v) {
    sw_string* s = *(sw_string**)v;
    unsigned h = 2166136261u, k = 0x9e3779b9u;
    int i;
    if (s != NOTHING)
        for (i = 0; i < s->size; ++i) {
            h = (h ^ (unsigned char)s->text[i]) * 16777619u;
            k = (k + h) * 0x85ebca6bu ^ k >> 15;
        }
    return sw_mix(0x1505, (sw_int)((sw_uint)k << 32 | h));
}
void sw_show_character(sw_string** out, void* v, int debug) { sw_show_string(out, v, debug); }
int sw_equal_character(void* a, void* b) { return sw_equal_string(a, b); }
sw_int sw_hash_character(void* v) { return sw_hash_string(v); }

/* ---- protocols and classes */

static sw_table_of* look_up(sw_type* type, int id) {
    for (; type != 0; type = type->base) {
        sw_table_of* t = type->tables;
        if (t == 0) continue;
        for (; t->id != 0; ++t)
            if (t->id == id) return t;
    }
    return (sw_table_of*)NOTHING;
}
void** sw_find_table(sw_type* type, int id) {
    sw_table_of* t = look_up(type, id);
    return t != 0 ? t->table : (void**)NOTHING;
}
int sw_conforms(sw_type* type, int id) { return look_up(type, id) != 0; }
int sw_derives(sw_type* type, sw_type* base) {
    for (; type != 0; type = type->base)
        if (type == base) return 1;
    return 0;
}
void sw_own_any(sw_any* any) {
    sw_obj* box = any->box;
    sw_obj* mine;
    if (box == 0 || box->type->kind != SW_VALUE || box->rc == 1) return;
    mine = allocate(box->type, (sw_uint)box->type->size);
    copy_bytes(mine + 1, box + 1, box->type->size - (int)sizeof(sw_obj));
    if (box->type->copy != 0) box->type->copy(mine + 1);
    any->box = mine;
    sw_release(box);
}

/* ---- what stops a program */

sw_any sw_error;

static void stop(unsigned code) {
    flush();
    ExitProcess(code);
}
static void die(void) { stop(0xc000001du); }            /* (what a Swift program that traps ends with) */
static void fault(const char* message) {
    flush();
    complain("Fatal error: ");
    complain(message);
    complain("\n");
    die();
}
void sw_fatal(sw_string* kind, sw_string* message) {
    flush();
    if (kind != 0) complain(kind->text);
    if (message != 0) {
        complain(": ");
        complain(message->text);
    }
    complain("\n");
    die();
}
void sw_overflow(void) { fault("arithmetic overflow"); }
void sw_divide_by_zero(void) { fault("Division by zero"); }
void sw_remainder_by_zero(void) { fault("Division by zero in remainder operation"); }
void sw_number_fault(void) { fault("Not enough bits to represent the passed value"); }
void sw_index_fault(void) { fault("Index out of range"); }
void sw_nil_fault(void) { fault("Unexpectedly found nil while unwrapping an Optional value"); }
void sw_range_fault(void) { fault("Range requires lowerBound <= upperBound"); }
void sw_cast_fault(char* to) {
    flush();
    complain("Could not cast value to '");
    complain(to);
    complain("'\n");
    die();
}
static void fault_of_error(const char* what) {
    sw_string* s = (sw_string*)NOTHING;
    sw_show_text(&s, (char*)what);
    sw_show_any(&s, &sw_error, 1);
    fault(s->text);
}
void sw_try_fault(void) { fault_of_error("'try!' expression unexpectedly raised an error: "); }
void sw_uncaught(void) { fault_of_error("Error raised at top level: "); }
void sw_forget_error(void) {
    sw_obj* box = sw_error.box;
    sw_error.box = 0;
    sw_error.table = 0;
    sw_release(box);
}

/* ---- arithmetic */

sw_uint sw_mul_unsigned(sw_uint a, sw_uint b) {
    const unsigned ah = (unsigned)(a >> 32), al = (unsigned)a, bh = (unsigned)(b >> 32), bl = (unsigned)b;
    sw_uint low, high;
    if ((ah | bh) == 0) return (sw_uint)al * bl;
    if (ah != 0 && bh != 0) sw_overflow();
    high = ah != 0 ? (sw_uint)ah * bl : (sw_uint)bh * al;
    if (high >> 32 != 0) sw_overflow();
    low = (sw_uint)al * bl;
    high = (high << 32) + low;
    if (high < low) sw_overflow();
    return high;
}
sw_int sw_mul(sw_int a, sw_int b) {
    sw_uint r;
    if (a == (int)a && b == (int)b) return (sw_int)(int)a * (int)b;
    r = sw_mul_unsigned(a < 0 ? 0 - (sw_uint)a : (sw_uint)a, b < 0 ? 0 - (sw_uint)b : (sw_uint)b);
    if ((a < 0) != (b < 0)) {
        if (r > 0x8000000000000000ull) sw_overflow();
        return (sw_int)(0 - r);
    }
    if (r > 0x7fffffffffffffffull) sw_overflow();
    return (sw_int)r;
}
sw_int sw_shift(sw_int x, sw_int left, int bits) {
    if (left >= bits) return 0;
    if (left >= 0) return (sw_int)((sw_uint)x << (int)left);
    if (left <= -bits) return x < 0 ? -1 : 0;
    return x >> (int)-left;
}
sw_uint sw_shift_unsigned(sw_uint x, sw_int left, int bits) {
    if (left >= bits || left <= -bits) return 0;
    return left >= 0 ? x << (int)left : x >> (int)-left;
}
sw_int sw_shift_count(sw_uint n) { return n > 1000 ? 1000 : (sw_int)n; }
static void whole_fault(double x) {
    char text[4];
    fault(special(x, text) != 0 ? "Double value cannot be converted to Int because it is either infinite or NaN" : "Double value cannot be converted to Int because the result would be out of range");
}
sw_int sw_to_integer(double x) {
    if (!(x >= -9223372036854775808.0 && x < 9223372036854775808.0)) whole_fault(x);
    return (sw_int)x;
}
sw_uint sw_to_unsigned(double x) {
    if (!(x > -1.0 && x < 18446744073709551616.0)) whole_fault(x);
    if (x < 9223372036854775808.0) return (sw_uint)(sw_int)x;
    return (sw_uint)(sw_int)(x - 9223372036854775808.0) ^ 0x8000000000000000ull;
}
sw_uint sw_random(void) {
    static sw_uint state = 0;
    if (state == 0) {
        sw_int now = 0;
        (void)QueryPerformanceCounter(&now);
        state = (sw_uint)now ^ (sw_uint)GetTickCount() << 32 ^ (sw_uint)(SW_SIZE)&now << 16;
    }
    state += 0x9e3779b97f4a7c15ull;
    return (sw_uint)sw_mix((sw_int)state, 0);
}

/* The processor works these out to 64 bits, which are then rounded once. */
#ifdef __WATCOMC__
#define SW_WIDE "sub esp, 8" "fnstcw [esp]" "fnstcw 4[esp]" "or word ptr 4[esp], 0300h" "fldcw 4[esp]"
#define SW_BACK "fldcw [esp]" "add esp, 8"
/* (the first of two is in st(0)) */
double x87_sqrt(double x);
#pragma aux x87_sqrt = "fsqrt" parm [8087] value [8087];
double x87_sin(double n, double x);
double x87_cos(double n, double x);
double x87_tan(double n, double x);
static const double half_pi_1 = 1.57079632673412561417e+00, half_pi_2 = 6.07710050630396597660e-11, half_pi_3 = 2.02226624879595063154e-21;
/* x - n * pi / 2, with pi / 2 in three parts: st(1) is x, st(0) is n */
#define SW_REDUCE "fld st(0)" "fmul half_pi_1" "fsubp st(2), st" "fld st(0)" "fmul half_pi_2" "fsubp st(2), st" "fmul half_pi_3" "fsubp st(1), st"
#pragma aux x87_sin = SW_WIDE SW_REDUCE "fsin" SW_BACK parm [8087] [8087] value [8087] modify [8087];
#pragma aux x87_cos = SW_WIDE SW_REDUCE "fcos" SW_BACK parm [8087] [8087] value [8087] modify [8087];
#pragma aux x87_tan = SW_WIDE SW_REDUCE "fptan" "fstp st(0)" SW_BACK parm [8087] [8087] value [8087] modify [8087];
double x87_atan2(double x, double y);
#pragma aux x87_atan2 = SW_WIDE "fpatan" SW_BACK parm [8087] [8087] value [8087] modify [8087];
double x87_log(double x);
#pragma aux x87_log = SW_WIDE "fldln2" "fxch st(1)" "fyl2x" SW_BACK parm [8087] value [8087] modify [8087];
/* 2 to the st(0) */
#define SW_POWER "fld st(0)" "frndint" "fsub st(1), st" "fxch st(1)" "f2xm1" "fld1" "faddp st(1), st" "fscale" "fstp st(1)"
double x87_exp(double x);
#pragma aux x87_exp = SW_WIDE "fldl2e" "fmulp st(1), st" SW_POWER SW_BACK parm [8087] value [8087] modify [8087];
double x87_pow(double x, double y);
#pragma aux x87_pow = SW_WIDE "fyl2x" SW_POWER SW_BACK parm [8087] [8087] value [8087] modify [8087];
double x87_mod(double x, double y);
#pragma aux x87_mod = "again: fprem" "fnstsw ax" "sahf" "jp again" "fstp st(1)" parm [8087] [8087] value [8087] modify [ax 8087];
#elif defined(_MSC_VER)
/* (WinCompiler: the same, with the numbers in memory) */
#define SW_WIDE __asm { sub esp, 8 } __asm { fnstcw [esp] } __asm { fnstcw [esp+4] } __asm { or word ptr [esp+4], 0300h } __asm { fldcw [esp+4] }
#define SW_BACK __asm { fldcw [esp] } __asm { add esp, 8 } __asm { fstp r }
static const double half_pi_1 = 1.57079632673412561417e+00, half_pi_2 = 6.07710050630396597660e-11, half_pi_3 = 2.02226624879595063154e-21;
/* x - n * pi / 2, with pi / 2 in three parts */
#define SW_REDUCE                                                       \
    __asm { fld x }                                                     \
    __asm { fld n }                                                     \
    __asm { fld st(0) } __asm { fmul half_pi_1 } __asm { fsubp st(2), st } \
    __asm { fld st(0) } __asm { fmul half_pi_2 } __asm { fsubp st(2), st } \
    __asm { fmul half_pi_3 } __asm { fsubp st(1), st }
/* 2 to the st(0) */
#define SW_POWER                                                                      \
    __asm { fld st(0) } __asm { frndint } __asm { fsub st(1), st } __asm { fxch st(1) } \
    __asm { f2xm1 } __asm { fld1 } __asm { faddp st(1), st } __asm { fscale } __asm { fstp st(1) }
static double x87_sqrt(double x) { double r; __asm { fld x } __asm { fsqrt } __asm { fstp r } return r; }
static double x87_sin(double n, double x) { double r; SW_WIDE SW_REDUCE __asm { fsin } SW_BACK return r; }
static double x87_cos(double n, double x) { double r; SW_WIDE SW_REDUCE __asm { fcos } SW_BACK return r; }
static double x87_tan(double n, double x) { double r; SW_WIDE SW_REDUCE __asm { fptan } __asm { fstp st(0) } SW_BACK return r; }
static double x87_atan2(double x, double y) { double r; SW_WIDE __asm { fld y } __asm { fld x } __asm { fpatan } SW_BACK return r; }
static double x87_log(double x) { double r; SW_WIDE __asm { fldln2 } __asm { fld x } __asm { fyl2x } SW_BACK return r; }
static double x87_exp(double x) { double r; SW_WIDE __asm { fld x } __asm { fldl2e } __asm { fmulp st(1), st } SW_POWER SW_BACK return r; }
static double x87_pow(double x, double y) { double r; SW_WIDE __asm { fld y } __asm { fld x } __asm { fyl2x } SW_POWER SW_BACK return r; }
static double x87_mod(double x, double y) {
    double r;
    __asm {
        fld y
        fld x
    again:
        fprem
        fnstsw ax
        sahf
        jp again
        fstp st(1)
        fstp r
    }
    return r;
}
#else
#define x87_sqrt __builtin_sqrt
static double reduced(double x, double n) { return x - n * 1.57079632679489661923; }
#define x87_sin(n, x) __builtin_sin(reduced(x, n))
#define x87_cos(n, x) __builtin_cos(reduced(x, n))
#define x87_tan(n, x) __builtin_tan(reduced(x, n))
#define x87_atan2(x, y) __builtin_atan2(y, x)
#define x87_log __builtin_log
#define x87_exp __builtin_exp
#define x87_pow(x, y) __builtin_pow(x, y)
#define x87_mod(x, y) __builtin_fmod(x, y)
#endif

static double not_a_number(void) { return sw_double_of_bits(0x7ff8000000000000ull); }
static double endless(void) { return sw_double_of_bits(0x7ff0000000000000ull); }
static int is_nan(double x) { return x != x; }
static int is_endless(double x) { return (sw_double_bits(x) & 0x7fffffffffffffffull) == 0x7ff0000000000000ull; }
static double size_of(double x) { return x < 0 ? -x : x; }

double sw_trunc(double x) {
    double r;
    if (!(size_of(x) < 4503599627370496.0) || x == 0) return x;
    r = (double)(sw_int)x;
    return r == 0 && x < 0 ? sw_double_of_bits(0x8000000000000000ull) : r;   /* (-0.0; OpenWatcom makes that 0.0) */
}
double sw_floor(double x) {
    const double t = sw_trunc(x);
    return t > x ? t - 1 : t;
}
double sw_ceil(double x) {
    const double t = sw_trunc(x);
    return t < x ? t + 1 : t;
}
double sw_sqrt(double x) { return x < 0 ? not_a_number() : x87_sqrt(x); }
static double quarter_turns(double* x, int* which) {
    double n;
    if (size_of(*x) > 4e9) *x = sw_fmod(*x, 6.283185307179586476925);
    n = sw_floor(*x * 0.63661977236758134308 + 0.5);
    *which = (int)((sw_int)n & 3);
    return n;
}
double sw_sin(double x) {
    int k;
    double n;
    if (is_nan(x) || is_endless(x)) return not_a_number();
    if (size_of(x) < 1e-8) return x;
    n = quarter_turns(&x, &k);
    x = k & 1 ? x87_cos(n, x) : x87_sin(n, x);
    return k & 2 ? -x : x;
}
double sw_cos(double x) {
    int k;
    double n;
    if (is_nan(x) || is_endless(x)) return not_a_number();
    n = quarter_turns(&x, &k);
    x = k & 1 ? x87_sin(n, x) : x87_cos(n, x);
    return k == 1 || k == 2 ? -x : x;
}
double sw_tan(double x) {
    int k;
    double n;
    if (is_nan(x) || is_endless(x)) return not_a_number();
    if (size_of(x) < 1e-8) return x;
    n = quarter_turns(&x, &k);
    x = x87_tan(n, x);
    return k & 1 ? -1 / x : x;
}
double sw_atan2(double y, double x) { return is_nan(x) || is_nan(y) ? not_a_number() : x87_atan2(x, y); }
double sw_exp(double x) {
    if (is_nan(x)) return x;
    if (x > 709.79) return endless();
    if (x < -745.14) return 0;
    return x87_exp(x);
}
double sw_log(double x) {
    if (is_nan(x) || (is_endless(x) && x > 0)) return x;
    if (x == 0) return -endless();
    return x < 0 ? not_a_number() : x87_log(x);
}
double sw_fmod(double x, double y) {
    if (is_nan(x) || is_nan(y) || is_endless(x) || y == 0) return not_a_number();
    return is_endless(y) ? x : x87_mod(x, y);
}
double sw_pow(double x, double y) {
    const int whole = sw_trunc(y) == y, odd = whole && size_of(y) < 9007199254740992.0 && ((sw_int)y & 1) != 0;
    double r;
    if (y == 0 || x == 1) return 1;
    if (is_nan(x) || is_nan(y)) return not_a_number();
    if (is_endless(y)) {
        const double s = size_of(x);
        return s == 1 ? 1 : (s > 1) == (y > 0) ? endless() : 0;
    }
    if (x == 0 || is_endless(x)) {
        r = (x == 0) == (y > 0) ? 0.0 : endless();
        return odd && sw_double_bits(x) >> 63 ? -r : r;
    }
    if (x < 0 && !whole) return not_a_number();
    r = sw_log(size_of(x)) * y;
    if (r > 710) r = endless();
    else if (r < -746) r = 0;
    else r = x87_pow(size_of(x), y);
    return x < 0 && odd ? -r : r;
}

/* ---- input, and the start */

static char input[4096];
static int input_at = 0, input_size = 0, line_was_read = 0;
sw_string* sw_read_line(void) {
    sw_string* line = (sw_string*)NOTHING;
    int from;
    flush();
    line_was_read = 0;
    for (;;) {
        if (input_at == input_size) {
            unsigned long got = 0;
            if (!ReadFile(GetStdHandle((unsigned long)-10), input, sizeof input, &got, NOTHING) || got == 0) return line;
            input_at = 0;
            input_size = (int)got;
        }
        line_was_read = 1;
        from = input_at;
        while (input_at < input_size && input[input_at] != '\n') ++input_at;
        add(&line, input + from, input_at - from);
        if (input_at == input_size) continue;
        ++input_at;
        if (line != NOTHING && line->size > 0 && line->text[line->size - 1] == '\r') line->text[--line->size] = 0;
        return line;
    }
}
unsigned char sw_line_read(void) { return (unsigned char)line_was_read; }

sw_string* sw_arguments(void) {
    sw_string* out = (sw_string*)NOTHING;
    const unsigned short* p = GetCommandLineW();
    int first = 1;
    for (;;) {
        int quoted = 0;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == 0) return out;
        if (!first) add(&out, "\1", 1);
        while (*p != 0 && (quoted || (*p != ' ' && *p != '\t'))) {
            int slashes = 0;
            char text[4];
            if (first) {                                /* (the program's own name has no escapes) */
                if (*p == '"') {
                    quoted = !quoted;
                    ++p;
                    continue;
                }
            } else {
                while (*p == '\\') {
                    ++slashes;
                    ++p;
                }
                if (*p == '"') {
                    for (; slashes >= 2; slashes -= 2) add(&out, "\\", 1);
                    if (slashes == 0) {
                        if (quoted && p[1] == '"') {
                            add(&out, "\"", 1);
                            ++p;
                        } else quoted = !quoted;
                    } else add(&out, "\"", 1);
                    ++p;
                    continue;
                }
                if (slashes > 0) {
                    while (slashes-- > 0) add(&out, "\\", 1);
                    continue;
                }
            }
            if (*p >= 0xd800 && *p < 0xdc00 && p[1] >= 0xdc00 && p[1] < 0xe000) {
                add(&out, text, write_scalar(text, 0x10000 + ((unsigned)(*p - 0xd800) << 10) + (p[1] - 0xdc00)));
                ++p;
            } else add(&out, text, write_scalar(text, *p));
            ++p;
        }
        first = 0;
    }
}

void sw_exit(int code) { stop((unsigned)code); }

#ifdef __WATCOMC__
void set_precision(void);
#pragma aux set_precision = "push 027fh" "fninit" "fldcw [esp]" "add esp, 4" modify [8087];
#elif defined(_MSC_VER)
static void set_precision(void) {
    static const unsigned short control = 0x027f;
    __asm {
        fninit
        fldcw control
    }
}
#else
static void set_precision(void) {}
#endif
void sw_start(void) {
    char text[4];
    set_precision();                                    /* a Double's 53 bits, as everywhere else */
    heap = GetProcessHeap();
    sw_main();
    flush();
    if (living != 0 && GetEnvironmentVariableA("CB_SWIFT_LEAKS", text, sizeof text) != 0) {   /* (for the tests) */
        sw_string* s = (sw_string*)NOTHING;
        const int n = living;
        sw_show_text(&s, "objects left: ");
        add_signed(&s, n);
        sw_show_text(&s, "\n");
        complain(s->text);
        ExitProcess(4);
    }
    ExitProcess(0);
}
