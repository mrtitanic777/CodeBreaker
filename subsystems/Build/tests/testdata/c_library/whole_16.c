/* What the library for 16 bits does not know, %I64 above all: printf writes its letters and takes no argument, scanf reads %I as %i. And its scanf takes each capital letter as the small one. */
#include <stdio.h>

static long value;

static void read(const char *text, const char *format) {
    int n;
    value = -1;
    n = sscanf(text, format, &value);
    printf("%s of %s: %d %lx\n", format, text, n, value);
}

int main(void) {
    char text[20] = "";
    long most = 0x80000000L;
    int n;
    printf("[%I64d] [%d]\n", 5, 6);
    printf("[%I64u] [%08I64x] [%-5I64X|] [%d]\n", 5, 6, 7, 8);
    printf("[%I] [%Id] [%I32d] [%lI64d]\n", 5, 6, 7, 8);
    printf("%ld %lu %lx %lo %+ld %#lx %#lo %d %u %hd %.0d|\n", most, most, most, most, 0L, 0L, 0L, -32767 - 1, 65535U, -1, 0);
    read("123 45", "%I64d");
    read("I64d 45", "%I64d");
    read("I123", "%I%d");
    read("123", "%D");
    read("123", "%U");
    read("123", "%O");
    read("123", "%X");
    read("0x1f", "%I");
    read("0x1f", "%lI");
    read("0x1f", "%hI");
    read("-2147483648", "%ld");
    read("4294967295", "%lu");
    read("4294967297", "%lu");
    read("-1", "%ld");
    read("-0x10", "%li");
    n = sscanf("abc", "%S", text);
    printf("%d %s\n", n, text);
    n = sscanf("xyz", "%C", text);
    printf("%d %s\n", n, text);
    return 0;
}
