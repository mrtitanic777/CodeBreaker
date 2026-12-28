/* switches: /ASw /G2sw /Ox; /ASw /G2s /Oxs */
struct s3 { char a[3]; };
extern struct s3 g3;
extern void use3(void *);
void ll3(void) { struct s3 a, b; use3(&a); b = a; use3(&b); }
void gl3(void) { struct s3 a; use3(&a); g3 = a; }
void lg3(void) { struct s3 a; a = g3; use3(&a); }
void pl3(struct s3 *p) { struct s3 a; use3(&a); *p = a; }
void lp3(struct s3 *p) { struct s3 a; a = *p; use3(&a); }
struct s6 { char a[6]; };
extern struct s6 g6;
extern void use6(void *);
void ll6(void) { struct s6 a, b; use6(&a); b = a; use6(&b); }
void gl6(void) { struct s6 a; use6(&a); g6 = a; }
void lg6(void) { struct s6 a; a = g6; use6(&a); }
void pl6(struct s6 *p) { struct s6 a; use6(&a); *p = a; }
void lp6(struct s6 *p) { struct s6 a; a = *p; use6(&a); }
struct s12 { char a[12]; };
extern struct s12 g12;
extern void use12(void *);
void ll12(void) { struct s12 a, b; use12(&a); b = a; use12(&b); }
void gl12(void) { struct s12 a; use12(&a); g12 = a; }
void lg12(void) { struct s12 a; a = g12; use12(&a); }
void pl12(struct s12 *p) { struct s12 a; use12(&a); *p = a; }
void lp12(struct s12 *p) { struct s12 a; a = *p; use12(&a); }
