/* A function that calls itself until the stack is full: compiled without /Gs, it asks for room each time. */
#ifdef _WINDOWS
#include <windows.h>
#endif
#include <stdio.h>

static int __fastcall deep(int times, int value, int end) {
    char here[60];
    here[times & 31] = (char)value;
    if (times == 0) return end;
    return deep(times - 1, value, end) + here[times & 31];
}
static int plain(int times) {
    char here[50];
    here[times & 31] = 1;
    return times == 0 ? 7 : plain(times - 1) + here[times & 31];
}

#ifdef _WINDOWS
int PASCAL WinMain(HINSTANCE me, HINSTANCE before, LPSTR line, int show) {
    char text[20];
    wsprintf(text, "%d %d", deep(10, 1, 100), plain(10));
    MessageBox(0, text, "deep", 0);
#else
int main(int show, char **words) {
    printf("%d %d\n", deep(10, 1, 100), plain(10));
    fflush(stdout);
#endif
    return show < 100 ? plain(10000) : deep(10000, 1, 2);
}
