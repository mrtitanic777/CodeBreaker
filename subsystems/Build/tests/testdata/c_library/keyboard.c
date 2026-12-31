/* The console: what is written to it with values in it, and what is typed. */
#include <conio.h>
#include <float.h>
#include <string.h>

static void gave(const char *what, int result) { _cprintf("%s: %d\r\n", what, result); }

int main(void) {
    static char line[82], word[40];
    int number = -1, other = -1, count;
    long much = -1;
    double value = -1;
    char c = '?', *text;
    count = _cprintf("[%5d|%-5s|%05.2f|%lx|%c|%%]\r\n", 42, "ab", 3.14159, 0x12345678L, 'z');
    gave("_cprintf", count);
    gave("_cprintf of nothing", _cprintf(""));
    count = _cprintf("%200s\r\n", "wide");
    gave("a wide one", count);

    count = _cscanf("%d %lx", &number, &much);
    _cprintf("\r\n_cscanf %d: %d %lx\r\n", count, number, much);
    count = _cscanf("%s%c", word, &c);
    _cprintf("\r\n_cscanf %d: [%s] %d\r\n", count, word, c);
    count = _cscanf("%lf,%3d", &value, &number);
    _cprintf("\r\n_cscanf %d: %.3f %d\r\n", count, value, number);
    count = _cscanf("%d", &other);
    _cprintf("\r\n_cscanf %d: %d\r\n", count, other);
    count = _cscanf("%[a-c]", word);
    _cprintf("\r\n_cscanf %d: [%s]\r\n", count, word);
    gave("the key behind it", _getch());
    count = _cscanf("x=%d", &other);
    _cprintf("\r\n_cscanf %d: %d\r\n", count, other);
    gave("the key that did not fit", _getch());

    line[0] = 80;
    memset(line + 1, '~', sizeof(line) - 1);
    text = _cgets(line);
    _cprintf("\r\n_cgets %d %d [%s] %d\r\n", text - line, line[1], text, line[0]);
    line[0] = 5;
    text = _cgets(line);
    _cprintf("\r\n_cgets %d [%s]\r\n", line[1], text);
    gave("still a key", _kbhit() != 0);
    gave("it is", _getch());
    line[0] = 80;
    text = _cgets(line);
    _cprintf("\r\n_cgets %d [%s]\r\n", line[1], text);
    gave("_kbhit at the end", _kbhit());
    return 0;
}
