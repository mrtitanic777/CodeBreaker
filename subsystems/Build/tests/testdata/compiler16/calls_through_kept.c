/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs */
/* a far pointer to a function that is tested, set and called: its offset may be in a register while its segment is in the frame */
typedef int __cdecl code();
extern int g;
extern unsigned go, gs;
extern int _far f(int);
int _far _loadds a1(code _far *p, int n) {
    if ((((unsigned *)&p)[1] == 0 && (unsigned)p == 0) || n < 0) n = 0;
    if (n == 0) p = (code _far *)0;
    if (f(n)) { if (((unsigned *)&p)[1] != 0 || (unsigned)p != 0) (*p)(n); return 0; }
    go = (unsigned)p; gs = ((unsigned *)&p)[1];
    if (((unsigned *)&p)[1] != 0 || (unsigned)p != 0) g = n;
    return 1;
}
int a2(code _far *p) { if (!p) return 0; g = (*p)(1); return (*p)(2); }
int a3(code _far *p, int n) { while (n--) p = (code _far *)((char _far *)p + 2); return (*p)(n); }
