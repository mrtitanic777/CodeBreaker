/* Files, folders, paths, dates and variables whose names are of wide characters, some of them in no code page of the west. With the word "all" also
   what Microsoft's 2.0 does otherwise. */
#include <direct.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <locale.h>
#include <share.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <wchar.h>

#define A_MACRON L"\x0101"
#define MIDDLE L"\x4e2d"

static int is_all;

/* (what is no letter of ASCII as its number) */
static void show(const wchar_t *text) {
    if (text == 0) {
        printf(" null");
        return;
    }
    printf(" [");
    for (; *text != 0; ++text)
        if (*text >= ' ' && *text < 127) printf("%c", *text);
        else printf("<%04x>", *text);
    printf("]");
}

static void gave(const char *what, int result) {
    const int error = errno;
    printf("%s: %d errno %d\n", what, result, error);
    errno = 0;
}

static int put(const wchar_t *name, const char *text) {
    const int file = _wopen(name, _O_CREAT | _O_TRUNC | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
    if (file == -1) return -1;
    _write(file, text, strlen(text));
    return _close(file);
}

static void files(void) {
    static const wchar_t *const names[] = {L"plain.txt", L"m" A_MACRON L"n.txt", MIDDLE L".exe", L"none", L"no\\none", L"", L"*", L"folder", L"\\", L".", L"nul", L"folder\\"};
    struct _stat about;
    char block[20];
    int i, file, n;
    _wmkdir(L"folder");
    errno = 0;
    for (i = 0; i < 3; ++i) gave("put", put(names[i], "some text" + i));
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        show(names[i]);
        gave(" 0", _waccess(names[i], 0));
        gave("  2", _waccess(names[i], 2));
        n = _wstat(names[i], &about);
        gave("  stat", n);
        if (n == 0) printf("  mode %o size %ld links %d\n", about.st_mode, about.st_size, about.st_nlink);
    }
    gave("chmod", _wchmod(names[1], _S_IREAD));
    gave("access", _waccess(names[1], 2));
    gave("open", _wopen(names[1], _O_RDWR));
    gave("unlink", _wunlink(names[1]));
    gave("chmod", _wchmod(names[1], _S_IREAD | _S_IWRITE));
    gave("chmod none", _wchmod(L"none", _S_IREAD));
    file = _wopen(names[1], _O_RDONLY);
    n = _read(file, block, sizeof(block));
    printf("%d %.*s\n", n, n, block);
    _close(file);
    file = _wsopen(names[1], _O_RDWR, _SH_DENYRW);
    gave("second", _wopen(names[1], _O_RDONLY));
    _close(file);
    gave("share", _wsopen(names[1], _O_RDWR, 5));
    gave("new", _wopen(names[1], _O_CREAT | _O_EXCL, _S_IREAD));
    gave("none", _wopen(L"none", _O_RDONLY));
    file = _wcreat(L"made " MIDDLE, _S_IREAD);
    printf("creat %d\n", file > 2);
    _close(file);
    gave("access", _waccess(L"made " MIDDLE, 2));
    gave("chmod", _wchmod(L"made " MIDDLE, _S_IWRITE));
    gave("rename", _wrename(L"made " MIDDLE, L"folder\\" A_MACRON MIDDLE));
    gave("rename to one that is there", _wrename(names[0], names[1]));
    gave("rename none", _wrename(L"none", L"other"));
    gave("remove", _wremove(L"folder\\" A_MACRON MIDDLE));
    gave("remove again", _wremove(L"folder\\" A_MACRON MIDDLE));
    gave("unlink a folder", _wunlink(L"folder"));
}

static void folders(void) {
    wchar_t here[300], *at;
    struct _wfinddata_t found;
    long search;
    int more;
    gave("mkdir", _wmkdir(L"sub" A_MACRON));
    gave("mkdir again", _wmkdir(L"sub" A_MACRON));
    gave("mkdir deep", _wmkdir(L"no\\sub"));
    put(L"sub" A_MACRON L"\\one", "1");
    put(L"sub" A_MACRON L"\\two." MIDDLE, "22");
    search = _wfindfirst(L"sub" A_MACRON L"\\*", &found);
    for (more = search == -1 ? -1 : 0; more == 0; more = _wfindnext(search, &found)) {
        show(found.name);
        printf(" %x %lu %d", found.attrib, found.attrib & _A_SUBDIR ? 0 : found.size, found.time_write > 1000000000);
    }
    gave("", more);
    gave("close", _findclose(search));
    gave("find none", (int)_wfindfirst(L"none*", &found));
    gave("chdir", _wchdir(L"sub" A_MACRON));
    at = _wgetcwd(here, 300);
    show(at == 0 ? 0 : wcsrchr(at, L'\\'));
    printf(" %d", at == here);
    at = _wgetdcwd(_getdrive(), 0, 5);
    show(at == 0 ? 0 : wcsrchr(at, L'\\'));
    printf(" %d", at != 0 && wcscmp(at, here) == 0);
    free(at);
    errno = 0;
    at = _wgetcwd(here, 5);
    show(at);
    gave("", 0);
    at = _wgetcwd(0, 0);
    printf("%d", at != 0);
    free(at);
    at = _wfullpath(here, L".\\x\\..\\" MIDDLE, 300);
    if (at != 0 && (at = wcsrchr(at, L'\\')) != 0) {
        while (at != here && at[-1] != L'\\') --at;
        show(at);
    }
    gave("", 0);
    gave("chdir none", _wchdir(L"none"));
    gave("chdir up", _wchdir(L".."));
    gave("rmdir full", _wrmdir(L"sub" A_MACRON));
    _wunlink(L"sub" A_MACRON L"\\one");
    _wunlink(L"sub" A_MACRON L"\\two." MIDDLE);
    errno = 0;
    gave("rmdir", _wrmdir(L"sub" A_MACRON));
    gave("rmdir again", _wrmdir(L"sub" A_MACRON));
}

