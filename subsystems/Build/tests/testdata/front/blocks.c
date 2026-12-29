/* jumps out of __finally, cases within a __try, based pointers, 32 bits (run beside today's compiler) */
int results[60]; int at; int *nothing; int trace;
void keep(int v) { results[at++] = v; }
int g(int n) { trace = trace * 10 + n; return n; }
int a(int n) { __try { if (n == 3) *nothing = 1; g(n); } __finally { return g(2) + n; } }
int b(int n) { __try { g(n); } __finally { if (n) goto out; g(3); } g(4); out: return 5; }
int c(int n) { __try { __try { g(n); if (n) *nothing = 1; } __finally { return n + 7; } } __except (1) { g(8); } return 9; }
int d(int n) { int i, s = 0; for (i = 0; i < 5; i++) { __try { s += i; } __finally { if (i == n) break; if (i == 1) continue; s += 100; } s += 1000; } return s; }
int e(int n) { __try { __try { __try { g(1); } __finally { if (n) return g(5); } } __finally { g(6); } } __finally { g(7); } return 0; }
int h(int n) { __try { switch (n) { case 0: return 1; case 1: break; case 2: goto end; } g(1); } __finally { g(2); } g(3); end: return 4; }
char *base, *other; int block[12]; struct s { int a, b; };
int __based(base) *bp, __based(base) *bq; int __based(other) *bo; struct s __based(base) *sp;
int based(void) {
    int *p = &block[3], n = 0; base = (char *)block; other = (char *)&block[1];
    bp = (int __based(base) *)p; keep((int)bp); *bp = 77; keep(block[3]);
    bo = (int __based(other) *)bp; keep((int)bo); keep(*bo);
    sp = (struct s __based(base) *)bp; sp->b = 5; keep(block[4]); bq = bp + 2; *bq++ = 9; keep(block[5]); keep((int)bq); keep(bq - bp);
    p = (int *)bq; keep(p == &block[6]); keep(p == (int *)bp); bp = 0; keep(bp == 0); keep(!bp); base += 4; bp = (int __based(base) *)8; keep(*bp);
    keep(bp[1]); bp = bq; keep(bp == bq);
    return n;
}
void start(void) {
    int i;
    keep(a(1)); __try { keep(a(3)); } __except (1) { keep(-1); } keep(trace); trace = 0;
    keep(b(0)); keep(b(1)); keep(trace); trace = 0;
    keep(c(0)); keep(c(1)); keep(trace); trace = 0;
    for (i = 0; i < 6; i += 2) keep(d(i)); keep(e(0)); keep(e(1)); keep(trace); trace = 0;
   
    for (i = 0; i < 3; i++) keep(h(i)); keep(trace);
    based();
}
