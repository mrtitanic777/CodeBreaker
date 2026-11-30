/* Recursion: factorial, Fibonacci, mutual recursion, Towers of Hanoi counting moves, recursion over an array and a linked list, a few thousand frames deep. */
#include <stdio.h>
#include <stdlib.h>

struct Node { int v; struct Node *next; };

static long long fact(int n) { return n <= 1 ? 1 : n * fact(n - 1); }
static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
static int is_odd(int n);
static int is_even(int n) { return n == 0 || is_odd(n - 1); }
static int is_odd(int n) { return n != 0 && is_even(n - 1); }

static int hanoi(int n, char from, char to, char via) {
    if (n == 0) return 0;
    return hanoi(n - 1, from, via, to) + 1 + hanoi(n - 1, via, to, from);
}

static int sum(const int *a, int n) { return n == 0 ? 0 : a[0] + sum(a + 1, n - 1); }
static int depth(int n) { return n == 0 ? 0 : 1 + depth(n - 1); }

static int list_sum(const struct Node *n) { return n ? n->v + list_sum(n->next) : 0; }

int main(void) {
    printf("%lld\n", fact(20));
    printf("%d\n", fib(20));
    printf("%d %d %d\n", is_even(10), is_odd(7), is_even(7));
    printf("%d\n", hanoi(10, 'a', 'c', 'b'));
    int a[5] = {1, 2, 3, 4, 5};
    printf("%d\n", sum(a, 5));
    printf("%d\n", depth(3000));
    struct Node *head = NULL;
    for (int i = 1; i <= 4; i++) {
        struct Node *n = malloc(sizeof *n);
        n->v = i * i;
        n->next = head;
        head = n;
    }
    printf("%d\n", list_sum(head));
    while (head) {
        struct Node *next = head->next;
        free(head);
        head = next;
    }
    return 0;
}
