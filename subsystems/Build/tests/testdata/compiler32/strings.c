/* switches: /O1 /Gz; /O2 /Gz */
typedef unsigned int size_t; size_t __cdecl strlen(const char *); char *__cdecl strcpy(char *, const char *); int __cdecl strcmp(const char *, const char *); char *__cdecl strcat(char *, const char *);
void *__cdecl memcpy(void *, const void *, size_t); void *__cdecl memset(void *, int, size_t); int __cdecl memcmp(const void *, const void *, size_t);
extern int __stdcall take_text(const char *); char text[80]; int numbers[32];
int text_length(const char *s) { return strlen(s); }
void text_copy(const char *s) { strcpy(text, s); }
int text_same(const char *a, const char *b) { return strcmp(a, b) == 0; }
void text_join(char *a, const char *b) { strcat(a, b); }
void bytes_copy(char *a, const char *b, unsigned n) { memcpy(a, b, n); }
void bytes_copy_16(char *a, const char *b) { memcpy(a, b, 16); }
void bytes_clear(char *a, unsigned n) { memset(a, 0, n); }
void numbers_clear(void) { memset(numbers, 0, sizeof numbers); }
int bytes_same(const char *a, const char *b) { return memcmp(a, b, 8) == 0; }
int pass_text(void) { return take_text("a text"); }
const char *give_text(int a) { return a ? "yes" : "no"; }
int first_letter(const char *s) { return s[0] == 'x'; }
int local_text(void) { char t[16]; strcpy(t, "abc"); return take_text(t); }
