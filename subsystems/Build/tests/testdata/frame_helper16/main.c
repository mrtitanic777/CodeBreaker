/* Calls what framed.c has, near and far; frames.asm has the routines that make frames. */
int printf(const char *, ...);
int seen, frames;     /* frames: how many frames.asm made */

#define DECLARE(way, name)                                                                                                                         \
    int way _cdecl name##digits(int, int, int);                                                                                                    \
    long way _pascal name##mix(long, int);                                                                                                         \
    int way _pascal name##ways(int, int *);                                                                                                        \
    int way _cdecl name##record(int, char *);                                                                                                      \
    void way _pascal name##nothing(void);                                                                                                          \
    int way _pascal name##large(int);                                                                                                              \
    int way _pascal name##left(int);                                                                                                               \
    static void name##all(void)                                                                                                                    \
    {                                                                                                                                              \
        register int i, sum = 0;                                                                                                                   \
        int to = 0;                                                                                                                                \
        char text[60];                                                                                                                             \
        printf("%d %ld %ld\n", name##digits(4, 5, 6), name##mix(100000L, 25), name##mix(-3L, 0));                                                  \
        for (i = -1; i < 9; i++) {                                                                                                                 \
            sum += name##ways(i, &to);                                                                                                             \
            name##nothing();                                                                                                                       \
            printf("%d %d %d %d\n", i, sum, to, seen);                                                                                             \
        }                                                                                                                                          \
        i = name##record(7, text);                                                                                                                 \
        printf("%d <%s> %d %d\n", i, text, name##large(3), name##left(name##left(40)));                                                            \
    }

DECLARE(_near, n_)
DECLARE(_far, f_)

int main(void)
{
    n_all();
    f_all();
    return frames != 0;
}
