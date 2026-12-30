/* chsize: the older name of _chsize */
#include <io.h>

int __cdecl chsize(int file, long size) { return _chsize(file, size); }
