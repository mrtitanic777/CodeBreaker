/* goto: a loop made of gotos, leaving nested loops, cleanup labels in reverse order, a forward jump over code. */
#include <stdio.h>

static int cleanup_demo(int fail_at) {
    int stage = 0;
    if (fail_at == 1) goto done;
    stage = 1;
    if (fail_at == 2) goto undo1;
    stage = 2;
    if (fail_at == 3) goto undo2;
    stage = 3;
    printf("all stages\n");
undo2:
    printf("undo 2\n");
undo1:
    printf("undo 1\n");
done:
    return stage;
}

int main(void) {
    int n = 0;
again:
    n += 3;
    if (n < 10) goto again;
    printf("%d\n", n);
    int r, c;
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            if (r * c == 6) goto found;
        }
    }
    printf("none\n");
    goto end;
found:
    printf("found %d %d\n", r, c);
end:
    for (int i = 0; i < 4; i++) printf("stage %d\n", cleanup_demo(i));
    return 0;
}