static void paths(void) {
    static const wchar_t *const whole[] = {L"c:\\a\\..\\b", L"C:/x/./y/", L"c:\\" A_MACRON L"\\" MIDDLE L"\\..", L"c:\\..", L"\\\\server\\share\\a\\..\\b", L"c:\\"};
    static const wchar_t *const apart[] = {L"c:\\dir\\sub\\name.ext", L"name", L"a.b.c", L".\\" A_MACRON L"." MIDDLE, L"d:", L"", L"/x/y.z/w"};
    wchar_t drive[_MAX_DRIVE], folder[_MAX_DIR], name[_MAX_FNAME], type[_MAX_EXT], path[_MAX_PATH], *at;
    int i;
    for (i = 0; i < sizeof(whole) / sizeof(whole[0]); ++i) {
        errno = 0;
        show(_wfullpath(path, whole[i], _MAX_PATH));
        gave("", 0);
    }
    at = _wfullpath(0, whole[2], 0);
    show(at);
    free(at);
    show(_wfullpath(path, whole[2], 4));
    gave("", 0);
    for (i = 0; i < sizeof(apart) / sizeof(apart[0]); ++i) {
        _wsplitpath(apart[i], drive, folder, name, type);
        show(drive);
        show(folder);
        show(name);
        show(type);
        _wmakepath(path, drive, folder, name, type);
        show(path);
        printf("\n");
    }
    _wsplitpath(apart[0], 0, 0, name, 0);
    show(name);
    _wmakepath(path, L"q", L"a/b", MIDDLE, L"txt");
    show(path);
    _wmakepath(path, 0, 0, L"n", 0);
    show(path);
    printf("\n");
    wcscpy(path, A_MACRON L"XXXXXX");
    at = _wmktemp(path);
    printf("%d %d %d", at == path, path[0] == 0x101, path[1] == L'a');
    if (at != 0) {
        put(path, "");
        wcscpy(path + 1, L"XXXXXX");
        at = _wmktemp(path);
        printf(" %d", at != 0 && path[1] == L'b');
        path[1] = L'a';
        _wunlink(path);
    }
    wcscpy(path, L"aXXXXX");
    show(_wmktemp(path));
    printf("\n");
}

static void variables(void) {
    wchar_t path[_MAX_PATH], *at;
    int i, n;
    printf("%d %d %d", _wenviron == 0, __wargv == 0, _wpgmptr == 0);
    show(_wgetenv(L"OWN_NONE"));
    printf(" %d", _wenviron == 0);
    gave("putenv", _wputenv(L"OWN_A=" A_MACRON L"b"));
    show(_wgetenv(L"OWN_A"));
    show(_wgetenv(L"own_a"));
    show(_wgetenv(L"OWN_"));
    show(_wgetenv(L""));
    gave("putenv", _putenv("OWN_N=narrow"));
    show(_wgetenv(L"OWN_N"));
    gave("putenv", _wputenv(L"OWN_W=wide"));
    printf("%s\n", getenv("OWN_W") == 0 ? "null" : getenv("OWN_W"));
    gave("putenv", _wputenv(L"OWN_W=wider"));
    printf("%s\n", getenv("OWN_W") == 0 ? "null" : getenv("OWN_W"));
    gave("putenv", _putenv("OWN_W=narrow"));
    show(_wgetenv(L"OWN_W"));
    gave("putenv", _wputenv(L"OWN_W="));
    printf("%d", getenv("OWN_W") == 0);
    show(_wgetenv(L"OWN_W"));
    gave("putenv", _putenv("OWN_N="));
    show(_wgetenv(L"OWN_N"));
    gave("no value", _wputenv(L"OWN_N"));
    gave("no name", _wputenv(L"=x"));
    for (i = n = 0; _wenviron != 0 && _wenviron[i] != 0; ++i)
        if (wcsncmp(_wenviron[i], L"OWN_", 4) == 0) show(_wenviron[i]);
    printf("\n");
    _wmkdir(L"look" MIDDLE);
    put(L"look" MIDDLE L"\\found", "");
    _wputenv(L"OWN_P=\\nowhere;look" MIDDLE L";.");
    _wsearchenv(L"found", L"OWN_P", path);
    show(path);
    _wsearchenv(L"none", L"OWN_P", path);
    show(path);
    _wsearchenv(L"found", L"OWN_NONE", path);
    show(path);
    _wsearchenv(L"plain.txt", L"OWN_P", path);
    at = wcsrchr(path, L'\\');
    show(at);
    printf(" %d\n", at != path);
    _wunlink(L"look" MIDDLE L"\\found");
    _wrmdir(L"look" MIDDLE);
}

