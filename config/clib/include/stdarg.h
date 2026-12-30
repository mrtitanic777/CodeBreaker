/* stdarg.h -- the arguments behind the named ones. */
#ifndef _INC_STDARG
#define _INC_STDARG

#include <_library.h>

/* A pointer to the next argument. The stack is not always in the data segment, so with 16 bits it is far. */
#ifndef _VA_LIST_DEFINED
#define _VA_LIST_DEFINED
typedef char _LIB_FAR *va_list;
#endif

/* What an argument takes on the stack: whole ints. */
#define _LIB_ON_STACK(type) ((sizeof(type) + sizeof(int) - 1) / sizeof(int) * sizeof(int))

#define va_start(list, last) ((list) = (va_list)&(last) + _LIB_ON_STACK(last))
#define va_arg(list, type) (*(type _LIB_FAR *)(((list) += _LIB_ON_STACK(type)) - _LIB_ON_STACK(type)))
#define va_end(list) ((list) = (va_list)0)

#endif
