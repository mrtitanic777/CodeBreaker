#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int cmp(const void *a, const void *b) { return *(int *)a - *(int *)b; }
int main(int c, char **v)
{
    int t[5] = { 5, 3, 9, 1, 7 }, i; char *p = malloc(100); FILE *o;
    qsort(t, 5, sizeof(int), cmp);
    for (i = 0; i < 5; i++) printf("%d ", t[i]);
    strcpy(p, "tiny"); strcat(p, " joined"); printf("%s %u %s\n", p, strlen(p), c > 1 ? v[1] : "-");
    if ((o = fopen("t.out", "w")) != NULL) { fprintf(o, "line %d\n", 1); fclose(o); }
    if ((o = fopen("t.out", "r")) != NULL) { char b[40]; fgets(b, 40, o); printf("read %s", b); fclose(o); remove("t.out"); }
    return 5;
}
