/* __try, __except and __finally, and longjmp through them. */
#include <excpt.h>
#include <setjmp.h>
#include <stdio.h>

typedef struct {
    unsigned long ExceptionCode, ExceptionFlags;        /* (and more) */
} EXCEPTION_RECORD;
struct _EXCEPTION_POINTERS {
    EXCEPTION_RECORD *ExceptionRecord;
    void *ContextRecord;
};
__declspec(dllimport) void __stdcall RaiseException(unsigned long code, unsigned long flags, unsigned long count, const unsigned long *more);

#define DIVIDED_BY_ZERO 0xc0000094

static jmp_buf place, near_place;

static int say(const char *text, int answer) {
    printf("%s ", text);
    return answer;
}
static int asked(unsigned long code, const struct _EXCEPTION_POINTERS *all, int answer) {
    printf("asked %lx %d ", code, all->ExceptionRecord->ExceptionCode == code);
    return answer;
}
static void throws(unsigned long code) {
    RaiseException(code, 0, 0, 0);
    printf("went on ");
}

static void caught(void) {
    __try {
        *(int *)0 = 1;
    } __except (say("expression", 1)) {
        printf("caught %lx ", GetExceptionCode());
    }
}

static void two_finally(void) {
    __try {
        __try {
            throws(0xe0000001);
        } __finally {
            printf("first %d ", AbnormalTermination() != 0);
        }
    } __finally {
        printf("second %d ", AbnormalTermination() != 0);
    }
}
static void caught_by_caller(void) {
    __try {
        two_finally();
        printf("wrong ");
    } __except (asked(GetExceptionCode(), GetExceptionInformation(), 1)) {
        printf("caught ");
    }
}

static void goes_on(void) {
    __try {
        throws(0xe0000002);
    } __except (EXCEPTION_CONTINUE_EXECUTION) {
        printf("wrong ");
    }
    __try {
        printf("nothing ");
    } __finally {
        printf("finally %d ", AbnormalTermination() != 0);
    }
}

static int left_in_the_middle(void) {
    int i;
    for (i = 0; i < 3; ++i)
        __try {
            if (i == 1) continue;
            if (i == 2) return i * 10;
            printf("body %d ", i);
        } __finally {
            printf("finally %d %d ", i, AbnormalTermination() != 0);
        }
    return -1;
}

static void throws_in_finally(void) {
    __try {
        __try {
            __try {
                throws(0xe0000003);
            } __except (say("not mine", 0)) {
                printf("wrong ");
            }
        } __finally {
            printf("finally ");
            throws(0xe0000004);
        }
    } __except (asked(GetExceptionCode(), GetExceptionInformation(), 1)) {
        printf("caught ");
    }
}

static void deep(int more) {
    __try {
        if (more == 0) longjmp(place, 5);
        deep(more - 1);
    } __finally {
        printf("%d %d ", more, AbnormalTermination() != 0);
    }
}
static void jumps_far(void) {
    const int came = setjmp(place);
    if (came == 0) deep(3);
    printf("back %d ", came);
}

static void jumps_within(void) {
    volatile int came = 0;
    __try {
        __try {
            came = setjmp(near_place);
            printf("set %d ", came);
            if (came < 2) __try {
                    __try {
                        longjmp(near_place, came + 1);
                    } __finally {
                        printf("x ");
                    }
                } __finally {
                    printf("y ");
                }
        } __finally {
            printf("z %d ", AbnormalTermination() != 0);
        }
        throws(0xe0000005);
    } __except (1) {
        printf("end %d ", came);
    }
}

static int careful(void) {
    __try {
        throws(0xe0000006);
    } __except (asked(GetExceptionCode(), GetExceptionInformation(), 1)) {
        printf("inside ");
    }
    return 0;
}
static void expression_with_try(void) {
    __try {
        __try {
            *(int *)0 = 1;
        } __except (careful()) {
            printf("wrong ");
        }
    } __except (asked(GetExceptionCode(), GetExceptionInformation(), 1)) {
        printf("caught ");
    }
}

static volatile int quotient;
static void level(int more, int by) {
    __try {
        if (more != 0) level(more - 1, by);
        else quotient = 5 / by;
    } __except (more == 2 && GetExceptionCode() == DIVIDED_BY_ZERO) {
        printf("level %d ", more);
    }
}

int main(void) {
    static void (*const all[])(void) = {caught, caught_by_caller, goes_on, throws_in_finally, jumps_far, jumps_within, expression_with_try};
    int i;
    for (i = 0; i < (int)(sizeof all / sizeof all[0]); ++i) {
        (*all[i])();
        printf("\n");
    }
    printf("%d\n", left_in_the_middle());
    level(4, 0);
    printf("\n");
    return 0;
}
