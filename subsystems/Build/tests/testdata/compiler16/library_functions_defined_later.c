/* switches: /AM /G3s /Oxs; /AM /G2s /Ox */
/* Called before the file defines it, and never declared. */
unsigned strlen(const char *); char *strcpy(char *, const char *);
int b1(char *p) { return strlen(p); }
#pragma function(strlen)
unsigned strlen(const char *p) { return *p; }
int b2(char *p) { return strlen(p); }
int b3(char *p, char *q) { return strcmp(p, q); }
void b4(char *p, char *q) { strcat(p, q); }
