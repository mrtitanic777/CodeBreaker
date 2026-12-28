/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs; /AM /G3s /Oxs */
/* Loops, and what is kept in registers through them. */
struct node { int value; struct node *next; };
extern int table[];
int sum(int n) { int i, s = 0; for (i = 0; i < n; i++) s += i; return s; }
int sum_array(int *p, int n) { int s = 0; while (n--) s += *p++; return s; }
int sum_far_array(int _far *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i]; return s; }
int sum_table(void) { int i, s = 0; for (i = 0; i < 10; i++) s += table[i]; return s; }
int length(char *s) { int n = 0; while (*s++) n++; return n; }
int far_length(char _far *s) { int n = 0; while (*s++) n++; return n; }
void copy(char *to, char *from) { while (*to++ = *from++) ; }
void far_copy(char _far *to, char _far *from) { while (*to++ = *from++) ; }
void far_copy_n(char _far *to, char _far *from, int n) { while (n--) *to++ = *from++; }
void fill(char *p, char c, int n) { while (n-- > 0) *p++ = c; }
void clear_table(void) { int i; for (i = 0; i < 20; i++) table[i] = 0; }
int find(char *s, char c) { int i; for (i = 0; s[i]; i++) if (s[i] == c) return i; return -1; }
char _far *far_find(char _far *s, char c) { for (; *s; s++) if (*s == c) return s; return 0; }
int compare(char *a, char *b) { while (*a && *a == *b) { a++; b++; } return *a - *b; }
int count_nodes(struct node *p) { int n = 0; for (; p; p = p->next) n++; return n; }
struct node *find_node(struct node *p, int v) { while (p && p->value != v) p = p->next; return p; }
int greatest(int *p, int n) { int i, m = p[0]; for (i = 1; i < n; i++) if (p[i] > m) m = p[i]; return m; }
int power(int a, int n) { int r = 1; while (n > 0) { r *= a; n--; } return r; }
int gcd(int a, int b) { int t; while (b) { t = a % b; a = b; b = t; } return a; }
int to_number(char *s) { int n = 0; while (*s >= '0' && *s <= '9') n = n * 10 + (*s++ - '0'); return n; }
unsigned checksum(unsigned char _far *p, unsigned n) { unsigned s = 0; do { s = (s << 1) + *p++; } while (--n); return s; }
int count_bits(unsigned a) { int n = 0; while (a) { if (a & 1) n++; a >>= 1; } return n; }
void bubble(int *p, int n) {
    int i, j, t;
    for (i = 0; i < n - 1; i++)
        for (j = 0; j < n - i - 1; j++)
            if (p[j] > p[j + 1]) { t = p[j]; p[j] = p[j + 1]; p[j + 1] = t; }
}
