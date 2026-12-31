/* variables.h -- the environment's entries. */
#ifndef VARIABLES_H
#define VARIABLES_H

#include "../character.h"
#include "../library.h"

/* Where the variable of this name stands in _environ, by the number; its end when it is not there. `length`: the name's. (Call it before you look at
   _environ: a program that began with wmain has none until something asks for it.) */
int __cdecl LIB(variable)(const character *name, size_t length);
/* The list alone: "NAME=value", or "NAME=" to take it away; `is` leads to the =. 0: there is no memory. */
int __cdecl LIB(set_variable)(const character *text, const character *is);

/* 32 bits have the environment twice, as _environ and _wenviron, but the second only from the moment that something asks for it (wide/both_environments.c).
   Until then these are null: what makes the list of the other kind of character, and what tells it of a change in this one. */
#ifndef _LIB_16
extern function _lib_make_environment;
extern void (__cdecl *_lib_tell_wide)(const char *text);
extern void (__cdecl *_lib_tell_narrow)(const wchar_t *text);
/* Makes the one that is not there, and sets the three. */
void __cdecl _lib_both_environments(void);
#endif

#endif
