/* switches: /AM /G2sw /Ox; /AM /G3s /Oxs; /AS /G2s /Ox */
/* Calls of _fastcall functions: which argument is in which register, and what is on the stack. */
#define F _near _fastcall
extern int F i1(int); extern int F i3(int,int,int); extern int F i5(int,int,int,int,int);
extern int F p1(int*); extern int F p3(int*,int*,int*); extern int F p4(int*,int*,int*,int*);
extern int F c4(char,char,char,char);
extern int F l1(long); extern int F l2(long,long);
extern int F il(int,long,int,int); extern int F iil(int,int,long,int);
extern int F ipp(int,int,int,int*); extern int F cp(char,int*,int);
extern int F fp(int _far*,int,int _far*,int); extern int F pl(int*,long,int);
extern int F lp(long,int*,int); extern int F li(long,int,int);
extern int F cl(char,long,char,char);
extern int F uc(unsigned char, signed char, unsigned, unsigned long);
extern int F pi(int*,int,int); extern int F ip(int,int*,int); extern int F iip(int,int,int*);
extern int F pc(int*,char,char); extern int F ppi(int*,int*,int);
extern int F fnp(int (_near *)(int), int);
extern int F seg(_segment, int);
int g[10];
int t1(void) { return i1(0x101); }
int t2(void) { return i3(0x101,0x102,0x103); }
int t3(void) { return i5(0x101,0x102,0x103,0x104,0x105); }
int t4(void) { return p1((int*)0x111); }
int t5(void) { return p3((int*)0x111,(int*)0x222,(int*)0x333); }
int t6(void) { return p4((int*)0x111,(int*)0x222,(int*)0x333,(int*)0x444); }
int t7(void) { return c4(0x11,0x22,0x33,0x44); }
int t8(void) { return l1(0x11112222L); }
int t9(void) { return l2(0x11112222L,0x33334444L); }
int ta(void) { return il(0x101,0x11112222L,0x103,0x104); }
int tb(void) { return iil(0x101,0x102,0x11112222L,0x104); }
int tc(void) { return ipp(0x101,0x102,0x103,(int*)0x444); }
int td(void) { return cp(0x11,(int*)0x222,0x103); }
int te(void) { return fp((int _far*)0x11112222L,0x102,(int _far*)0x33334444L,0x104); }
int tf(void) { return pl((int*)0x111,0x11112222L,0x103); }
int th(void) { return lp(0x11112222L,(int*)0x222,0x103); }
int ti(void) { return li(0x11112222L,0x102,0x103); }
int tj(void) { return cl(0x11,0x11112222L,0x33,0x44); }
int tk(void) { return uc(0x11,0x22,0x103,0x11112222L); }
int tl(void) { return pi((int*)0x111,0x102,0x103); }
int tm(void) { return ip(0x101,(int*)0x222,0x103); }
int tn(void) { return iip(0x101,0x102,(int*)0x333); }
int to(void) { return pc((int*)0x111,0x22,0x33); }
int tp(void) { return ppi((int*)0x111,(int*)0x222,0x103); }
int tq(void) { return fnp((int (_near*)(int))0x111, 0x102); }
int tr(void) { return seg((_segment)0x111, 0x102); }
