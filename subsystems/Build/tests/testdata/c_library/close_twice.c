/* A number that is closed already names no file. */
#include <errno.h>
#include <io.h>
#include "show.h"

int main(void) {
    number(_close(0));
    number(_close(0));
    number(errno);
    line();
    return 0;
}
