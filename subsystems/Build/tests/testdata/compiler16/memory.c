/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs; /AM /G3s /Oxs */
/* Variables, pointers near and far, arrays and structures. */
struct point { int x, y; };
struct item { struct point at; char kind; char flags; long size; struct item *next; };
struct far_item { struct point at; char kind; char flags; long size; struct far_item _far *next; };
extern int number;
extern unsigned char letter;
extern long total;
extern int table[];
extern char text[];
extern struct item first;
extern int _far distant;
extern struct point points[10];
extern char _far *cursor;
extern struct item *head;
int get_number(void) { return number; }
void set_number(int a) { number = a; }
void clear_number(void) { number = 0; }
void set_constant(void) { number = 100; }
void count_up(void) { number++; }
void count_down(void) { number--; }
void add_to_number(int a) { number += a; }
int next_number(void) { return ++number; }
int previous_value(void) { return number++; }
int get_letter(void) { return letter; }
void set_letter(char c) { letter = c; }
int get_distant(void) { return distant; }
void set_distant(int a) { distant = a; }
int read_table(int i) { return table[i]; }
void write_table(int i, int a) { table[i] = a; }
int read_text(int i) { return text[i]; }
int read_pointer(int *p) { return *p; }
void write_pointer(int *p, int a) { *p = a; }
int read_far(int _far *p) { return *p; }
void write_far(int _far *p, int a) { *p = a; }
int read_index(int *p, int i) { return p[i]; }
int read_far_index(int _far *p, int i) { return p[i]; }
int read_field(struct item *p) { return p->at.y; }
int read_kind(struct item *p) { return p->kind; }
int read_far_field(struct far_item _far *p) { return p->at.y; }
void write_fields(struct item *p, int x, int y) { p->at.x = x; p->at.y = y; p->kind = 3; }
void write_far_fields(struct far_item _far *p, int x, int y) { p->at.x = x; p->at.y = y; p->kind = 3; }
void set_flag(struct item *p) { p->flags |= 0x20; }
void clear_flag(struct item *p) { p->flags &= ~0x20; }
int test_flag(struct item *p) { if (p->flags & 0x20) return p->at.x; return 0; }
int point_x(int i) { return points[i].x; }
void move_point(struct point *p, int dx, int dy) { p->x += dx; p->y += dy; }
void swap(int *a, int *b) { int t = *a; *a = *b; *b = t; }
struct item *next_item(struct item *p) { return p->next; }
struct item *second_item(void) { return head->next; }
char _far *get_cursor(void) { return cursor; }
void set_cursor(char _far *p) { cursor = p; }
int read_cursor(void) { return *cursor++; }
int *address_of(int i) { return &table[i]; }
int _far *far_address(int _far *p) { return p + 4; }
int is_null(char _far *p) { return p == 0; }
void clear_point(struct point _far *p) { p->x = 0; p->y = 0; }
void copy_point(struct point _far *to, struct point _far *from) { *to = *from; }
void copy_item(struct item *to, struct item *from) { *to = *from; }
int first_kind(void) { return first.kind; }
