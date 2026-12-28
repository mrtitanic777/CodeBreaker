/* switches: /O1 /Gz; /O2 /Gz */
struct point { int x, y; }; struct mixed { char kind; short size; int count; struct mixed *next; char name[8]; }; struct flags { unsigned a : 1, b : 3, c : 12; int rest; };
struct large { int v[12]; };
struct point here; struct mixed list[4]; struct flags bits; extern int __stdcall take_point(struct point); extern int __stdcall one_std(int);
int point_sum(struct point *p) { return p->x + p->y; }
void point_set(struct point *p, int x, int y) { p->x = x; p->y = y; }
void point_clear(struct point *p) { p->x = 0; p->y = 0; }
void point_copy(struct point *a, const struct point *b) { *a = *b; }
void large_copy(struct large *a, const struct large *b) { *a = *b; }
int point_by_value(struct point p) { return p.x - p.y; }
int point_pass(struct point *p) { return take_point(*p); }
struct point point_make(int x, int y) { struct point p; p.x = x; p.y = y; return p; }
int mixed_kind(const struct mixed *m) { return m->kind; }
int mixed_size(const struct mixed *m) { return m->size; }
int mixed_of_list(int i) { return list[i].count; }
void mixed_set(int i, int n) { list[i].count = n; }
struct mixed *mixed_last(struct mixed *m) { while (m->next) m = m->next; return m; }
int list_length(const struct mixed *m) { int n = 0; for (; m; m = m->next) n++; return n; }
int bits_b(void) { return bits.b; }
void bits_set_a(void) { bits.a = 1; }
void bits_set_c(int v) { bits.c = v; }
int bits_test(struct flags *f) { if (f->a) return f->rest; return 0; }
int element(const int *p, int i) { return p[i]; }
int element_next(const int *p, int i) { return p[i + 1]; }
short element_word(const short *p, int i) { return p[i]; }
void element_set(char *p, int i, char v) { p[i] = v; }
void element_add(int *p, int i, int v) { p[i] += v; }
int two_deep(int **p, int i, int j) { return p[i][j]; }
void swap_two(int *a, int *b) { int t = *a; *a = *b; *b = t; }
int local_array(int i) { int a[4]; a[0] = 1; a[1] = 2; a[2] = 3; a[3] = i; return a[i & 3]; }
int next_call(struct mixed *m) { if (m && m->next) return one_std(m->next->count); return 0; }
