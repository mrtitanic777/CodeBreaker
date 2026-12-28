/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern long g; extern int i, j; extern int ea(long *); extern int e0(void);
int _near a1(int n) { long al[4]; ea(al); al[n & 3] %= -3; return ea(al); }
int _near a2(int n) { long al[4]; ea(al); al[i++ & 3] %= -3; return ea(al); }
int _near a3(int n) { long al[4]; ea(al); al[e0() & 3] %= -3; return ea(al); }
int _near a4(int n) { long al[4]; ea(al); for (n = 3; n >= 0; n--) { al[n & 3] %= -3; al[n & 3] >>= 4; } return ea(al); }
long _near a5(int n) { long al[4]; ea(al); return al[n & 3] %= -3; }
int _near a6(int n) { long al[4]; ea(al); al[n++] *= g; return ea(al) + n; }
int _near a7(int n) { long al[4]; ea(al); al[n & 3] <<= n; return ea(al); }
long _near a8(int n) { long al[4]; ea(al); return al[i++ & 3] *= 7; }
