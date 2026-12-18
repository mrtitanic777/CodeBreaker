/* switch in C: fallthrough, a default in the middle, grouped labels, a switch over a char, a switch inside a loop with break and continue. */
#include <stdio.h>

static void levels(int n) {
    switch (n) {
        case 1:
            printf("one ");
        case 2:
            printf("two ");
            break;
        case 3:
            printf("three ");
        default:
            printf("other ");
        case 4:
            printf("four ");
    }
    printf("\n");
}

static const char *letter(char c) {
    switch (c) {
        case 'a': case 'e': case 'i': case 'o': case 'u': return "vowel";
        case ' ': return "space";
        default: return "consonant";
    }
}

int main(void) {
    for (int i = 0; i <= 5; i++) levels(i);
    printf("%s %s %s\n", letter('e'), letter('z'), letter(' '));
    int total = 0;
    for (int i = 0; i < 10; i++) {
        switch (i % 4) {
            case 0: continue;
            case 1: total += 1; break;
            case 2: total += 10;
            case 3: total += 100; break;
        }
        total += 1000;
    }
    printf("%d\n", total);
    return 0;
}
