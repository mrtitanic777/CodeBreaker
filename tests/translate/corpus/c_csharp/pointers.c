/* pointers: the address of a local, a swap, pointer arithmetic over an array, malloc and free, a struct through a pointer, a null test, a string. */
#include <stdio.h>
#include <stdlib.h>

struct node {
    int value;
    int weight;
};

static void swap(int *a, int *b) {
    int t = *a;
    *a = *b;
    *b = t;
}

static int sum(const int *items, int count) {
    int total = 0;
    const int *end = items + count;
    while (items < end) {
        total += *items;
        items++;
    }
    return total;
}

static void bump(struct node *n) {
    n->value += n->weight;
    n->weight++;
}

static int length(const char *text) {
    int n = 0;
    while (text[n] != 0) n++;
    return n;
}

int main(void) {
    int x = 3, y = 9;
    swap(&x, &y);
    printf("%d %d\n", x, y);
    int values[5];
    for (int i = 0; i < 5; i++) values[i] = (i + 1) * 10;
    printf("%d %d\n", sum(values, 5), sum(&values[2], 3));
    int *heap = (int *)malloc(4 * sizeof(int));
    for (int i = 0; i < 4; i++) heap[i] = i * i;
    printf("%d\n", sum(heap, 4));
    free(heap);
    struct node n;
    n.value = 5;
    n.weight = 2;
    bump(&n);
    bump(&n);
    printf("%d %d\n", n.value, n.weight);
    int *none = NULL;
    printf("%d\n", none == NULL);
    const char *word = "pointer";
    printf("%s has %d letters\n", word, length(word));
    return 0;
}
