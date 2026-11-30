/* Arrays in C: fixed arrays, initialisers, two and three dimensions, decay to pointers, sizeof, passing rows, a transpose, malloc'd arrays. */
#include <stdio.h>
#include <stdlib.h>

static int row_sum(const int *row, int n) {
    int t = 0;
    for (int i = 0; i < n; i++) t += row[i];
    return t;
}

int main(void) {
    int a[5];
    for (int i = 0; i < 5; i++) a[i] = i * i;
    int *alias = a;
    alias[0] = 99;
    printf("%d %d %d\n", a[0], a[1], (int)(sizeof a / sizeof a[0]));
    int zero[3] = {0};
    int part[4] = {1, 2};
    printf("%d %d %d %d\n", zero[2], part[1], part[2], part[3]);
    int grid[3][4];
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) grid[r][c] = r * 10 + c;
    printf("%d %d %d\n", grid[2][3], row_sum(grid[1], 4), (int)sizeof grid);
    int t[4][3];
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) t[c][r] = grid[r][c];
    printf("%d %d\n", t[3][2], t[1][0]);
    int cube[2][2][2] = {{{1, 2}, {3, 4}}, {{5, 6}, {7, 8}}};
    printf("%d %d\n", cube[1][1][1], cube[0][1][0]);
    int *heap = malloc(5 * sizeof *heap);
    for (int i = 0; i < 5; i++) heap[i] = i + 1;
    int total = 0;
    for (int i = 0; i < 5; i++) total += heap[i];
    printf("%d\n", total);
    free(heap);
    int (*rows)[4] = grid;
    printf("%d %d\n", rows[1][2], (*(rows + 2))[1]);
    return 0;
}
