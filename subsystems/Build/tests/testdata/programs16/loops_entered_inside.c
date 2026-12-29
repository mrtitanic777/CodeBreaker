/* switches: /AM /G2s /Oxs; /AM /G2s /Ox; /AS /G0s /Ox; /AL /G3s /Oxs; /AM /G2s /Od */
/* A loop come to only inside, by goto, case or label: what stands before that place is come to when it goes round again. */
unsigned results[48] = { 1 }; int n = 0; void _far put(unsigned v) { results[n++] = v; }
int steps = 0; int _far step(int k) { steps++; return k * 3 + 1; }
/* (as the decompiler writes the original's loops: SETUPX's reader of files) */
int _far read_all(int left, int block) {
    int part, sum = 0;
    if (left != 99) goto test;
    goto out;
    while (1) {
        part = block;
        if (left < part) part = left;
        if (step(part) != part * 3 + 1) { sum = -1; break; }
        sum += part * 10 + 1;
        left -= part;
test:
        if (left == 0) { sum += 1000; break; }
    }
out:
    return sum;
}
int _far while_known(int k) { int r = 0; goto in; while (1) { r += step(k); if (k == 0) return r; in: k--; if (k < 0) return r + 500; } }
int _far while_tested(int k) { int r = 0; goto in; while (k > 0) { r += step(k); in: k--; } return r; }
int _far for_ever(int k) { int r = 0; goto in; for (;;) { r += step(k); if (r > 60) break; in: k++; } return r; }
int _far for_tested(int k) { int r = 7; goto in; for (k = 100; k < 9; k += 2) { r += step(k); in: r++; } return r; }
int _far do_known(int k) { int r = 0; goto in; do { r += step(k); if (r > 50) break; in: k += 2; } while (1); return r; }
int _far do_tested(int k) { int r = 0; goto in; do { r += step(k); in: k--; } while (k > 0); return r; }
int _far do_once(int k) { int r = 0; goto in; do { r += step(k); in: k--; } while (0); return r * 10 + k; }
int _far never_again(int k) { int r = 3; goto in; while (0) { r += step(k); in: k--; } return r * 10 + k; }
int _far continued(int k) { int r = 0; goto in; while (1) { r += step(k); if (r > 40) break; in: k++; if (k & 1) continue; r += 2; continue; } return r; }
int _far by_case(int k) { int r = 0; switch (k & 3) { while (1) { case 0: r += step(k); case 1: k -= 2; if (k < 0) return r; r += 100; case 2: r++; } default: r = -5; } return r; }
int _far nested(int k) { int i = 0, r = 0; goto in; while (1) { for (i = 0; i < 3; i++) { r += step(i); if (r > 90) return r; in: k--; } if (k < -20) break; } return r; }
int _far nested_known(int k) { int r = 0; goto in; for (;;) { r += 5; do { r += step(k); if (r > 80) goto out; in: k--; } while (k > 0); k = 4; } out: return r + k; }
int _far two_ways_in(int k) { int r = 0; if (k > 5) goto first; goto second; while (1) { r += 1; first: r += 10; if (r > 60) break; second: r += step(k); if (r > 200) break; } return r; }
int _far into_a_switch(int k) { int r = 0; goto in; while (1) { switch (r & 1) { case 0: r += step(k); break; case 1: r += 9; break; } if (r > 70) break; in: r += k; } return r; }
int _far back_by_goto(int k) { int r = 0; goto in; again: r += step(k); if (r > 30) goto out; in: k++; goto again; out: return r; }
void _far start(void) {
    int i;
    for (i = 0; i < 3; i++) put(read_all(i * 7, 3));
    put(read_all(99, 3)); put(while_known(4)); put(while_tested(5)); put(for_ever(2)); put(for_tested(1)); put(do_known(1)); put(do_tested(5));
    put(do_once(5)); put(never_again(5)); put(continued(2)); for (i = 4; i < 8; i++) put(by_case(i)); put(nested(3)); put(nested_known(3));
    put(two_ways_in(6)); put(two_ways_in(2)); put(into_a_switch(3)); put(back_by_goto(1)); put(steps);
}
