/* Files that are used twice at once, and pipes. */
#include <direct.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/locking.h>
#include <sys/stat.h>
#include <sys/types.h>

__declspec(dllimport) int __stdcall CreatePipe(long *out, long *in, void *security, unsigned long size);

#define FILE_NAME "shared.txt"
#define SECOND "second.txt"
#define MAY (_S_IREAD | _S_IWRITE)

static long result;
#define SHOW(call) (errno = 0, result = (call), printf("%s: %ld %d\n", #call, result, result == -1 ? errno : 0))
/* (which number a file has is not shown) */
#define OPEN(call) (errno = 0, result = (call), printf("%s: %d %d\n", #call, result >= 0, result == -1 ? errno : 0), (int)result)

static void locks(void) {
    char text[20];
    const int a = OPEN(_open(FILE_NAME, _O_CREAT | _O_RDWR | _O_TRUNC | _O_BINARY, MAY));
    int b;
    SHOW(_write(a, "0123456789", 10));
    b = OPEN(_open(FILE_NAME, _O_RDWR | _O_BINARY));
    _lseek(a, 2, 0), _lseek(b, 2, 0);
    SHOW(_locking(a, _LK_NBLCK, 4));
    SHOW(_locking(b, _LK_NBLCK, 1));
    SHOW(_read(b, text, 1));
    SHOW(_write(b, "x", 1));
    _lseek(b, 6, 0);
    SHOW(_read(b, text, 4));
    SHOW(_locking(a, _LK_UNLCK, 4));
    _lseek(b, 2, 0);
    SHOW(_locking(b, _LK_LOCK, 4));
    SHOW(_locking(a, _LK_NBLCK, 4));
    SHOW(_locking(b, _LK_UNLCK, 4));
    SHOW(_locking(b, _LK_UNLCK, 4));
    _close(a), _close(b);
}

static void shares(void) {
    int a = OPEN(_sopen(FILE_NAME, _O_RDWR, _SH_DENYRW));
    OPEN(_open(FILE_NAME, _O_RDONLY));
    _close(a);
    a = OPEN(_sopen(FILE_NAME, _O_RDONLY, _SH_DENYWR));
    OPEN(_open(FILE_NAME, _O_WRONLY));
    _close(OPEN(_sopen(FILE_NAME, _O_RDONLY, _SH_DENYWR)));
    _close(a);
    a = OPEN(_sopen(FILE_NAME, _O_RDONLY, _SH_DENYRD));
    OPEN(_open(FILE_NAME, _O_RDONLY));
    _close(a);
    OPEN(_sopen(FILE_NAME, _O_RDONLY, 0x77));
}

static void rights(void) {
    static const int asked[] = {0, 2, 4, 6};
    int i;
    SHOW(_umask(_S_IWRITE));
    _close(OPEN(_open(SECOND, _O_CREAT | _O_WRONLY, MAY)));
    for (i = 0; i < 4; ++i) SHOW(_access(SECOND, asked[i]));
    SHOW(_access(".", 2));
    SHOW(_umask(0777));
    SHOW(_umask(0));
    SHOW(remove(SECOND));
    SHOW(_chmod(SECOND, _S_IWRITE));
    SHOW(remove(SECOND));
}

static void others(void) {
    char text[50];
    int a = OPEN(_open(SECOND, _O_CREAT | _O_RDWR | _O_TEMPORARY, _S_IWRITE)), b;
    SHOW(_access(SECOND, 0));
    _close(a);
    SHOW(_access(SECOND, 0));
    OPEN(_open(FILE_NAME, _O_RDWR | _O_CREAT | _O_EXCL, _S_IWRITE));
    a = OPEN(_open(FILE_NAME, _O_RDWR | _O_APPEND));
    _lseek(a, 0, 0);
    _write(a, "end\n", 4);
    SHOW(_tell(a));
    _lseek(a, 0, 0);
    SHOW(_read(a, text, 50));
    _lseek(a, 0, 0);
    b = OPEN(_open_osfhandle(_get_osfhandle(a), _O_TEXT));
    SHOW(_read(b, text, 5));
    SHOW(_tell(a));
    SHOW(_get_osfhandle(77));
    SHOW(_setmode(a, _O_BINARY) == _O_TEXT);
    SHOW(_chsize(a, 5000));
    SHOW(_filelength(a));
    SHOW(_chsize(a, 3));
    SHOW(_filelength(a));
    SHOW(_commit(a));
    _close(a);
    SHOW(_commit(a));
    _close(b);
}

static void show_read(int file, unsigned count) {
    char text[50];
    const int read = _read(file, text, count);
    int i;
    printf("read %d:", read);
    for (i = 0; i < read; ++i) printf(" %d", text[i]);
    printf("\n");
}

static void pipes(void) {
    long ends[2];
    int from, to;
    FILE *f;
    CreatePipe(&ends[0], &ends[1], 0, 0);
    from = _open_osfhandle(ends[0], _O_TEXT), to = _open_osfhandle(ends[1], _O_TEXT);
    SHOW(_isatty(from));
    _write(to, "ab\ncd\r\n\rq", 9);          /* (a CR before each LF: ab CR LF cd CR CR LF CR q) */
    show_read(from, 3);
    show_read(from, 1);
    show_read(from, 2);
    show_read(from, 3);
    _write(to, "x\032y", 3);
    show_read(from, 50);
    _close(to);
    show_read(from, 5);
    f = _fdopen(from, "r");
    SHOW(getc(f));
    SHOW(feof(f) != 0);
    SHOW(fclose(f));
    CreatePipe(&ends[0], &ends[1], 0, 0);
    from = _open_osfhandle(ends[0], 0);
    f = _fdopen(_open_osfhandle(ends[1], 0), "w");
    SHOW(fprintf(f, "%d\n", 5));
    SHOW(fflush(f));
    show_read(from, 9);
    _close(from);
    SHOW(fputs("z", f));
    SHOW(fflush(f));
    SHOW(ferror(f) != 0);
    clearerr(f);
    fclose(f);
}

static void places(void) {
    char path[_MAX_PATH], *a, *b;
    SHOW(_getdcwd(3, path, sizeof path) != 0);
    SHOW(_getdcwd(25, path, sizeof path) != 0);
    SHOW(_getdcwd(0, path, 4) != 0);
    SHOW(_chdrive(25));
    SHOW(_fullpath(path, "x", 5) != 0);
    SHOW(_fullpath(path, "\\\\server\\share\\a\\..\\b", sizeof path) != 0);
    printf("%s\n", path);
    _putenv("TMP=");
    _mkdir("names");
    a = _tempnam("names", "pre"), b = _tempnam("names", "pre");
    printf("%.9s %d\n", a, strcmp(a, b) != 0);
    _rmdir("names");
    SHOW(tmpfile() != 0 && tmpfile() != 0);
    SHOW(_rmtmp());
}

int main(void) {
    locks();
    shares();
    rights();
    others();
    pipes();
    places();
    SHOW(remove(FILE_NAME));
    return 0;
}
