#include <stdio.h>

union word {
    int i;
    float f;
};

int main(void) {
    union word w;
    w.f = 1.0f;
    printf("%d\n", w.i);
    return 0;
}
