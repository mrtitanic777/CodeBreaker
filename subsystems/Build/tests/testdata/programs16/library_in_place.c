/* switches: /AM /G2s /Oxs; /AS /G0s /Ox; /AL /G2s /Oxs; /AC /G2s /Ox; /AL /G3s /Oxs; /AMw /G2s /Oxs; /AT /G2s /Oxs */
/* The functions the compiler makes in place, with values, places, calls and far pointers as their arguments. */
unsigned results[120]; int n;
void _far put(unsigned v) { results[n++] = v; }
unsigned _cdecl strlen(const char *); int _cdecl strcmp(const char *, const char *); char *_cdecl strcpy(char *, const char *); char *_cdecl strcat(char *, const char *); void *_cdecl memcpy(void *, const void *, unsigned); void *_cdecl memset(void *, int, unsigned); int _cdecl memcmp(const void *, const void *, unsigned);
void _far *_far _cdecl _fmemcpy(void _far *, const void _far *, unsigned); unsigned _far _cdecl _fstrlen(const char _far *); void _far *_far _cdecl _fmemset(void _far *, int, unsigned); int _far _cdecl _fstrcmp(const char _far *, const char _far *); char _far *_far _cdecl _fstrcpy(char _far *, const char _far *); char _far *_far _cdecl _fstrcat(char _far *, const char _far *); int _far _cdecl _fmemcmp(const void _far *, const void _far *, unsigned);
#pragma intrinsic(strlen, strcmp, strcpy, strcat, memcpy, memset, memcmp, _fmemcpy, _fstrlen, _fmemset, _fstrcmp, _fstrcpy, _fstrcat, _fmemcmp)
char one[40] = "one text", two[40] = "two texts"; char _far distant[40]; char *names[3] = { one, two, one + 4 };
int sign(int v) { return v < 0 ? -1 : v > 0; } int turn(int i) { return i ^ 1; } char *_far which(int i) { return names[i]; }
int lengths(int i) { return strlen(names[i]) * 100 + strlen(which(turn(i))) + strlen("four") + _fstrlen(distant + i) * 1000; }
int compares(int i) { int r = sign(strcmp(names[i], names[turn(i)])); r = r * 3 + sign(memcmp(one, two, i + 1)); r = r * 3 + sign(_fstrcmp(distant, distant + i)); r = r * 3 + (strcmp(which(i), which(i)) == 0); r = r * 3 + sign(_fmemcmp(distant, one, 3)); return r; }
int copies(int i) { static char here[40]; char _far *far_here = here; here[14] = 3; strcpy(here, names[i]); strcat(here, which(2)); put(here[i] + here[9]); memcpy(here + 1, two + i, 7); put(here[2] + here[7]); memset(here, 'x', i + 3); put(here[i + 2] + here[i + 3]); _fmemcpy(far_here + 2, distant + i, 9); put(here[5]); _fmemset(far_here + i, i, 4); put(here[i + 3] + here[i + 5]); put(*strcpy(here, one + i)); put(*_fstrcpy(far_here, distant + 2) + here[3]); _fstrcat(far_here, distant); put(strlen(here)); return here[14]; }
void _far start(void) { int i; for (i = 0; i < 14; i++) distant[i] = "a distant one"[i]; for (i = 0; i < 2; i++) { put(lengths(i)); put(compares(i)); put(copies(i)); } }
