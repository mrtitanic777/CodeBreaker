// Functions with a variable number of arguments: free ones and a method, whose list is handed on to vsprintf, and one that walks it itself.
// Built by Visual C++ 4.0: cl /nologo /O2 /GX /GR /MD, and /Od /Ob1.
#include <stdarg.h>
extern "C" int printf(const char *format, ...);
extern "C" int vsprintf(char *to, const char *format, va_list list);

class Journal {
public:
    Journal(int level) : level_(level), lines_(0) {}
    virtual ~Journal() {}
    virtual int lines() { return lines_; }
    void note(int level, const char *format, ...);
protected:
    int level_, lines_;
};

void Journal::note(int level, const char *format, ...) {
    char text[200];
    va_list list;
    if (level > level_) return;
    va_start(list, format);
    vsprintf(text, format, list);
    va_end(list);
    lines_++;
    printf("%d: %s\n", lines_, text);
}

void say(const char *format, ...) {
    char text[200];
    va_list list;
    va_start(list, format);
    vsprintf(text, format, list);
    va_end(list);
    printf("said %s\n", text);
}

int sum(int n, ...) {
    va_list list;
    int total = 0;
    va_start(list, n);
    while (n-- > 0) total += va_arg(list, int);
    va_end(list);
    return total;
}

int main() {
    Journal *j = new Journal(3);
    j->note(1, "one %d", 11);
    j->note(5, "never %d", 12);
    j->note(2, "two %s and %d", "words", 13);
    j->note(3, "nothing");
    say("plain");
    say("%d", 7);
    say("%s is %d of %d", "this", 1, 3);
    printf("%d\n", sum(0));
    printf("%d\n", sum(2, 30, 4));
    printf("%d\n", sum(5, 1, 2, 3, 4, 5));
    printf("%d\n", j->lines());
    delete j;
    return 0;
}
