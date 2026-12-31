/* printf and scanf where standard C says something else than Microsoft's library of Visual C++ 2.0 does; ours does as C says. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* In a text whose lines end in LF alone, too, one gets back to where one was. */
static int places(void) {
    static const char text[] = "a\nb\r\nc\rd\n\n\r\r\ne";
    long at[20];
    int is[20], n = 0, i, bad = 0;
    FILE *f = fopen("places.tmp", "wb");
    fputs(text, f);
    fclose(f);
    f = fopen("places.tmp", "r");
    do {
        at[n] = ftell(f);
        is[n] = getc(f);
    } while (is[n++] != EOF);
    for (i = n; i-- > 0;) {
        fseek(f, at[i], SEEK_SET);
        bad += getc(f) != is[i];
    }
    fclose(f);
    remove("places.tmp");
    return bad;
}

/* An array that is made while it is sorted, so that each choice of a middle one is a bad one. Whether qsort stays quick. */
#define MANY 20000
static int value_of[MANY], next_value, last_one;
static long compared;
static int __cdecl worst(const void *a, const void *b) {
    const int x = *(const int *)a, y = *(const int *)b;
    ++compared;
    if (value_of[x] == MANY && value_of[y] == MANY) value_of[x == last_one ? x : y] = next_value++;
    if (value_of[x] == MANY) last_one = x;
    else if (value_of[y] == MANY) last_one = y;
    return value_of[x] - value_of[y];
}
static int is_quick(void) {
    static int all[MANY];
    int i;
    for (i = 0; i < MANY; ++i) {
        all[i] = i;
        value_of[i] = MANY;
    }
    qsort(all, MANY, sizeof(all[0]), worst);
    for (i = 1; i < MANY; ++i)
        if (value_of[all[i - 1]] > value_of[all[i]]) return 0;
    return compared < 1000L * MANY;             /* (each with each would be 10000 times as many as there are) */
}

/* Numbers of more digits than anyone keeps: 1 and 400 zeros by 10 to the -400, and the like. */
static void long_numbers(void) {
    static char text[1000];
    int i;
    for (i = 0; i < 5; ++i) {
        double d = -1;
        int n, k = 0;
        memset(text, '0', 900);
        switch (i) {
        case 0: text[0] = '1'; strcpy(text + 401, "e-400 x"); break;
        case 1: text[0] = '.'; strcpy(text + 401, "25e+401 x"); break;
        case 2: strcpy(text + 401, "7.5e1 x"); break;
        case 3: memset(text, '3', 500); text[1] = '.'; strcpy(text + 500, "e2 x"); break;
        case 4: strcpy(text, "9007199254740993."); text[17] = '0'; strcpy(text + 700, "1 x"); break;     /* the last digit decides: up, not to the even one */
        }
        n = sscanf(text, "%lf x%n", &d, &k);
        printf("%d %.17g %d ", n, d, k == (int)strlen(text));
    }
    printf("\n");
}

int main(void) {
    static const unsigned long halves[2] = {0, 0x80000000UL};
    double zero;
    int a = -1, b = -1, n;
    char long_one[700];
    memcpy(&zero, halves, 8);
    printf("%#g %#.3g|%f %g\n", 0.0, 0.0, zero, zero);
    printf("%.25f %.0f\n", 0.1, 1e23);
    n = sprintf(long_one, "%.600f", 1.0);
    printf("%d %d\n", n, (int)strlen(long_one));
    n = sscanf("0x", "%x", &a);
    printf("%d %d ", n, a);
    n = sscanf(".", "%d", &a);
    printf("%d %d ", n, a);
    n = sscanf("0x1f", "%1x%d", &a, &b);
    printf("%d %d %d ", n, a, b);
    n = sscanf(" ", "x%d", &a);
    printf("%d\n", n);
    printf("%d %d\n", places(), is_quick());
    long_numbers();
    fprintf(stderr, "%s\n", "errors at once");     /* before all that stands in the buffer of stdout */
    return 0;
}
