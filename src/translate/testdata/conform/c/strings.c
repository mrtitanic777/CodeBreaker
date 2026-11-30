/* Strings and chars in C: char arrays, strlen, copying, comparing, searching, character arithmetic, case change, building a string by hand. */
#include <stdio.h>
#include <string.h>
#include <ctype.h>

static void upcase(char *s) { for (; *s; s++) *s = (char)toupper((unsigned char)*s); }

static void reverse(char *s) {
    int n = (int)strlen(s);
    for (int i = 0; i < n / 2; i++) {
        char t = s[i];
        s[i] = s[n - 1 - i];
        s[n - 1 - i] = t;
    }
}

int main(void) {
    char s[32] = "Hello, World";
    printf("%d %c %d\n", (int)strlen(s), s[4], (int)(strstr(s, "World") - s));
    char buf[32];
    strcpy(buf, s);
    upcase(buf);
    printf("%s|%s\n", s, buf);
    printf("%d %d\n", strcmp("abc", "abd") < 0, strcmp("b", "a") > 0);
    reverse(buf);
    printf("%s\n", buf);
    char out[16];
    int n = 0;
    for (int i = 0; i < 5; i++) {
        out[n++] = (char)('0' + i);
        out[n++] = ',';
    }
    out[n - 1] = 0;
    printf("%s %d\n", out, n);
    char c = 'a';
    c += 2;
    printf("%c %d %c\n", c, c + 1, (char)(c + 1));
    printf("%d %d %d\n", isdigit('7') != 0, isalpha('7') != 0, toupper('q'));
    printf("tab\there \"quoted\" back\\slash\n");
    const char *words[] = {"alpha", "beta", "gamma"};
    int total = 0;
    for (int i = 0; i < 3; i++) total += (int)strlen(words[i]);
    printf("%d %s\n", total, words[1]);
    return 0;
}
