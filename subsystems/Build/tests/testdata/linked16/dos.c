#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
long f(long a, long b) { return a * b / 7 % 1000; }
int cmp(const void *a, const void *b) { return *(int *)a - *(int *)b; }
int main(int c, char **v)
{
    int t[5] = { 5, 3, 9, 1, 7 }, i; char *p = malloc(100); FILE *o; double d = 2.0;
    qsort(t, 5, sizeof(int), cmp);
    for (i = 0; i < 5; i++) printf("%d ", t[i]);
    printf("%ld %d %s\n", f(123456L, 789L), c, c > 1 ? v[1] : "-");
    strcpy(p, "text"); strcat(p, " joined"); printf("%s %u\n", p, strlen(p));
    printf("%.6f %g\n", sqrt(d), atof("1.25") * 3);
    if ((o = fopen("t.out", "w")) != NULL) { fprintf(o, "line %d\n", 1); fclose(o); }
    if ((o = fopen("t.out", "r")) != NULL) { char b[40]; fgets(b, 40, o); printf("read %s", b); fclose(o); remove("t.out"); }
    printf("%s\n", getenv("PATH") ? "path" : "no path");
    free(p); return 3;
}
