/* _lib_make_environment _lib_tell_wide _lib_tell_narrow: what joins the environment in narrow and in wide characters, in a program that has both */
#include "../../program/variables.h"

function _lib_make_environment = 0;
void (__cdecl *_lib_tell_wide)(const char *text) = 0;
void (__cdecl *_lib_tell_narrow)(const wchar_t *text) = 0;

