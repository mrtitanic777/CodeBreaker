/* movedata: the older name of _movedata */
#include <string.h>

void __cdecl movedata(unsigned int from_segment, unsigned int from, unsigned int to_segment, unsigned int to, unsigned int count) {
    _movedata(from_segment, from, to_segment, to, count);
}
