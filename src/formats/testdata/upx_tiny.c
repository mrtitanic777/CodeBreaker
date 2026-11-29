#include <stdio.h>

static const char *words[] = {"alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta", "theta"};

int main(int argc, char **argv) {
    unsigned sum = 0;
    for (int i = 0; i < argc; ++i)
        for (const char *p = argv[i]; *p; ++p) sum = sum * 31 + (unsigned char)*p;
    for (int k = 0; k < 8; ++k) printf("%s %u\n", words[k], sum + k);
    return (int)(sum & 0x7F);
}
