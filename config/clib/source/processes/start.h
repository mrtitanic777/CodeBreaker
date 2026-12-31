/* start.h -- what _spawn and _exec share. */
#ifndef START_H
#define START_H

#include <stdarg.h>
#include "../library.h"

/* The program `path` with these words, the first its own name, and these variables; null: the ones of this program. `searched`: also in the folders of
   PATH. What _spawn gives. */
int __cdecl _lib_start(int mode, const char *path, const char *const *words, const char *const *variables, int searched);
/* The same, with the words one after the other up to a null pointer, and behind that the variables if there are any. */
int __cdecl _lib_start_listed(int mode, const char *path, const char *word, va_list more, int has_variables, int searched);

#endif
