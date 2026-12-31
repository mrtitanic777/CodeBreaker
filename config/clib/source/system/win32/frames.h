/* frames.h -- functions with a __try, as the compiler makes them. */
#ifndef FRAMES_H
#define FRAMES_H

/* A row for each __try of a function; its number is its level. */
struct row {
    int outer;                          /* the level around it; -1: none */
    void *expression;                   /* of __except; null: it is a __finally */
    void *block;
};

/* What the function has on the stack; its EBP points behind it. Windows has the innermost of the thread at fs:[0]. */
struct frame {
    struct frame *before;
    void *handler;                      /* _except_handler3 */
    const struct row *rows;
    int level;                          /* where the function is now; -1: in none */
};

/* Runs the __finally blocks of this function from where it is out to `level`. */
void __cdecl _local_unwind2(struct frame *frame, int level);
/* ... and those of all functions that it called and that are not back. */
void __cdecl _global_unwind2(struct frame *frame);

#endif
