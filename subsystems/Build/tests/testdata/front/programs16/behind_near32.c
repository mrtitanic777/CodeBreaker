/* switches: /AM /G3s /Oxs; /AS /G3s /Ox; /AL /G3s /Oxs; /AM /G3s /Os */
/* __near32 (not Microsoft's): a pointer of 4 bytes, an offset in the data segment of 32 bits. */
unsigned results[60]; int n; void put(unsigned v) { results[n++] = v; }
struct wnd { struct wnd __near32 *next; unsigned hwnd; unsigned long style; unsigned char kind; signed char sign; int list[3]; };
typedef struct wnd __near32 *PWND;
struct wnd _near w[3]; PWND head;
unsigned handle(PWND p) { return p->hwnd; }
void style(PWND p, unsigned long s) { p->style = s; }
int count(PWND p) { int c = 0; while (p) { c++; p = p->next; } return c; }
long apart(PWND a, PWND b) { return a - b; }
PWND after(PWND a, long by) { return a + by; }
void _far start(void) {
    PWND p = (PWND)(struct wnd _near *)w; int i, k = 1; unsigned long v;
    head = p;
    for (i = 0; i < 3; i++) { p[i].next = i < 2 ? p + i + 1 : 0; p[i].hwnd = 100 + i; p[i].style = 0x10002000UL * (i + 1); p[i].kind = (unsigned char)(200 + i); p[i].sign = (signed char)(-1 - i); }
    put(sizeof p); put(sizeof *p); put(w[1].hwnd); put(handle(p + 2)); put(count(head)); put((unsigned)apart(p + 2, p));
    style(&p[1], 0x12345678UL); put((unsigned)w[1].style); put((unsigned)(w[1].style >> 16)); put((unsigned)(p[2].style >> 16));
    p->style |= 0x80000001UL; put((unsigned)w[0].style); put((unsigned)(w[0].style >> 16)); put(p->hwnd++); put(++p->hwnd); put(w[0].hwnd);
    put(p[1].kind); put(p[1].sign); p->next->sign += 5; put(w[1].sign); p->kind /= 3; put(w[0].kind);
    p[1].list[k] = 77; p[1].list[k + 1] = p[1].list[k] * 2; put(w[1].list[1]); put(w[1].list[2]);
    put(after(p, 2) == &p[2]); put(after(p, 0x10000L) > p); put((unsigned)((unsigned long)after(p, 0x1000L) >> 16)); p++; put(p->hwnd); p += 1; put(p->hwnd); p -= 2; put(p == head);
    v = (unsigned long)p; put((unsigned)v == (unsigned)(struct wnd _near *)w); put((unsigned)(v >> 16)); put(((struct wnd _near *)p)->hwnd); put(((struct wnd _far *)(p + 1))->hwnd);
    put((p->hwnd = 9) + 1); put((unsigned)(p->style = 0x10002L)); put(w[0].hwnd); i = p->next->hwnd > 100 && p->next->next->kind == 202; put(i);
}
