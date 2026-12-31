/* A program that begins with wmain, and starts itself by names and with words of wide characters. */
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <wchar.h>

#define A_MACRON L"\x0101"
#define MIDDLE L"\x4e2d"

static char line[600];
static int is_all;
static void say(const char *text) { _write(1, text, strlen(text)); }

static void show(const wchar_t *text) {
    int n = 0;
    if (text == 0) {
        say(" null");
        return;
    }
    line[n++] = ' ';
    line[n++] = '[';
    for (; *text != 0 && n < 500; ++text)
        if (*text >= ' ' && *text < 127) line[n++] = (char)*text;
        else n += sprintf(line + n, "<%04x>", *text);
    line[n++] = ']';
    line[n] = 0;
    say(line);
}

static int child(int count, wchar_t **words, wchar_t **variables) {
    int i;
    say("  child:");
    for (i = 1; i < count; ++i) show(words[i]);
    say(";");
    for (i = 0; variables[i] != 0; ++i)
        if (wcsncmp(variables[i], L"OWN_", 4) == 0) show(variables[i]);
    sprintf(line, " %d %d\n", variables == _wenviron, words == __wargv && count == __argc);
    say(line);
    if (wcscmp(words[count - 1], L"_wexec") == 0) _close(_wcreat(L"ended", _S_IWRITE));
    return count + 40;
}

static void gave(const char *what, int result) {
    const int error = errno;
    sprintf(line, "%s: %d, errno %d\n", what, result, result == -1 ? error : 0);
    say(line);
    errno = 0;
}

