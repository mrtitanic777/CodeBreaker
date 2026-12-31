/* child.h -- programs that a DOS program starts. */
#ifndef CHILD_H
#define CHILD_H

/* These variables in a segment of their own, as DOS wants them; null: those of this program. 0: there is no room. */
unsigned __cdecl _dos_environment(const char *const *variables);
/* The program `path` to its end. `line`: what stands behind its name; `code`: its exit code. */
int __cdecl _dos_child(const char *path, const char *line, const char *const *variables, int *code);
/* No line is longer. */
#define MOST_IN_A_LINE 126

#endif
