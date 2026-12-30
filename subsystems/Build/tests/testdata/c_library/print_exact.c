/* printf and scanf where standard C says something else than Microsoft's library of Visual C++ 2.0 does; ours does as C says. */
#include <stdio.h>
#include <string.h>

extern char **environ;                      /* declared by the program, as many did */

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
    printf("%d\n", environ != 0 && environ[0] != 0);
    printf("%d\n", places());
    fprintf(stderr, "%s\n", "errors at once");     /* before all that stands in the buffer of stdout */
    return 0;
}
