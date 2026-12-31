/* character.h -- what a text is made of. Some sources are compiled twice: a source in wide/ defines WIDE_TEXT and takes in the narrow one, whose
   functions then have the names with "wide" in them. */
#ifndef CHARACTER_H
#define CHARACTER_H

#ifdef WIDE_TEXT
#include <stddef.h>
typedef wchar_t character;
#define CODE(c) (c)                     /* its number, without a sign */
#else
typedef char character;
#define CODE(c) ((unsigned char)(c))
#endif

#endif
