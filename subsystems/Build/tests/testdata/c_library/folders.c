/* What the system knows of a file, its dates, and the files of a folder. */
#include <direct.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utime.h>
#include <time.h>

static void show(const char *what, int done, const struct _stat *s) {
    printf("%s: %d errno %d", what, done, errno);
    if (done == 0) printf(" dev %u ino %u mode %o nlink %d %d %d rdev %u size %ld", s->st_dev, s->st_ino, s->st_mode, s->st_nlink, s->st_uid, s->st_gid, s->st_rdev, s->st_size);
    printf("\n");
    errno = 0;
}

int main(void) {
    static const char *const names[] = {"folder", "folder\\", "folder/a.txt", "folder\\b.exe", "folder\\C.BaT", "folder\\ro.com", "folder\\none", "none\\a", "folder\\*", "\\", ".", "nul", "", "folder\\."};
    static const time_t dates[] = {846403198L, 846406800L, 820454402L, 951782400L};
    const char *const file = names[2];
    struct _stat s;
    struct _utimbuf when;
    struct _finddata_t found;
    long search;
    int i, f;
    _putenv("TZ=PST8PDT");
    _tzset();
    _mkdir("folder");
    for (i = 2; i < 6; ++i) {
        f = _open(names[i], _O_CREAT | _O_RDWR | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE);
        _write(f, "abcdefgh", i);
        show("fstat", _fstat(f, &s), &s);
        _close(f);
    }
    for (i = 0; i < 4; ++i) {
        when.actime = when.modtime = dates[i];
        f = _utime(file, &when);
        _stat(file, &s);
        printf("utime %d %d\n", f, s.st_mtime == dates[i]);
    }
    when.modtime = -5;
    errno = 0;
    printf("utime -5: %d", _utime(file, &when));
    printf(" %d\n", errno);
    errno = 0;
    printf("utime none: %d", _utime("folder\\none", &when));
    printf(" %d\n", errno);
    printf("utime now: %d", _utime(file, 0));
    _stat(file, &s);
    printf(" %d\n", labs(s.st_mtime - time(0)) < 5);
    _chmod("folder\\ro.com", _S_IREAD);
    errno = 0;
    for (i = 0; i < (int)(sizeof names / sizeof names[0]); ++i) show(names[i], _stat(names[i], &s), &s);
    show("77", _fstat(77, &s), &s);
    show("-1", _fstat(-1, &s), &s);

    search = _findfirst("folder\\*.*", &found);
    do printf("%s %u %lu\n", found.name, found.attrib, found.size);
    while (_findnext(search, &found) == 0);
    printf("%d ", errno);
    printf("%d\n", _findclose(search));
    errno = 0;
    printf("%ld ", _findfirst("folder\\none*", &found));
    printf("%d ", errno);
    errno = 0;
    printf("%ld ", _findfirst("none\\*", &found));
    printf("%d\n", errno);

    _chmod("folder\\ro.com", _S_IREAD | _S_IWRITE);
    for (i = 2; i < 6; ++i) remove(names[i]);
    printf("%d\n", _rmdir("folder"));
    return 0;
}
