/* A C program of the time and no more: numbers in a table, with the C library that CodeBreaker brings. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct item {
    char name[12];
    int count;
    double price;
};

static int by_price(const void *a, const void *b)
{
    double x = ((const struct item *)a)->price, y = ((const struct item *)b)->price;
    return x < y ? -1 : x > y;
}

int main(int argc, char *argv[])
{
    static struct item items[] = {{"lamp", 3, 19.95}, {"chair", 12, 42.5}, {"nail", 1000, 0.0125}, {"desk", 1, 310}};
    double sum = 0;
    int i, n = sizeof(items) / sizeof(items[0]);
    char *line;

    qsort(items, n, sizeof(items[0]), by_price);
    for (i = 0; i < n; i++) {
        printf("%-8s%6d%12.4f %g\n", items[i].name, items[i].count, items[i].price, items[i].price);
        sum += items[i].count * items[i].price;
    }
    line = malloc(80);
    sprintf(line, "%d items, %.2f in all, %e", n, sum, sum);
    if (sscanf(line, "%d items, %lf", &i, &sum) == 2)
        printf("%s: %d, %.2f\n", line, i, sum);
    free(line);
    puts(strstr(argv[0], "c_table") != NULL && argc == 1 ? "done" : "?");
    return 4;
}
