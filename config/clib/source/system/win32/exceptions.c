/* _except_handler3 _local_unwind2 _abnormal_termination _seh_longjmp_unwind@4: __try, __except and __finally */
#include "frames.h"
#include "win32.h"

typedef struct {
    DWORD ExceptionCode, ExceptionFlags;        /* (and more) */
} EXCEPTION_RECORD;
struct pointers {
    EXCEPTION_RECORD *what;
    void *context;
};

#define LEAVING 6                       /* ExceptionFlags: the function is being left */
#define GO_ON 0                         /* what a handler says: EXCEPTION_DISPOSITION */
#define SEARCH 1

#ifdef _MSC_VER
#pragma warning(disable : 4035 4100)    /* the arguments and the results are in the instructions */
#endif

/* Runs a part of a function as if the function did, with its EBP; that is where its variables are. */
__declspec(naked) static int __cdecl run(const void *part, void *ebp_of_it) {
    __asm {
        push ebp
        push ebx
        push esi
        push edi
        mov eax, [esp + 20]
        mov ebp, [esp + 24]
        call eax
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
    }
}

/* Goes on there for good. The block sets the stack itself. */
__declspec(naked) static void __cdecl go_to(const void *block, void *ebp_of_it) {
    __asm {
        mov eax, [esp + 4]
        mov ebp, [esp + 8]
        jmp eax
    }
}

/* While __finally blocks run because their function is left, this stands before all others: it tells _abnormal_termination of it. */
static int __cdecl passing(EXCEPTION_RECORD *what, struct frame *frame, void *context, void *more) { return SEARCH; }

void __cdecl _local_unwind2(struct frame *frame, int level) {
    struct frame mine;
    mine.handler = (void *)passing;
    __asm {
        mov eax, fs:[0]
        mov mine.before, eax
        lea eax, mine
        mov fs:[0], eax
    }
    while (frame->level != -1 && frame->level != level) {
        const struct row *row = &frame->rows[frame->level];
        frame->level = row->outer;      /* (first: the block may be left in its turn) */
        if (row->expression == 0) run(row->block, frame + 1);
    }
    __asm {
        mov eax, mine.before
        mov fs:[0], eax
    }
}

int __cdecl _abnormal_termination(void) {
    struct frame *first;
    __asm {
        mov eax, fs:[0]
        mov first, eax
    }
    return first->handler == (void *)passing;
}

/* Windows asks this for each function with a __try, from the innermost out: first who takes it, then again to leave those it passed. */
int __cdecl _except_handler3(EXCEPTION_RECORD *what, struct frame *frame, void *context, void *more) {
    struct pointers both;
    int level;
    __asm cld
    if (what->ExceptionFlags & LEAVING) {
        _local_unwind2(frame, -1);
        return SEARCH;
    }
    both.what = what;
    both.context = context;
    ((struct pointers **)frame)[-1] = &both;    /* (GetExceptionInformation reads it there) */
    for (level = frame->level; level != -1; level = frame->rows[level].outer) {
        const struct row *row = &frame->rows[level];
        int answer;
        if (row->expression == 0) continue;
        answer = run(row->expression, frame + 1);
        if (answer < 0) return GO_ON;
        if (answer == 0) continue;
        _global_unwind2(frame);
        _local_unwind2(frame, level);
        frame->level = row->outer;
        go_to(row->block, frame + 1);
    }
    return SEARCH;
}

/* longjmp calls it for a place in a function with a __try: `place` is a jmp_buf. */
void __stdcall _seh_longjmp_unwind(const int *place) { _local_unwind2((struct frame *)place[6], place[7]); }
