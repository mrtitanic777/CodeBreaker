/* switches: /AM /G2s /Oxs; /AM /G2s /Ox; /AS /G0s /Ox; /AL /G3s /Oxs; /AM /G2s /Od */
/* A goto into a switch, past its test: with no way back to the test its other cases are never come to, though the switch still lists them. */
unsigned results[32] = { 1 }; int n = 0; void _far put(unsigned v) { results[n++] = v; }
int g = 5, h = 2;
int _far left_at_once(int v) { goto in; do { switch (v & 7) { case 7: if (g) { if (v > h) { default: g++; } if (v > 3) { in: return v + g; } } } } while (1); }
int _far without_default(int v) { goto in; do { switch (v & 7) { if (g) { case 7: if (h) { case 2: h++; if (v != h) { in: return v - h; } } } } } while (1); }
int _far behind_it(int v) { int r = 1; goto in; switch (v) { case 1: r += 10; case 2: r += 20; break; case 3: in: r += v; break; case 4: r = 9; default: r += 100; } return r; }
int _far falls_on(int v) { int r = 1; goto in; switch (v) { case 1: r += 10; break; case 2: in: r += 20; case 3: r += v; case 4: r += 3; } return r; }
int _far one_in_another(int v) { int r = 0; goto in; switch (v) { case 1: switch (r) { case 0: r = 5; break; default: in: r += v; } r += 2; break; case 2: r += 50; } return r; }
int _far of_a_long(long v) { int r = 0; goto in; switch (v) { case 70000: r = 5; break; case 1: r = 6; in: r += 7; break; default: r = 8; } return r; }
int _far many(int v) { int r = 0; goto in; switch (v) { case 0: r = 1; case 1: r += 2; case 2: r += 3; in: case 3: r += 4; case 4: r += 5; break; case 5: r += 6; case 6: r += 7; case 7: r += 8; } return r; }
int _far comes_back(int v) { int r = 0; goto in; while (1) { switch (v & 3) { case 0: r += 100; break; case 1: r += 10; default: r++; in: v--; } if (v <= 0 || r > 300) return r; } }
void _far start(void) {
    int i;
    for (i = 6; i < 9; i++) { put(left_at_once(i)); put(without_default(i)); }
    for (i = 1; i < 4; i++) { put(behind_it(i)); put(falls_on(i)); put(one_in_another(i)); put(many(i)); }
    put(of_a_long(70000L)); put(comes_back(3)); put(comes_back(7)); put(g); put(h);
}
