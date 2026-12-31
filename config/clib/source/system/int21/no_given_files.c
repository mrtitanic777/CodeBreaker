/* _sys_given_files _sys_given_file _fileinfo: DOS itself gives a program the open files of the one that started it */
#include "int21.h"

int __near _fileinfo = 0;                /* (it makes no difference) */

int __cdecl _sys_given_files(void) { return 0; }
int __cdecl _sys_given_file(int number, long *handle) {
    (void)number;
    (void)handle;
    return 0;
}
