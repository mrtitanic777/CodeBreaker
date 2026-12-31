/* chmod: the older name of _chmod */
#include <io.h>

int __cdecl chmod(const char *path, int may) { return _chmod(path, may); }
