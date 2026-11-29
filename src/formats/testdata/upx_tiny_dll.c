#include <stdio.h>
#include <string.h>
static const char *words[] = {"alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta", "theta"};
__declspec(dllexport) int add(int a, int b) { return a + b; }
__declspec(dllexport) int mul(int a, int b) { return a * b; }
__declspec(dllexport) int describe(char *out, unsigned n, int k) { return snprintf(out, n, "%s %d", words[k & 7], (int)strlen(words[k & 7])); }