static void streams(void) {
    wchar_t name[L_tmpnam], *at;
    char line[40];
    FILE *stream = _wfopen(L"s" MIDDLE, L"wb+"), *again;
    int i;
    printf("%d", stream != 0);
    if (stream == 0) return;
    fputs("a line\nand more", stream);
    again = _wfreopen(L"s" MIDDLE, L"r", stream);
    printf(" %d %s", again == stream, fgets(line, 40, stream));
    stream = _wfreopen(L"none", L"r", stream);
    printf("%d %d\n", stream == 0, errno);
    errno = 0;
    stream = _wfsopen(L"s" MIDDLE, L"a", _SH_DENYWR);
    again = _wfopen(L"s" MIDDLE, L"a");
    printf("%d %d %d\n", stream != 0, again == 0, errno);
    fputs("!", stream);
    fclose(stream);
    i = _wopen(L"s" MIDDLE, _O_RDONLY);
    stream = _wfdopen(i, L"r");
    printf("%d", stream != 0);
    while (fgets(line, 40, stream) != 0) printf(" %s", line);
    printf(" %d\n", fclose(stream));
    errno = 0;
    printf("%d", _wfopen(L"s" MIDDLE, L"x") == 0);
    printf(" %d", errno);
    errno = 0;
    printf(" %d", _wfopen(L"s" MIDDLE, L"") == 0);
    printf(" %d", errno);
    errno = 0;
    printf(" %d", _wfopen(L"", L"r") == 0);
    printf(" %d\n", errno);
    _wremove(L"s" MIDDLE);
    at = _wtmpnam(0);
    printf("%d %d", at != 0 && at[0] == L'\\' && wcslen(at) < L_tmpnam && _waccess(at, 0) != 0, _wtmpnam(name) == name);
    printf("\n");
    _wmkdir(L"tmp" A_MACRON);
    _wputenv(L"TMP=tmp" A_MACRON);
    at = _wtempnam(L"folder", L"be" MIDDLE);
    printf("%d", at != 0);
    if (at != 0) {
        at[wcslen(at) < 8 ? 0 : 8] = 0;
        show(at);
    }
    free(at);
    _wputenv(L"TMP=nowhere");
    at = _wtempnam(L"folder", 0);
    if (at != 0) at[7] = 0;
    show(at);
    free(at);
    printf("\n");
    _wrmdir(L"tmp" A_MACRON);
    fflush(stdout);
    errno = ENOENT;
    _wperror(L"wide");
    if (is_all) {
        errno = EACCES;
        _wperror(L"");
        errno = EACCES;
        _wperror(0);
        _wperror(L"w" A_MACRON L"y");
    }
    errno = 0;
}

static void dates(void) {
    static const char *const forms[] = {"%a %A %b %B", "%c", "%#c", "%d %H %I %j %m %M %p %S %U %w %W %x %X %y %Y %%", "%#d %#H %#x", "", "plain", "%Z", "%q%%"};
    const time_t when = 846403198L;
    struct tm *parts;
    wchar_t to[200], day[9], *at;
    int i, n;
    _putenv("TZ=PST8PDT");
    _tzset();
    parts = localtime(&when);
    for (i = 0; i < sizeof(forms) / sizeof(forms[0]); ++i) {
        wcscpy(to, L"before");
        n = wcsftime(to, 200, forms[i], parts);
        printf("%d", n);
        if (n != 0) show(to);
        printf("\n");
    }
    for (i = 0; i < 12; ++i) printf(" %d", wcsftime(to, i, "%A", parts));
    printf("\n");
    show(_wasctime(parts));
    show(_wctime(&when));
    at = _wasctime(parts);
    printf(" %d %d\n", at == _wctime(&when), (void *)at == (void *)asctime(parts));
    at = _wstrdate(day);
    printf("%d %d %d", at == day, wcslen(day), day[2] == L'/');
    at = _wstrtime(day);
    printf(" %d %d %d\n", at == day, wcslen(day), day[2] == L':');
    show(_wsetlocale(LC_ALL, 0));
    show(_wsetlocale(LC_ALL, L"C"));
    show(_wsetlocale(LC_CTYPE, L"C"));
    show(_wsetlocale(LC_ALL, L"no such place"));
    show(_wsetlocale(99, L"C"));
    printf("\n");
}

int main(int count, char **words) {
    is_all = count > 1 && strcmp(words[1], "all") == 0;
    setvbuf(stdout, 0, _IONBF, 0);
    _dup2(1, 2);
    files();
    folders();
    paths();
    variables();
    streams();
    dates();
    return 0;
}
