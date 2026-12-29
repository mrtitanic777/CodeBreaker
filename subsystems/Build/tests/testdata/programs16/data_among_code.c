/* switches: /AS /G2s /Ox; /AM /G2s /Oxs; /AL /G3s /Oxs; /AC /G2s /Ox; /AS /G2s /Od; /AL /G2s /Od; /AS /G2sy /Ox; /AC /G2sy /Oxs */
/* Variables among the code, read from their own segment and from others: they stand where the code was put when they were declared. */
unsigned results[80]; int n; void _far put(unsigned v) { results[n++] = v; }
struct pair { int a, b; };
static char __based(__segname("_CODE")) a0[] = "zero"; static char __based(__segname("_CODE")) b0[] = "none";
static const char _far * __based(__segname("_CODE")) t0[] = { a0, b0 };
long l = 1234567L, m = 37;
int _far first(int i) { return a0[i]; }
const char _far * _far first_text(int i) { return t0[i]; }
#pragma code_seg("ONE_TEXT")
static char __based(__segname("_CODE")) a1[] = "first"; static char __based(__segname("_CODE")) b1[] = "uno";
static const char _far * __based(__segname("_CODE")) t1[] = { a1, b1, a0 };
static struct pair __based(__segname("_CODE")) r1[3] = { { 1, 2 }, { 3, 4 }, { 5, 6 } };
int _far second(int i) { static char __based(__segname("_CODE")) in[] = "inner"; return a0[i] + a1[i] * 3 + in[i]; }
const char _far * _far second_text(int i) { return t1[i]; }
int _far second_pair(int i) { return r1[i].b; }
long _far second_long(int i) { l = l * m / 11 + (m << i) - l % 1000; return l; }
#pragma code_seg("TWO_TEXT")
static char __based(__segname("_CODE")) a2[] = "second";
int _far third(int i) { return a0[i] - a1[i] + a2[i] * 5 + r1[i].a; }
const char _far * _far third_text(int i) { return i ? t1[i] : t0[i]; }
#pragma code_seg()
static char __based(__segname("_CODE")) a3[] = "last";
void _far start(void)
{
    int i; const char _far *p;
    for (i = 0; i < 3; i++) { put(first(i)); put(second(i)); put(third(i)); put(second_pair(i)); put((unsigned)second_long(i)); put(a3[i]); }
    for (i = 0; i < 2; i++) {
        for (p = first_text(i); *p; p++) put(*p);
        for (p = second_text(i); *p; p++) put(*p);
        for (p = third_text(i); *p; p++) put(*p);
    }
}
