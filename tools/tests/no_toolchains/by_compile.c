/* By `codebreaker compile` and `codebreaker link`: the headers of the C library and of Windows come with CodeBreaker. */
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

int main(void)
{
    char text[40];
    int number = 6;

#ifdef _WIN32
    wsprintfA(text, "%d and %s", number * 7, "Windows");
#else
    sprintf(text, "%d and %s", number * 7, "DOS");
#endif
    printf("%s, %d letters\n", text, (int)strlen(text));
    return 3;
}
