/* qsort: where equal members come to stand. */
#include <stdio.h>
#include <stdlib.h>

struct member {
    int key, number;
};
static int __cdecl by_key(const void *a, const void *b) { return ((const struct member *)a)->key - ((const struct member *)b)->key; }

static int key_of(int kind, int i, int count) {
    switch (kind) {
    case 0: return 0;
    case 1: return rand() % 2;
    case 2: return rand() % 5;
    case 3: return i / 3;
    case 4: return (count - i) / 3;
    case 5: return rand() % (count + 1);
    case 6: return i % 7;
    case 7: return (i < count / 2 ? i : count - i) / 2;
    }
    return rand();
}

int main(void) {
    static struct member all[3000];
    int count, kind, i;
    for (count = 2; count < 3000; count += count < 40 ? 1 : 401) {
        printf("%d:", count);
        for (kind = 0; kind < 9; ++kind) {
            unsigned long sum = 0;
            for (i = 0; i < count; ++i) {
                all[i].number = i;
                all[i].key = key_of(kind, i, count);
            }
            qsort(all, count, sizeof(all[0]), by_key);
            for (i = 0; i < count; ++i) sum = sum * 31 + all[i].number;
            printf(" %lx", sum);
            if (count == 20 && kind < 3)
                for (i = 0; i < count; ++i) printf("%c%d", i == 0 ? '(' : ',', all[i].number);
        }
        printf("\n");
    }
    return 0;
}
