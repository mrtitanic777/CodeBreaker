/* 16 bits, DOS. What a program of the time does at a command line: arguments, a table with a point, the heap, a sort, the clock. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int by_length(const void *a, const void *b) {
    const char *const *x = a, *const *y = b;
    const int d = (int)strlen(*x) - (int)strlen(*y);
    return d != 0 ? d : strcmp(*x, *y);
}

int main(int count, char **words) {
    char **sorted = malloc(count * sizeof *sorted);
    struct tm day = {0};
    int i;
    if (sorted == 0) return 1;
    for (i = 1; i < count; ++i) sorted[i - 1] = words[i];
    qsort(sorted, count - 1, sizeof *sorted, by_length);
    for (i = 0; i < count - 1; ++i) printf("%-8s|%5d|%8.3f|%e\n", sorted[i], (int)strlen(sorted[i]), sqrt((double)strlen(sorted[i])), pow(2.0, 10.0 * i));
    day.tm_year = 95, day.tm_mon = 7, day.tm_mday = 24;
    mktime(&day);
    printf("%d %.3s %g\n", day.tm_wday, asctime(&day), atof("1.5e3") / 7);
    free(sorted);
    return count;
}
