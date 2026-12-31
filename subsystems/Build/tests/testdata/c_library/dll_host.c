/* Uses dll.dll twice. With a number, the DLL ends the program. */
#include <process.h>
#include <stdio.h>
#include <stdlib.h>

__declspec(dllimport) void *__stdcall LoadLibraryA(const char *name);
__declspec(dllimport) int __stdcall FreeLibrary(void *dll);
__declspec(dllimport) void *__stdcall GetProcAddress(void *dll, const char *name);
__declspec(dllimport) unsigned long __stdcall WaitForSingleObject(void *handle, unsigned long time);

static int(__cdecl *work)(int);
static unsigned __stdcall run(void *unused) { return work(1); }

int main(int argc, char **argv) {
    int i, c;
    setbuf(stdout, 0);
    for (i = 0; i < 2; ++i) {
        void *const dll = LoadLibraryA("dll.dll");
        FILE *f;
        work = (int(__cdecl *)(int))GetProcAddress(dll, "work");
        work(0);
        printf("%d\n", work(1));
        WaitForSingleObject((void *)_beginthreadex(0, 0, run, 0, 0, 0), 0xffffffff);
        if (i == 1) break;
        printf("freed %d\n", FreeLibrary(dll));
        f = fopen("dll.txt", "r");
        while ((c = getc(f)) != EOF) putchar(c);
        fclose(f);
    }
    if (argc > 1) work(atoi(argv[1]));
    printf("end\n");
    return 0;
}
