int results[40]; int at; 
struct point { int x, y; char name[6]; long l; }; struct flags { unsigned a : 3, b : 5; int c : 4; unsigned d : 9; };
struct point points[3] = { { 1, 2, "one", 100000L }, { 3, 4, { 't', 'w' } }, 5 }; struct flags fl = { 5, 17, -3, 300 }; int table[] = { 10, 20, 30, 40 };
char *words[] = { "alpha", "beta", "gamma" }; char text[] = "text"; int *inner = &table[2]; static int counter = 7; struct point *second = points + 1; long big = 0x12345678L; char *in_text = text + 2;
static int fwd(int); int (*fp)(int) = fwd; unsigned char bytes[5] = { 200, 100 }; union { long l; int i[2]; } un = { 0x00020001L }; int grid[2][3] = { { 1, 2 }, { 3 } }; int far fv = 77; const int ck = 55; static char zeros[4];
void keep(int v) { results[at++] = v; }
static int fwd(int x) { static int calls; static int from = 100; calls++; return x + calls + from; }
int sum(struct point *p, int n) { int s = 0; while (n--) { s += p->x + p->y + p->name[0]; p++; } return s; }
int sw(int x) { switch (x) { case 1: return 5; case 2: case 3: x += 4; break; case 'a': x = 9; default: x--; } return x; }
long fact(int n) { return n < 2 ? 1L : n * fact(n - 1); }
void _far start(void) {
    int i; int local[4] = { 1, 2 }; char lt[] = "loc"; struct point copy; struct flags lf; unsigned u = 50000u; char c = -3;
    keep(sum(points, 3)); keep((int)(points[0].l >> 4)); keep(fl.a); keep(fl.b); keep(fl.c); keep(fl.d);
    for (i = 0; i < 4; i++) keep(table[i] + local[i]);
    keep(words[1][2]); keep(*inner); keep(second->y); keep(in_text[0]); keep(fp(1)); keep((*fp)(2)); keep(bytes[0] + bytes[4]); keep(un.i[1]); keep(grid[1][0] + grid[0][1] * 10); keep(fv); fv = 5; keep(fv + ck + zeros[2]);
    copy = points[0]; copy.name[1]++; keep(copy.name[1]); lf = fl; lf.b = 9; lf.c++; keep(lf.b); keep(lf.c); lf.a |= 6; keep(lf.a); keep(lt[2] + sizeof lt); keep(sw(1)); keep(sw(3)); keep(sw('a')); keep(sw(50));
    keep((int)fact(7)); keep((int)(fact(9) >> 16)); keep(u / 7); keep(c / 2); keep(c >> 1); keep((unsigned char)c); keep((int)(big >> 8)); do { i--; if (i == 2) continue; counter += i; } while (i); keep(counter);
}
