/* 16 bits: near and far pointers in printf and scanf, and the texts of errno. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    static char here[] = "near";
    char __far *far_one = (char __far *)0x1234abcdL, __far *text = "far text";
    char __near *near_one = (char __near *)0x12ab;
    char __far word[20];
    int __far number;
    int count = 0, i;
    printf("[%Fp] [%Np] [%12Fp] [%-12Fp] [%lp]\n", far_one, near_one, far_one, far_one, far_one);
    printf("[%Fs] [%Ns] [%ls]\n", text, (char __near *)here, text);
    printf("abc%Fn def %s %Fs\n", (int __far *)&count, (char *)0, (char __far *)0);
    i = sscanf("word 77", "%Fs %Fd", (char __far *)word, (int __far *)&number);
    printf("%d %d %Fs %d\n", count, i, (char __far *)word, number);
    for (i = -1; i < 45; ++i) printf("%d [%s]\n", i, strerror(i));
    errno = 99;
    perror("of no kind");
    return 0;
}
