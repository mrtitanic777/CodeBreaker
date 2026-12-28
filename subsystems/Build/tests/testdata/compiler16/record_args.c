/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs */
struct s1 { char a[1]; }; extern struct s1 g1; extern struct s1 _far f1; extern struct s1 v1[];
extern void t1(struct s1); extern void u1(struct s1, struct s1, int); extern void _pascal q1(int, struct s1); extern void use1(void*);
void a1(void) { t1(g1); }
void l1(void) { struct s1 a; use1(&a); t1(a); }
void p1(struct s1 *p) { t1(*p); }
void f1_(struct s1 _far *p) { t1(*p); }
void g1_(void) { t1(f1); }
void e1(int i) { t1(v1[i]); }
void u1_(struct s1 *p, int x) { u1(g1, *p, x); x = x + 1; t1(*p); }
void q1_(struct s1 *p, int x) { q1(x, *p); }
int in1(struct s1 a, int y) { return a.a[0] + y; }
void pa1(struct s1 a) { t1(a); }
struct s2 { char a[2]; }; extern struct s2 g2; extern struct s2 _far f2; extern struct s2 v2[];
extern void t2(struct s2); extern void u2(struct s2, struct s2, int); extern void _pascal q2(int, struct s2); extern void use2(void*);
void a2(void) { t2(g2); }
void l2(void) { struct s2 a; use2(&a); t2(a); }
void p2(struct s2 *p) { t2(*p); }
void f2_(struct s2 _far *p) { t2(*p); }
void g2_(void) { t2(f2); }
void e2(int i) { t2(v2[i]); }
void u2_(struct s2 *p, int x) { u2(g2, *p, x); x = x + 1; t2(*p); }
void q2_(struct s2 *p, int x) { q2(x, *p); }
int in2(struct s2 a, int y) { return a.a[0] + y; }
void pa2(struct s2 a) { t2(a); }
struct s3 { char a[3]; }; extern struct s3 g3; extern struct s3 _far f3; extern struct s3 v3[];
extern void t3(struct s3); extern void u3(struct s3, struct s3, int); extern void _pascal q3(int, struct s3); extern void use3(void*);
void a3(void) { t3(g3); }
void l3(void) { struct s3 a; use3(&a); t3(a); }
void p3(struct s3 *p) { t3(*p); }
void f3_(struct s3 _far *p) { t3(*p); }
void g3_(void) { t3(f3); }
void e3(int i) { t3(v3[i]); }
void u3_(struct s3 *p, int x) { u3(g3, *p, x); x = x + 1; t3(*p); }
void q3_(struct s3 *p, int x) { q3(x, *p); }
int in3(struct s3 a, int y) { return a.a[0] + y; }
void pa3(struct s3 a) { t3(a); }
struct s4 { char a[4]; }; extern struct s4 g4; extern struct s4 _far f4; extern struct s4 v4[];
extern void t4(struct s4); extern void u4(struct s4, struct s4, int); extern void _pascal q4(int, struct s4); extern void use4(void*);
void a4(void) { t4(g4); }
void l4(void) { struct s4 a; use4(&a); t4(a); }
void p4(struct s4 *p) { t4(*p); }
void f4_(struct s4 _far *p) { t4(*p); }
void g4_(void) { t4(f4); }
void e4(int i) { t4(v4[i]); }
void u4_(struct s4 *p, int x) { u4(g4, *p, x); x = x + 1; t4(*p); }
void q4_(struct s4 *p, int x) { q4(x, *p); }
int in4(struct s4 a, int y) { return a.a[0] + y; }
void pa4(struct s4 a) { t4(a); }
struct s5 { char a[5]; }; extern struct s5 g5; extern struct s5 _far f5; extern struct s5 v5[];
extern void t5(struct s5); extern void u5(struct s5, struct s5, int); extern void _pascal q5(int, struct s5); extern void use5(void*);
void a5(void) { t5(g5); }
void l5(void) { struct s5 a; use5(&a); t5(a); }
void p5(struct s5 *p) { t5(*p); }
void f5_(struct s5 _far *p) { t5(*p); }
void g5_(void) { t5(f5); }
void e5(int i) { t5(v5[i]); }
void u5_(struct s5 *p, int x) { u5(g5, *p, x); x = x + 1; t5(*p); }
void q5_(struct s5 *p, int x) { q5(x, *p); }
int in5(struct s5 a, int y) { return a.a[0] + y; }
void pa5(struct s5 a) { t5(a); }
struct s6 { char a[6]; }; extern struct s6 g6; extern struct s6 _far f6; extern struct s6 v6[];
extern void t6(struct s6); extern void u6(struct s6, struct s6, int); extern void _pascal q6(int, struct s6); extern void use6(void*);
void a6(void) { t6(g6); }
void l6(void) { struct s6 a; use6(&a); t6(a); }
void p6(struct s6 *p) { t6(*p); }
void f6_(struct s6 _far *p) { t6(*p); }
void g6_(void) { t6(f6); }
void e6(int i) { t6(v6[i]); }
void u6_(struct s6 *p, int x) { u6(g6, *p, x); x = x + 1; t6(*p); }
void q6_(struct s6 *p, int x) { q6(x, *p); }
int in6(struct s6 a, int y) { return a.a[0] + y; }
void pa6(struct s6 a) { t6(a); }
struct s7 { char a[7]; }; extern struct s7 g7; extern struct s7 _far f7; extern struct s7 v7[];
extern void t7(struct s7); extern void u7(struct s7, struct s7, int); extern void _pascal q7(int, struct s7); extern void use7(void*);
void a7(void) { t7(g7); }
void l7(void) { struct s7 a; use7(&a); t7(a); }
void p7(struct s7 *p) { t7(*p); }
void f7_(struct s7 _far *p) { t7(*p); }
void g7_(void) { t7(f7); }
void e7(int i) { t7(v7[i]); }
void u7_(struct s7 *p, int x) { u7(g7, *p, x); x = x + 1; t7(*p); }
void q7_(struct s7 *p, int x) { q7(x, *p); }
int in7(struct s7 a, int y) { return a.a[0] + y; }
void pa7(struct s7 a) { t7(a); }
struct s8 { char a[8]; }; extern struct s8 g8; extern struct s8 _far f8; extern struct s8 v8[];
extern void t8(struct s8); extern void u8(struct s8, struct s8, int); extern void _pascal q8(int, struct s8); extern void use8(void*);
void a8(void) { t8(g8); }
void l8(void) { struct s8 a; use8(&a); t8(a); }
void p8(struct s8 *p) { t8(*p); }
void f8_(struct s8 _far *p) { t8(*p); }
void g8_(void) { t8(f8); }
void e8(int i) { t8(v8[i]); }
void u8_(struct s8 *p, int x) { u8(g8, *p, x); x = x + 1; t8(*p); }
void q8_(struct s8 *p, int x) { q8(x, *p); }
int in8(struct s8 a, int y) { return a.a[0] + y; }
void pa8(struct s8 a) { t8(a); }
struct s9 { char a[9]; }; extern struct s9 g9; extern struct s9 _far f9; extern struct s9 v9[];
extern void t9(struct s9); extern void u9(struct s9, struct s9, int); extern void _pascal q9(int, struct s9); extern void use9(void*);
void a9(void) { t9(g9); }
void l9(void) { struct s9 a; use9(&a); t9(a); }
void p9(struct s9 *p) { t9(*p); }
void f9_(struct s9 _far *p) { t9(*p); }
void g9_(void) { t9(f9); }
void e9(int i) { t9(v9[i]); }
void u9_(struct s9 *p, int x) { u9(g9, *p, x); x = x + 1; t9(*p); }
void q9_(struct s9 *p, int x) { q9(x, *p); }
int in9(struct s9 a, int y) { return a.a[0] + y; }
void pa9(struct s9 a) { t9(a); }
struct s10 { char a[10]; }; extern struct s10 g10; extern struct s10 _far f10; extern struct s10 v10[];
extern void t10(struct s10); extern void u10(struct s10, struct s10, int); extern void _pascal q10(int, struct s10); extern void use10(void*);
void a10(void) { t10(g10); }
void l10(void) { struct s10 a; use10(&a); t10(a); }
void p10(struct s10 *p) { t10(*p); }
void f10_(struct s10 _far *p) { t10(*p); }
void g10_(void) { t10(f10); }
void e10(int i) { t10(v10[i]); }
void u10_(struct s10 *p, int x) { u10(g10, *p, x); x = x + 1; t10(*p); }
void q10_(struct s10 *p, int x) { q10(x, *p); }
int in10(struct s10 a, int y) { return a.a[0] + y; }
void pa10(struct s10 a) { t10(a); }
struct s11 { char a[11]; }; extern struct s11 g11; extern struct s11 _far f11; extern struct s11 v11[];
extern void t11(struct s11); extern void u11(struct s11, struct s11, int); extern void _pascal q11(int, struct s11); extern void use11(void*);
void a11(void) { t11(g11); }
void l11(void) { struct s11 a; use11(&a); t11(a); }
void p11(struct s11 *p) { t11(*p); }
void f11_(struct s11 _far *p) { t11(*p); }
void g11_(void) { t11(f11); }
void e11(int i) { t11(v11[i]); }
void u11_(struct s11 *p, int x) { u11(g11, *p, x); x = x + 1; t11(*p); }
void q11_(struct s11 *p, int x) { q11(x, *p); }
int in11(struct s11 a, int y) { return a.a[0] + y; }
void pa11(struct s11 a) { t11(a); }
struct s12 { char a[12]; }; extern struct s12 g12; extern struct s12 _far f12; extern struct s12 v12[];
extern void t12(struct s12); extern void u12(struct s12, struct s12, int); extern void _pascal q12(int, struct s12); extern void use12(void*);
void a12(void) { t12(g12); }
void l12(void) { struct s12 a; use12(&a); t12(a); }
void p12(struct s12 *p) { t12(*p); }
void f12_(struct s12 _far *p) { t12(*p); }
void g12_(void) { t12(f12); }
void e12(int i) { t12(v12[i]); }
void u12_(struct s12 *p, int x) { u12(g12, *p, x); x = x + 1; t12(*p); }
void q12_(struct s12 *p, int x) { q12(x, *p); }
int in12(struct s12 a, int y) { return a.a[0] + y; }
void pa12(struct s12 a) { t12(a); }
struct s13 { char a[13]; }; extern struct s13 g13; extern struct s13 _far f13; extern struct s13 v13[];
extern void t13(struct s13); extern void u13(struct s13, struct s13, int); extern void _pascal q13(int, struct s13); extern void use13(void*);
void a13(void) { t13(g13); }
void l13(void) { struct s13 a; use13(&a); t13(a); }
void p13(struct s13 *p) { t13(*p); }
void f13_(struct s13 _far *p) { t13(*p); }
void g13_(void) { t13(f13); }
void e13(int i) { t13(v13[i]); }
void u13_(struct s13 *p, int x) { u13(g13, *p, x); x = x + 1; t13(*p); }
void q13_(struct s13 *p, int x) { q13(x, *p); }
int in13(struct s13 a, int y) { return a.a[0] + y; }
void pa13(struct s13 a) { t13(a); }
struct s20 { char a[20]; }; extern struct s20 g20; extern struct s20 _far f20; extern struct s20 v20[];
extern void t20(struct s20); extern void u20(struct s20, struct s20, int); extern void _pascal q20(int, struct s20); extern void use20(void*);
void a20(void) { t20(g20); }
void l20(void) { struct s20 a; use20(&a); t20(a); }
void p20(struct s20 *p) { t20(*p); }
void f20_(struct s20 _far *p) { t20(*p); }
void g20_(void) { t20(f20); }
void e20(int i) { t20(v20[i]); }
void u20_(struct s20 *p, int x) { u20(g20, *p, x); x = x + 1; t20(*p); }
void q20_(struct s20 *p, int x) { q20(x, *p); }
int in20(struct s20 a, int y) { return a.a[0] + y; }
void pa20(struct s20 a) { t20(a); }
struct s21 { char a[21]; }; extern struct s21 g21; extern struct s21 _far f21; extern struct s21 v21[];
extern void t21(struct s21); extern void u21(struct s21, struct s21, int); extern void _pascal q21(int, struct s21); extern void use21(void*);
void a21(void) { t21(g21); }
void l21(void) { struct s21 a; use21(&a); t21(a); }
void p21(struct s21 *p) { t21(*p); }
void f21_(struct s21 _far *p) { t21(*p); }
void g21_(void) { t21(f21); }
void e21(int i) { t21(v21[i]); }
void u21_(struct s21 *p, int x) { u21(g21, *p, x); x = x + 1; t21(*p); }
void q21_(struct s21 *p, int x) { q21(x, *p); }
int in21(struct s21 a, int y) { return a.a[0] + y; }
void pa21(struct s21 a) { t21(a); }