static void copy(const wchar_t *from, const wchar_t *to) {
    static char block[4096];
    const int a = _wopen(from, _O_RDONLY | _O_BINARY), b = _wopen(to, _O_CREAT | _O_TRUNC | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
    int n;
    while ((n = _read(a, block, sizeof(block))) > 0) _write(b, block, n);
    _close(a);
    _close(b);
}

/* (as in starts.c: what is started must end as a child, however it is told) */
static int is_child(int count, wchar_t **words, wchar_t **variables) {
    int i;
    for (i = 0; i < count; ++i)
        if (wcscmp(words[i], L"child") == 0) return 1;
    if (count > 1 && wcscmp(words[1], L"exec") == 0) return 0;
    for (i = 0; variables[i] != 0; ++i)
        if (wcsncmp(variables[i], L"OWN_", 4) == 0) return 1;
    return 0;
}

static void only_one(const wchar_t *name) {
    const int file = _wopen(name, _O_CREAT | _O_EXCL | _O_WRONLY, _S_IREAD | _S_IWRITE);
    if (file == -1) {
        say("a child that does not know it\n");
        exit(99);
    }
    _close(file);
}

static void piped(const wchar_t *command, const wchar_t *mode) {
    char text[80];
    int i;
    FILE *from = _wpopen(command, mode);
    if (from == 0) {
        gave("_wpopen", -1);
        return;
    }
    while (fgets(text, sizeof(text), from) != 0) say(text);
    i = _pclose(from);
    if (is_all) gave("_pclose", i);
}

int wmain(int count, wchar_t **words, wchar_t **variables) {
    const wchar_t *v[4], *own[3];
    int i;
    if (is_child(count, words, variables)) return child(count, words, variables);
    if (count > 1 && wcscmp(words[1], L"exec") == 0) {
        only_one(L"replaced");
        _wexecl(L"program", L"program", L"child", MIDDLE, L"_wexec", (wchar_t *)0);
        gave("_wexecl", -1);
        return 1;
    }
    is_all = count > 1 && wcscmp(words[1], L"all") == 0;
    only_one(L"running");
    sprintf(line, "%d %d %d %d\n", count == __argc, words == __wargv, variables == _wenviron, words[count] == 0);
    say(line);
    show(wcslen(_wpgmptr) < 11 ? _wpgmptr : _wpgmptr + wcslen(_wpgmptr) - 11);
    sprintf(line, " %d %d %d\n", wcscmp(_wpgmptr, words[0]), __argv == 0, _pgmptr == 0);
    say(line);
    sprintf(line, "%d", _environ == 0);
    say(line);
    say(getenv("SystemRoot") != 0 ? " SystemRoot" : " none");
    sprintf(line, " %d\n", _environ == 0);
    say(line);
    v[0] = L"any";
    v[1] = L"child";
    v[2] = A_MACRON L" " MIDDLE;
    v[3] = 0;
    own[0] = is_all ? L"OWN_A=" MIDDLE : L"OWN_A=first one";
    own[1] = L"OWN_B=second one";
    own[2] = 0;
    _putenv("OWN_N=narrow");
    _wputenv(is_all ? L"OWN_P=" A_MACRON : L"OWN_P=wide");
    _wputenv(L"PATH=.;\\nowhere;first" MIDDLE);
    gave("_wspawnl", _wspawnl(_P_WAIT, L"program.exe", L"program", L"child", A_MACRON, L"b c", L"\"b c\"", (wchar_t *)0));
    gave("_wspawnle", _wspawnle(_P_WAIT, L"program", L"program", L"child", (wchar_t *)0, own));
    gave("_wspawnlp", _wspawnlp(_P_WAIT, L"program", L"program", L"child", (wchar_t *)0));
    gave("_wspawnlpe", _wspawnlpe(_P_WAIT, L"program", L"program", L"child", (wchar_t *)0, own));
    gave("_wspawnv", _wspawnv(_P_WAIT, L"program", v));
    gave("_wspawnve", _wspawnve(_P_WAIT, L".\\program", v, own));
    gave("_wspawnvp", _wspawnvp(_P_WAIT, L"PROGRAM.EXE", v));
    gave("_wspawnvpe", _wspawnvpe(_P_WAIT, L"program.exe", v, own));
    _wmkdir(L"first" MIDDLE);
    copy(L"program.exe", L"first" MIDDLE L"\\in" A_MACRON L".exe");
    gave("in a folder", _wspawnl(_P_WAIT, L"first" MIDDLE L"/in" A_MACRON, L"inside", L"child", (wchar_t *)0));
    gave("not searched", _wspawnl(_P_WAIT, L"in" A_MACRON, L"inside", L"child", (wchar_t *)0));
    gave("searched", _wspawnlp(_P_WAIT, L"in" A_MACRON, L"inside", L"child", (wchar_t *)0));
    gave("not there", _wspawnlp(_P_WAIT, L"nothing", L"nothing", L"child", (wchar_t *)0));
    gave("narrow from wide", _spawnl(_P_WAIT, "program", "program", "child", "narrow", (char *)0));
    gave("a mode that is none", _wspawnl(77, L"program", L"program", L"child", (wchar_t *)0));
    gave("_wexecl", _wexecl(L"nothing", L"nothing", (wchar_t *)0));
    gave("_wexecle", _wexecle(L"nothing", L"nothing", (wchar_t *)0, own));
    gave("_wexeclp", _wexeclp(L"nothing", L"nothing", (wchar_t *)0));
    gave("_wexeclpe", _wexeclpe(L"nothing", L"nothing", (wchar_t *)0, own));
    gave("_wexecv", _wexecv(L"nothing", v));
    gave("_wexecve", _wexecve(L"nothing", v, own));
    gave("_wexecvp", _wexecvp(L"nothing", v));
    gave("_wexecvpe", _wexecvpe(L"nothing", v, own));
    i = _wspawnl(_P_WAIT, L"program", L"program", L"exec", (wchar_t *)0) != 0;
    while (_waccess(L"ended", 0) != 0) {}
    gave("exec in a child", i);
    gave("_wsystem", _wsystem(L"exit 7"));
    gave("_wsystem of none", _wsystem(0) != 0);
    piped(L"echo one two& echo three& exit 5", L"r");
    piped(L"echo raw", L"rt");
    _wputenv(L"COMSPEC=program.exe");
    gave("_wsystem", _wsystem(L"child \"of system\" " MIDDLE));
    return 0;
}
