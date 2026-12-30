/* Where standard C says something else than Microsoft's library of Visual C++ 2.0 does; ours does as C says. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "show.h"

/* A number just above, at and just below the middle between two doubles; the longest double there is, and its neighbour's middle. */
static void nearest(const char *t) {
    const double v = strtod(t, 0);
    const unsigned long *half = (const unsigned long *)&v;
    number(half[1]);
    number(half[0]);
}

int main(void) {
    char *end, room[1200];
    double sum = 0;
    int i, bad = 0;
    const char *t = "0x";
    number(strtol(t, &end, 0));                     /* the number is the 0 */
    number(end - (char *)t);
    t = "0xg";
    number(strtol(t, &end, 16));
    number(end - (char *)t);
    number(strtoul("-99999999999", 0, 10) == 0xffffffffUL);
    number(errno == ERANGE);
    errno = 0;
    number(strtol("-2147483648", 0, 10));
    number(errno);
    line();
    nearest("9007199254740993.0000000000000000000000001");
    nearest("9007199254740993");
    nearest("9007199254740992.9999999999999999999999999");
    nearest("4.9e-324");
    nearest("2.4703282292062327e-324");
    nearest("2.4703282292062328e-324");
    nearest("2.2250738585072011e-308");
    line();
    memset(room, '0', sizeof(room));                /* a middle, and a 1 a thousand places behind it */
    memcpy(room, "9007199254740993.", 17);
    room[1100] = '1';
    room[1101] = 0;
    nearest(room);
    line();
    /* all digits, there and back */
    srand(5);
    for (i = 0; i < 300; ++i) {
        unsigned short bits[4];
        int k, point, sign;
        double v, back;
        for (k = 0; k < 4; ++k) bits[k] = (unsigned short)(rand() << 1 ^ rand());
        bits[3] &= 0x7fff;
        if ((bits[3] >> 4) == 0x7ff) continue;
        memcpy(&v, bits, 8);
        strcpy(room, "0.");
        strcat(room, _ecvt(v, 17, &point, &sign));
        strcat(room, "e");
        _itoa(point, room + strlen(room), 10);
        back = strtod(room, 0);
        bad += memcmp(&v, &back, 8) != 0;
        sum += back != 0;
    }
    number(bad);
    number(sum > 290);
    text(" ");
    text(_ecvt(0.1, 60, &i, &bad));
    text(" ");
    text(_fcvt(1e23, 0, &i, &bad));
    line();
    return 0;
}
