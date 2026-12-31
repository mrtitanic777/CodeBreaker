/* Other programs started: this one itself, with a word that says that it is a child. */
#include <errno.h>
#include <io.h>
#include <fcntl.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <direct.h>
#include <time.h>
#include <sys/stat.h>

static void say(const char *text) { _write(1, text, strlen(text)); }
static char line[400];
static char *const none[] = {0};

static void file(const char *name, const char *text) {
    const int f = _open(name, _O_CREAT | _O_TRUNC | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
    _write(f, text, strlen(text));
    _close(f);
}

static int child(int count, char **words, char **variables) {
    int i;
    const char *name = strrchr(words[0], '\\');
    sprintf(line, "  child %s, %d words:", name == 0 ? words[0] : name + 1, count);
    say(line);
    for (i = 1; i < count; ++i) {
        sprintf(line, " [%.60s]", words[i]);
        say(line);
    }
    say(";");
    for (i = 0; variables[i] != 0; ++i)
        if (strncmp(variables[i], "OWN_", 4) == 0) {
            sprintf(line, " %.60s", variables[i]);
            say(line);
        }
    say("\n");
    if (count > 3 && strcmp(words[count - 1], "_exec") == 0) file("ended", "");
    return count + 40;
}

/* The first of this name goes on. */
static void only_one(const char *name) {
    const int f = _open(name, _O_CREAT | _O_EXCL | _O_WRONLY, _S_IREAD | _S_IWRITE);
    if (f == -1) {
        say("a child that does not know it\n");
        exit(99);
    }
    _close(f);
}

static void gave(const char *what, int result) {
    sprintf(line, "%s: %d, errno %d\n", what, result, result == -1 ? errno : 0);
    say(line);
    errno = 0;
}

/* (where a program that takes another's place is one of its own, nobody waits for it) */
static void wait_for(const char *name) {
    const clock_t from = clock();
    while (_access(name, 0) != 0 && clock() - from < 10 * CLOCKS_PER_SEC) {}
    errno = 0;
}

static void copy(const char *from, const char *to) {
    static char block[4096];
    const int a = _open(from, _O_RDONLY | _O_BINARY), b = _open(to, _O_CREAT | _O_TRUNC | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
    int n;
    while ((n = _read(a, block, sizeof(block))) > 0) _write(b, block, n);
    _close(a);
    _close(b);
}

/* Every program that is started must end as a child: one that took itself for the first would start all the others again, without end. So the words say it, wherever
   they are (a system that joins them may cut them in other places), and so do the variables; and only_one stops whatever is not told by either. */
static int is_child(int count, char **words, char **variables) {
    int i;
    for (i = 0; i < count; ++i)
        if (strcmp(words[i], "child") == 0) return 1;
    if (count > 1 && strcmp(words[1], "exec") == 0) return 0;
    for (i = 0; variables[i] != 0; ++i)
        if (strncmp(variables[i], "OWN_", 4) == 0) return 1;
    return 0;
}

int main(int count, char **words, char **variables) {
    static char long_word[300];
    const char *v[6];
    const char *own[3];
    int i;
    if (is_child(count, words, variables)) return child(count, words, variables);
    if (count > 1 && strcmp(words[1], "exec") == 0) {
        only_one("replaced");
        gave("before _execl", 0);
        _execl("program", "program", "child", "by _exec", (char *)0);
        gave("_execl", -1);
        return 1;
    }
    only_one("running");
    v[0] = "any name";
    v[1] = "child";
    v[2] = "one";
    v[3] = "two";
    v[4] = 0;
    own[0] = "OWN_A=first";
    own[1] = "OWN_B=second one";
    own[2] = 0;
    _putenv("OWN_P=of the parent");
    _putenv("PATH=.;\\nowhere;first;second\\");

    gave("_spawnl", _spawnl(_P_WAIT, "program.exe", "program", "child", "a", "b", (char *)0));
    gave("_spawnle", _spawnle(_P_WAIT, "program.exe", "program", "child", "c", (char *)0, own));
    gave("_spawnlp", _spawnlp(_P_WAIT, "program", "program", "child", (char *)0));
    gave("_spawnlpe", _spawnlpe(_P_WAIT, "program", "program", "child", "d", (char *)0, own));
    gave("_spawnv", _spawnv(_P_WAIT, "program", v));
    gave("_spawnve", _spawnve(_P_WAIT, ".\\program", v, own));
    gave("_spawnvp", _spawnvp(_P_WAIT, "PROGRAM.EXE", v));
    gave("_spawnvpe", _spawnvpe(_P_WAIT, "program.exe", v, own));

    v[2] = "with blanks in it";
    v[3] = "";
    v[4] = "\"quoted one\"";
    v[5] = 0;
    gave("blanks", _spawnv(_P_WAIT, "program", v));
    gave("no variables", _spawnve(_P_WAIT, "program", v, none));

    /* names */
    gave("not there", _spawnl(_P_WAIT, "nothing", "nothing", "child", (char *)0));
    gave("not there, with a type", _spawnl(_P_WAIT, "nothing.exe", "nothing", "child", (char *)0));
    gave("not there, with a path", _spawnl(_P_WAIT, "no\\nothing", "nothing", "child", (char *)0));
    gave("not there, searched", _spawnlp(_P_WAIT, "nothing", "nothing", "child", (char *)0));
    gave("a wrong type", _spawnl(_P_WAIT, "program.xyz", "program", "child", (char *)0));
    gave("a point at the end", _spawnl(_P_WAIT, "program.", "program", "child", (char *)0));
    gave("an empty name", _spawnl(_P_WAIT, "", "program", "child", (char *)0));
    _mkdir("first");
    _mkdir("second");
    copy("program.exe", "first\\inside.exe");
    copy("program.exe", "second\\deeper.exe");
    gave("in a folder", _spawnl(_P_WAIT, "first\\inside", "inside", "child", (char *)0));
    gave("in a folder, by /", _spawnl(_P_WAIT, "first/inside.exe", "inside", "child", (char *)0));
    gave("not searched", _spawnl(_P_WAIT, "inside", "inside", "child", (char *)0));
    gave("searched", _spawnlp(_P_WAIT, "inside", "inside", "child", (char *)0));
    gave("searched, the last one", _spawnlp(_P_WAIT, "deeper.exe", "deeper", "child", (char *)0));
    gave("searched with a path", _spawnlp(_P_WAIT, ".\\inside", "inside", "child", (char *)0));
    copy("program.exe", "program.com");
    gave(".com goes first", _spawnl(_P_WAIT, "program", "program", "child", (char *)0));
    _unlink("program.com");
    copy("program.exe", "other.xyz");
    gave("another type", _spawnl(_P_WAIT, "other.xyz", "other", "child", (char *)0));
    file("broken.exe", "MZ this is no program, but it is long enough for its header");
    gave("a broken program", _spawnl(_P_WAIT, "broken", "broken", "child", (char *)0));
    gave("a folder", _spawnl(_P_WAIT, "first", "first", "child", (char *)0));

    /* the command line */
    for (i = 0; i < 299; ++i) long_word[i] = (char)('a' + i % 26);
    long_word[118] = 0;
    gave("a long line", _spawnl(_P_WAIT, "program", "program", "child", long_word, (char *)0));
    long_word[118] = 'x';
    long_word[119] = 0;
#ifndef _WIN32
    gave("one more", _spawnl(_P_WAIT, "program", "program", "child", long_word, (char *)0));
    long_word[119] = 'x';
    gave("a line too long", _spawnl(_P_WAIT, "program", "program", "child", long_word, (char *)0));
#endif
    gave("no other word", _spawnl(_P_WAIT, "nothing", "program", (char *)0));
    gave("a mode that is none", _spawnl(77, "program", "program", "child", (char *)0));

    _putenv("COMSPEC=program.exe");
    gave("system", system("child \"of system\""));

    /* a program that another takes the place of */
    i = _spawnl(_P_WAIT, "program", "program", "exec", (char *)0) != 0;
    wait_for("ended");
    gave("exec in a child", i);
    gave("_execl of nothing", _execl("nothing", "nothing", (char *)0));
    gave("_execvp of nothing", _execvp("nothing", v));
#ifndef _WIN32                          /* (nobody would wait for what this one writes) */
    _execlp("inside", "inside", "child", "the end", (char *)0);
    gave("_execlp", -1);
#endif
    return 0;
}
