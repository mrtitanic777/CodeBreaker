/* switches: /AM /G2s /Oxs; /AS /G2s /Ox; /AL /G3s /Oxs; /AM /G3s /Os; /AMw /G3sw /Ox */
/* A cast of a variable is a place to Microsoft C, when it is no larger than the variable. */
unsigned results[40]; int n; void put(unsigned v) { results[n++] = v; }
char _far *p; int i; long l; char text[] = "abcdef"; long two[2] = { 0x00020001L, 0x00040003L };
int low(char _far *a) { return *(int *)((char *)&(unsigned char _far *)a); }
unsigned second(long a) { return *(unsigned *)((char *)&(unsigned long)a + 2); }
/* (in a function of its own: before (char)l = 5 in the same one, Microsoft C 8 leaves out what the low word is given) */
void set(long v) { l = v; }
int given(int a) { return (char)a = 300; }
void _far start(void) {
    int a = 0x1234; long b = 0x56789ABCL; int *q; char _far *c = text;
    p = text; ((char _far *)p)++; put(*p); (int _far *)p += 1; put(*p);
    (int)i = 5; put(i); (char)a = 7; put(a); (int)b += 5; put((unsigned)b); put((unsigned)(b >> 16));
    set(0x11112222L); (char)l = 5; put((unsigned)l); put((unsigned)(l >> 16)); q = &(int)l; put(*q); q = (int *)&(long)l; put(q[1]);
    put(low(c) == (int)(long)c); put(second(0x77778888L)); put(given(1)); put(*(unsigned *)((char *)&(char _far *)c + 2) == (unsigned)((long)c >> 16));
    (unsigned)two[1] = 9; put((unsigned)two[1]); put((unsigned)(two[1] >> 16)); (long)c = 0; put(c == 0); (char near *)p = text; put(*p);
    ((unsigned char)a)--; put(a); ++((char)a); put(a);
}
