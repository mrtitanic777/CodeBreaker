/* What only 32 bits have: pipes, commands beside the program, open files for a program that is started, a DLL while the program runs, the heap block by block,
   and what a handler of signals may ask. */
#include <direct.h>
#include <errno.h>
#include <fcntl.h>
#include <float.h>
#include <io.h>
#include <malloc.h>
#include <process.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* A program that was started: words[1] is the number of a file, or n for none. It starts nothing. */
static int child(char **words) {
    char text[40];
    int n;
    if (words[1][0] == 'k') {
        n = _write(atoi(words[2]), "x", 1);
        return n == 1 ? 1 : errno == EBADF ? 2 : 3;
    }
    n = _read(atoi(words[1]), text, sizeof(text));
    if (n < 0) return 99;
    _write(atoi(words[2]), text, n);
    _write(atoi(words[2]), "\n", 1);
    return n;
}

static void files_for_a_child(const char *me) {
    char in[8], out[8], text[60];
    int ends[2], file, code, program;
    printf("_pipe %d\n", _pipe(ends, 256, _O_BINARY));
    file = _open("given.txt", _O_CREAT | _O_TRUNC | _O_RDWR | _O_TEXT, 0x180);
    _itoa(ends[0], in, 10);
    _itoa(file, out, 10);
    _write(ends[1], "through a pipe", 14);
    printf("child %d\n", (int)_spawnl(_P_WAIT, me, me, in, out, (char *)0));
    _write(ends[1], "once more", 9);
    program = (int)_spawnl(_P_NOWAIT, me, me, in, out, (char *)0);
    printf("beside %d, %d, ", program != -1, (int)_cwait(&code, program, _WAIT_CHILD) == program);
    printf("%d\n", code >> 8 == 0 ? code : code >> 8);
    _lseek(file, 0, 0);
    code = _read(file, text, sizeof(text) - 1);
    text[code] = 0;
    printf("%d [%s] %ld\n", code, text, _filelength(file));
    _close(file);
    file = _open("given.txt", _O_RDWR | _O_NOINHERIT);
    _itoa(file, out, 10);
    printf("kept %d\n", (int)_spawnl(_P_WAIT, me, me, "k", out, (char *)0));
    _close(file);
    _close(ends[1]);
    printf("end of the pipe %d", _read(ends[0], text, 5));
    printf(" %d %d\n", _close(ends[0]), _unlink("given.txt"));
}

static void commands(void) {
    char text[80];
    FILE *from = _popen("echo one two& echo three& exit 5", "r"), *to;
    while (fgets(text, sizeof(text), from) != 0) printf("read: %s", text);
    printf("_pclose %d\n", _pclose(from));
    from = _popen("echo raw", "rb");
    printf("%d bytes, ", (int)fread(text, 1, sizeof(text), from));
    printf("%d\n", _pclose(from));
    fflush(stdout);
    to = _popen("sort", "w");
    fputs("pear\napple\nfig\n", to);
    printf("_pclose %d\n", _pclose(to));
    printf("none %d %d\n", _pclose(stdout), _pclose(0));
}

static void a_dll(void) {
    int library = _loaddll("kernel32.dll");
    int(__stdcall * answer)(const char *) = (int(__stdcall *)(const char *))_getdllprocaddr(library, "lstrlenA", -1);
    printf("_loaddll %d, %d, ", library != 0, answer != 0 && (*answer)("seven.") == 6);
    printf("%d %d %d", _getdllprocaddr(library, "NoSuchFunction", -1) == 0, _getdllprocaddr(library, "lstrlenA", 5) == 0, _unloaddll(library));
    printf(" %d\n", _loaddll("no_such.dll"));
}

static void the_heap(void) {
    char *blocks[4];
    _HEAPINFO at;
    int i, found = 0, freed = 0, result;
    for (i = 0; i < 4; ++i) blocks[i] = malloc(0x1230);
    free(blocks[1]);
    at._pentry = 0;
    while ((result = _heapwalk(&at)) == _HEAPOK)
        for (i = 0; i < 4; ++i)
            if ((char *)at._pentry == blocks[i]) {
                if (at._useflag == _USEDENTRY && at._size >= 0x1230) ++found;
                else if (at._useflag == _FREEENTRY) ++freed;
            }
    printf("_heapwalk %d %d %d\n", found, freed <= 1, result);
    printf("_heapset %d", _heapset('x'));
    printf(" %d", _heapchk());
    errno = 0;
    printf(" _heapadd %d", _heapadd(blocks[1], 0));
    printf(" _amblksiz %u\n", _amblksiz);
}

static int seen;
static void __cdecl floating(int number, int code) { seen = number * 1000 + (_fpecode == code) * 100 + (_pxcptinfoptrs != 0) * 10 + (code == _FPE_ZERODIVIDE); }
static jmp_buf place;
static void __cdecl divided(int number, int code) {
    floating(number, code);
    _fpreset();
    longjmp(place, 1);
}
static void faults(void) {
    volatile double zero = 0, one = 1;
    seen = 0;
    signal(SIGFPE, (void(__cdecl *)(int))floating);
    raise(SIGFPE);
    printf("raise %d, %d %d\n", seen, _fpecode, _pxcptinfoptrs == 0);
    signal(SIGFPE, (void(__cdecl *)(int))divided);
    _controlfp(0, _EM_ZERODIVIDE);
    if (setjmp(place) == 0) printf("%g\n", one / zero);
    else printf("divided %d\n", seen);
    _controlfp(_MCW_EM, _MCW_EM);
}

static void small_ones(void) {
    struct tm now;
    time_t before = time(0), told;
    clock_t start = clock();
    unsigned milliseconds;
    _sleep(120);
    printf("_sleep %d, ", clock() - start >= 100);
    milliseconds = _getsystime(&now);
    now.tm_isdst = -1;
    told = mktime(&now);
    printf("_getsystime %d %d, ", milliseconds < 1000, told >= before && told <= before + 5);
    printf("_getdrives %d\n", (_getdrives() >> (_getdrive() - 1)) & 1);
    printf("%d %d %d\n", _strncoll("abc", "abd", 2), _stricoll("ABC", "abc"), _strnicoll("ABx", "aby", 2));
    printf("%d %d %d\n", _strncoll("abc", "abd", 3) < 0, _stricoll("ABD", "abc") > 0, _strnicoll("ABx", "aby", 3) < 0);
    printf("_pgmptr %d\n", _pgmptr != 0 && strlen(_pgmptr) > 4);
}

int main(int count, char **words) {
    if (count > 1) return child(words);
    setvbuf(stdout, 0, _IONBF, 0);
    files_for_a_child(words[0]);
    commands();
    a_dll();
    the_heap();
    faults();
    small_ones();
    return 0;
}
