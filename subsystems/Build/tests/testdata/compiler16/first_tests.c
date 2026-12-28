/* switches: /AM /G2sw /Ox */
extern int g; extern int h(int); extern int t[];
int a1(int x) { int i; i = 0; if (x) goto in; i = 20; in: while (i < 10) { h(i); i++; } return i; }
int a2(int x) { int i = 0; if (x) { i = 30; goto test; } i = 0; test: while (i < 10) { h(i); i++; } return i; }
int a3(int x) { int i = 0; again: while (i < 10) { h(i); i++; if (i == x) goto again; } if (h(5)) { i = 12; goto again; } return i; }
int a4(void) { int i; for (i = 0; i < 10; i++) if (h(i)) continue; return i; }
int a5(void) { int i; for (i = 10; i < 10; i++) h(i); return i; }
int a6(void) { int i; for (i = 9; i >= 0; i--) h(i); return i; }
void a7(void) { unsigned i; for (i = 5; i > 0; i--) h(i); }
void a8(void) { int i, j; for (i = 0; i < 3; i++) for (j = 0; j < 4; j++) h(i + j); }
