/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs */
struct s3 { char a[3]; };
struct o3 { int k; struct s3 m; struct s3 arr[4]; };
extern struct s3 g3, h3, v3[10];
extern struct o3 o3, *po3;
extern void use3(void *);
void ll3(void) { struct s3 a, b; use3(&a); b = a; use3(&b); }
void lg3(void) { struct s3 a; a = g3; use3(&a); }
void gl3(void) { struct s3 a; use3(&a); g3 = a; }
void pg3(struct s3 *p) { *p = g3; }
void gp3(struct s3 *p) { g3 = *p; }
void pl3(struct s3 *p) { struct s3 a; use3(&a); *p = a; }
void lp3(struct s3 *p) { struct s3 a; a = *p; use3(&a); }
void rg3(struct o3 *p, struct s3 *q) { *q = p->m; }
void rp3(struct o3 *p, struct s3 *q) { p->m = *q; }
void ac3(void) { v3[1] = v3[3]; }
void av3(int i, int j) { v3[i] = v3[j]; }
void mm3(void) { o3.arr[2] = o3.m; }
void gm3(void) { g3 = o3.m; }
void am3(struct o3 *p) { p->m = g3; }
void ma3(struct o3 *p) { g3 = p->m; }
void mp3(struct o3 *p, struct o3 *q) { p->m = q->arr[1]; }
void pp3(void) { po3->m = po3->arr[0]; }
void two3(struct s3 *p, struct s3 *q) { *p = *q; p[1] = q[1]; }
int ret3(struct s3 *p, int x) { *p = g3; return x + 1; }
void lm3(void) { struct o3 a, b; use3(&a); b.m = a.m; use3(&b); }
void la3(void) { struct s3 a[2]; use3(a); a[1] = a[0]; use3(a); }
void lop3(struct s3 *p, struct s3 *q, int n) { while (n--) *p++ = *q++; }
void idx3(struct s3 *p, int n) { int i; for (i = 0; i < n; i++) p[i] = g3; }
struct s4 { char a[4]; };
struct o4 { int k; struct s4 m; struct s4 arr[4]; };
extern struct s4 g4, h4, v4[10];
extern struct o4 o4, *po4;
extern void use4(void *);
void ll4(void) { struct s4 a, b; use4(&a); b = a; use4(&b); }
void lg4(void) { struct s4 a; a = g4; use4(&a); }
void gl4(void) { struct s4 a; use4(&a); g4 = a; }
void pg4(struct s4 *p) { *p = g4; }
void gp4(struct s4 *p) { g4 = *p; }
void pl4(struct s4 *p) { struct s4 a; use4(&a); *p = a; }
void lp4(struct s4 *p) { struct s4 a; a = *p; use4(&a); }
void rg4(struct o4 *p, struct s4 *q) { *q = p->m; }
void rp4(struct o4 *p, struct s4 *q) { p->m = *q; }
void ac4(void) { v4[1] = v4[3]; }
void av4(int i, int j) { v4[i] = v4[j]; }
void mm4(void) { o4.arr[2] = o4.m; }
void gm4(void) { g4 = o4.m; }
void am4(struct o4 *p) { p->m = g4; }
void ma4(struct o4 *p) { g4 = p->m; }
void mp4(struct o4 *p, struct o4 *q) { p->m = q->arr[1]; }
void pp4(void) { po4->m = po4->arr[0]; }
void two4(struct s4 *p, struct s4 *q) { *p = *q; p[1] = q[1]; }
int ret4(struct s4 *p, int x) { *p = g4; return x + 1; }
void lm4(void) { struct o4 a, b; use4(&a); b.m = a.m; use4(&b); }
void la4(void) { struct s4 a[2]; use4(a); a[1] = a[0]; use4(a); }
void lop4(struct s4 *p, struct s4 *q, int n) { while (n--) *p++ = *q++; }
void idx4(struct s4 *p, int n) { int i; for (i = 0; i < n; i++) p[i] = g4; }
struct s5 { char a[5]; };
struct o5 { int k; struct s5 m; struct s5 arr[4]; };
extern struct s5 g5, h5, v5[10];
extern struct o5 o5, *po5;
extern void use5(void *);
void ll5(void) { struct s5 a, b; use5(&a); b = a; use5(&b); }
void lg5(void) { struct s5 a; a = g5; use5(&a); }
void gl5(void) { struct s5 a; use5(&a); g5 = a; }
void pg5(struct s5 *p) { *p = g5; }
void gp5(struct s5 *p) { g5 = *p; }
void pl5(struct s5 *p) { struct s5 a; use5(&a); *p = a; }
void lp5(struct s5 *p) { struct s5 a; a = *p; use5(&a); }
void rg5(struct o5 *p, struct s5 *q) { *q = p->m; }
void rp5(struct o5 *p, struct s5 *q) { p->m = *q; }
void ac5(void) { v5[1] = v5[3]; }
void av5(int i, int j) { v5[i] = v5[j]; }
void mm5(void) { o5.arr[2] = o5.m; }
void gm5(void) { g5 = o5.m; }
void am5(struct o5 *p) { p->m = g5; }
void ma5(struct o5 *p) { g5 = p->m; }
void mp5(struct o5 *p, struct o5 *q) { p->m = q->arr[1]; }
void pp5(void) { po5->m = po5->arr[0]; }
void two5(struct s5 *p, struct s5 *q) { *p = *q; p[1] = q[1]; }
int ret5(struct s5 *p, int x) { *p = g5; return x + 1; }
void lm5(void) { struct o5 a, b; use5(&a); b.m = a.m; use5(&b); }
void la5(void) { struct s5 a[2]; use5(a); a[1] = a[0]; use5(a); }
void lop5(struct s5 *p, struct s5 *q, int n) { while (n--) *p++ = *q++; }
void idx5(struct s5 *p, int n) { int i; for (i = 0; i < n; i++) p[i] = g5; }
struct s6 { char a[6]; };
struct o6 { int k; struct s6 m; struct s6 arr[4]; };
extern struct s6 g6, h6, v6[10];
extern struct o6 o6, *po6;
extern void use6(void *);
void ll6(void) { struct s6 a, b; use6(&a); b = a; use6(&b); }
void lg6(void) { struct s6 a; a = g6; use6(&a); }
void gl6(void) { struct s6 a; use6(&a); g6 = a; }
void pg6(struct s6 *p) { *p = g6; }
void gp6(struct s6 *p) { g6 = *p; }
void pl6(struct s6 *p) { struct s6 a; use6(&a); *p = a; }
void lp6(struct s6 *p) { struct s6 a; a = *p; use6(&a); }
void rg6(struct o6 *p, struct s6 *q) { *q = p->m; }
void rp6(struct o6 *p, struct s6 *q) { p->m = *q; }
void ac6(void) { v6[1] = v6[3]; }
void av6(int i, int j) { v6[i] = v6[j]; }
void mm6(void) { o6.arr[2] = o6.m; }
void gm6(void) { g6 = o6.m; }
void am6(struct o6 *p) { p->m = g6; }
void ma6(struct o6 *p) { g6 = p->m; }
void mp6(struct o6 *p, struct o6 *q) { p->m = q->arr[1]; }
void pp6(void) { po6->m = po6->arr[0]; }
void two6(struct s6 *p, struct s6 *q) { *p = *q; p[1] = q[1]; }
int ret6(struct s6 *p, int x) { *p = g6; return x + 1; }
void lm6(void) { struct o6 a, b; use6(&a); b.m = a.m; use6(&b); }
void la6(void) { struct s6 a[2]; use6(a); a[1] = a[0]; use6(a); }
void lop6(struct s6 *p, struct s6 *q, int n) { while (n--) *p++ = *q++; }
void idx6(struct s6 *p, int n) { int i; for (i = 0; i < n; i++) p[i] = g6; }
struct s8 { char a[8]; };
struct o8 { int k; struct s8 m; struct s8 arr[4]; };
extern struct s8 g8, h8, v8[10];
extern struct o8 o8, *po8;
extern void use8(void *);
void ll8(void) { struct s8 a, b; use8(&a); b = a; use8(&b); }
void lg8(void) { struct s8 a; a = g8; use8(&a); }
void gl8(void) { struct s8 a; use8(&a); g8 = a; }
void pg8(struct s8 *p) { *p = g8; }
void gp8(struct s8 *p) { g8 = *p; }
void pl8(struct s8 *p) { struct s8 a; use8(&a); *p = a; }
void lp8(struct s8 *p) { struct s8 a; a = *p; use8(&a); }
void rg8(struct o8 *p, struct s8 *q) { *q = p->m; }
void rp8(struct o8 *p, struct s8 *q) { p->m = *q; }
void ac8(void) { v8[1] = v8[3]; }
void av8(int i, int j) { v8[i] = v8[j]; }
void mm8(void) { o8.arr[2] = o8.m; }
void gm8(void) { g8 = o8.m; }
void am8(struct o8 *p) { p->m = g8; }
void ma8(struct o8 *p) { g8 = p->m; }
void mp8(struct o8 *p, struct o8 *q) { p->m = q->arr[1]; }
void pp8(void) { po8->m = po8->arr[0]; }
void two8(struct s8 *p, struct s8 *q) { *p = *q; p[1] = q[1]; }
int ret8(struct s8 *p, int x) { *p = g8; return x + 1; }
void lm8(void) { struct o8 a, b; use8(&a); b.m = a.m; use8(&b); }
void la8(void) { struct s8 a[2]; use8(a); a[1] = a[0]; use8(a); }
void lop8(struct s8 *p, struct s8 *q, int n) { while (n--) *p++ = *q++; }
void idx8(struct s8 *p, int n) { int i; for (i = 0; i < n; i++) p[i] = g8; }
struct s10 { char a[10]; };
struct o10 { int k; struct s10 m; struct s10 arr[4]; };
extern struct s10 g10, h10, v10[10];
extern struct o10 o10, *po10;
extern void use10(void *);
void ll10(void) { struct s10 a, b; use10(&a); b = a; use10(&b); }
void lg10(void) { struct s10 a; a = g10; use10(&a); }
void gl10(void) { struct s10 a; use10(&a); g10 = a; }
void pg10(struct s10 *p) { *p = g10; }
void gp10(struct s10 *p) { g10 = *p; }
void pl10(struct s10 *p) { struct s10 a; use10(&a); *p = a; }
void lp10(struct s10 *p) { struct s10 a; a = *p; use10(&a); }
void rg10(struct o10 *p, struct s10 *q) { *q = p->m; }
void rp10(struct o10 *p, struct s10 *q) { p->m = *q; }
void ac10(void) { v10[1] = v10[3]; }
void av10(int i, int j) { v10[i] = v10[j]; }
void mm10(void) { o10.arr[2] = o10.m; }
void gm10(void) { g10 = o10.m; }
void am10(struct o10 *p) { p->m = g10; }
void ma10(struct o10 *p) { g10 = p->m; }
void mp10(struct o10 *p, struct o10 *q) { p->m = q->arr[1]; }
void pp10(void) { po10->m = po10->arr[0]; }
void two10(struct s10 *p, struct s10 *q) { *p = *q; p[1] = q[1]; }
int ret10(struct s10 *p, int x) { *p = g10; return x + 1; }
void lm10(void) { struct o10 a, b; use10(&a); b.m = a.m; use10(&b); }
void la10(void) { struct s10 a[2]; use10(a); a[1] = a[0]; use10(a); }
void lop10(struct s10 *p, struct s10 *q, int n) { while (n--) *p++ = *q++; }
void idx10(struct s10 *p, int n) { int i; for (i = 0; i < n; i++) p[i] = g10; }
struct s11 { char a[11]; };
struct o11 { int k; struct s11 m; struct s11 arr[4]; };
extern struct s11 g11, h11, v11[10];
extern struct o11 o11, *po11;
extern void use11(void *);
void ll11(void) { struct s11 a, b; use11(&a); b = a; use11(&b); }
void lg11(void) { struct s11 a; a = g11; use11(&a); }
void gl11(void) { struct s11 a; use11(&a); g11 = a; }
void pg11(struct s11 *p) { *p = g11; }
void gp11(struct s11 *p) { g11 = *p; }
void pl11(struct s11 *p) { struct s11 a; use11(&a); *p = a; }
void lp11(struct s11 *p) { struct s11 a; a = *p; use11(&a); }
void rg11(struct o11 *p, struct s11 *q) { *q = p->m; }
void rp11(struct o11 *p, struct s11 *q) { p->m = *q; }
void ac11(void) { v11[1] = v11[3]; }
void av11(int i, int j) { v11[i] = v11[j]; }
void mm11(void) { o11.arr[2] = o11.m; }
void gm11(void) { g11 = o11.m; }
void am11(struct o11 *p) { p->m = g11; }
void ma11(struct o11 *p) { g11 = p->m; }
void mp11(struct o11 *p, struct o11 *q) { p->m = q->arr[1]; }
void pp11(void) { po11->m = po11->arr[0]; }
void two11(struct s11 *p, struct s11 *q) { *p = *q; p[1] = q[1]; }
int ret11(struct s11 *p, int x) { *p = g11; return x + 1; }
void lm11(void) { struct o11 a, b; use11(&a); b.m = a.m; use11(&b); }
void la11(void) { struct s11 a[2]; use11(a); a[1] = a[0]; use11(a); }
void lop11(struct s11 *p, struct s11 *q, int n) { while (n--) *p++ = *q++; }
void idx11(struct s11 *p, int n) { int i; for (i = 0; i < n; i++) p[i] = g11; }
struct s12 { char a[12]; };
struct o12 { int k; struct s12 m; struct s12 arr[4]; };
extern struct s12 g12, h12, v12[10];
extern struct o12 o12, *po12;
extern void use12(void *);
void ll12(void) { struct s12 a, b; use12(&a); b = a; use12(&b); }
void lg12(void) { struct s12 a; a = g12; use12(&a); }
void gl12(void) { struct s12 a; use12(&a); g12 = a; }
void pg12(struct s12 *p) { *p = g12; }
void gp12(struct s12 *p) { g12 = *p; }
void pl12(struct s12 *p) { struct s12 a; use12(&a); *p = a; }
void lp12(struct s12 *p) { struct s12 a; a = *p; use12(&a); }
void rg12(struct o12 *p, struct s12 *q) { *q = p->m; }
void rp12(struct o12 *p, struct s12 *q) { p->m = *q; }
void ac12(void) { v12[1] = v12[3]; }
void av12(int i, int j) { v12[i] = v12[j]; }
void mm12(void) { o12.arr[2] = o12.m; }
void gm12(void) { g12 = o12.m; }
void am12(struct o12 *p) { p->m = g12; }
void ma12(struct o12 *p) { g12 = p->m; }
void mp12(struct o12 *p, struct o12 *q) { p->m = q->arr[1]; }
void pp12(void) { po12->m = po12->arr[0]; }
void two12(struct s12 *p, struct s12 *q) { *p = *q; p[1] = q[1]; }
int ret12(struct s12 *p, int x) { *p = g12; return x + 1; }
void lm12(void) { struct o12 a, b; use12(&a); b.m = a.m; use12(&b); }
void la12(void) { struct s12 a[2]; use12(a); a[1] = a[0]; use12(a); }
void lop12(struct s12 *p, struct s12 *q, int n) { while (n--) *p++ = *q++; }
void idx12(struct s12 *p, int n) { int i; for (i = 0; i < n; i++) p[i] = g12; }
