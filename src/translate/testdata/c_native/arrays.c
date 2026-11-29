#include <stdio.h>
#include <string.h>

static int sum(const int *a, int n) {
    int s = 0;
    for (int i = 0; i < n; i++) s += a[i];
    return s;
}

static void reverse(int *a, int n) {
    for (int i = 0, j = n - 1; i < j; i++, j--) {
        int t = a[i];
        a[i] = a[j];
        a[j] = t;
    }
}

static void sort(int *a, int n) {
    for (int i = 0; i < n; i++)
        for (int j = 0; j + 1 < n - i; j++)
            if (a[j] > a[j + 1]) {
                int t = a[j];
                a[j] = a[j + 1];
                a[j + 1] = t;
            }
}

static int my_len(const char *s) {
    int n = 0;
    while (*s++) n++;
    return n;
}

static int trace(int m[3][3]) {
    int t = 0;
    for (int i = 0; i < 3; i++) t += m[i][i];
    return t;
}

int main(void) {
    int data[8] = {5, 2, 9, 1, 7, 3, 8, 6};
    printf("sum %d\n", sum(data, 8));
    reverse(data, 8);
    for (int i = 0; i < 8; i++) printf("%d ", data[i]);
    printf("\n");
    sort(data, 8);
    for (int i = 0; i < 8; i++) printf("%d ", data[i]);
    printf("\n");
    int m[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) m[i][j] = i * 3 + j;
    printf("trace %d\n", trace(m));
    char word[16] = "hello";
    printf("%s %d %d\n", word, my_len(word), (int)strlen(word));
    word[0] = 'J';
    printf("%s\n", word);
    const char *msg = "pointer string";
    printf("%s has %d chars\n", msg, my_len(msg));
    int *p = data + 2;
    printf("%d %d %d\n", *p, p[1], *(p + 2));
    p++;
    printf("%d\n", *p);
    int zeros[4] = {0};
    printf("%d\n", sum(zeros, 4));
    return 0;
}
