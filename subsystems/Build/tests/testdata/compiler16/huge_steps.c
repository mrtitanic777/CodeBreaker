/* switches: /AM /G2s /Oxs; /AM /G2s /Ox; /AS /G2s /Oxs; /AL /G2s /Oxs; /AM /G0s /Oxs; /AH /G2s /Oxs */
/* Huge pointers moved by a number: by the carry when it fits an int, by the shift when it does not. */
char _huge *p;
struct wide { int a[3]; long b; } _huge *w;
void more(void) { p++; }
void less(void) { p--; }
void by_most(void) { p += 0x7FFF; }
void by_too_many(void) { p += 0x8000L; }
void back_most(void) { p -= 0x8000L; }
void back_too_many(void) { p -= 0x8001L; }
char _huge *given_new(void) { return ++p; }
char _huge *given_old(void) { return p++; }
int read_new(void) { return *++p; }
int read_old(void) { return *p--; }
char _huge *further(char _huge *q) { return q + 5; }
char _huge *nearer(char _huge *q) { return q - 5; }
char _huge *far_off(char _huge *q) { return q + 0x12345L; }
void of_records(void) { w += 2; }
long member(struct wide _huge *q) { return q[1].b; }
void through(char _huge **q) { ++*q; }
int through_old(char _huge **q) { return *(*q)++; }
char _huge *by_variable(char _huge *q, int i) { return q + i; }
void copied(char _huge *to, char _huge *from) { while (*to++ = *from++) ; }
