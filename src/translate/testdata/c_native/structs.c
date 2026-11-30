#include <stdio.h>
#include <stdlib.h>

struct point {
    int x;
    int y;
};

struct rect {
    struct point lo;
    struct point hi;
    char name[8];
};

struct node {
    int value;
    struct node *next;
};

static int area(struct rect r) { return (r.hi.x - r.lo.x) * (r.hi.y - r.lo.y); }

static void grow(struct rect *r, int by) {
    r->hi.x += by;
    r->hi.y += by;
}

static struct node *push(struct node *head, int v) {
    struct node *n = malloc(sizeof(struct node));
    n->value = v;
    n->next = head;
    return n;
}

static int length(const struct node *n) {
    int c = 0;
    while (n != NULL) {
        c++;
        n = n->next;
    }
    return c;
}

int main(void) {
    struct rect r = {{1, 2}, {4, 6}, "box"};
    printf("%s area %d\n", r.name, area(r));
    grow(&r, 2);
    printf("%s area %d\n", r.name, area(r));
    struct rect copy = r;
    copy.lo.x = 0;
    printf("%d %d\n", r.lo.x, copy.lo.x);
    struct node *head = NULL;
    for (int i = 1; i <= 4; i++) head = push(head, i * 10);
    printf("length %d\n", length(head));
    int sum = 0;
    for (struct node *n = head; n; n = n->next) sum += n->value;
    printf("sum %d\n", sum);
    while (head) {
        struct node *next = head->next;
        free(head);
        head = next;
    }
    struct point pts[3] = {{1, 1}, {2, 4}, {3, 9}};
    int t = 0;
    for (int i = 0; i < 3; i++) t += pts[i].x * pts[i].y;
    printf("%d\n", t);
    struct point *pp = &pts[1];
    pp->y = 40;
    printf("%d\n", pts[1].y);
    return 0;
}
