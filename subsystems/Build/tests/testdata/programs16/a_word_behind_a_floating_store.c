/* switches: /AS /G2s /Os /Oh /FPi87; /AS /G2s /Os /Oh; /AM /G2sw /Os /Oh /FPi87; /AM /G2s /Ox; /AS /G2s /Od */
/* What is read before a float is stored over it, and used after that. */
unsigned results[10] = { 1 };
union Two { float f; int w[2]; } two;
union Four { double d; int w[4]; } four;
union Two small; int beside = 9;
float z = 2.0f; double big = 2.0;
int got[8], n = 0;
void _pascal take(int a) { got[n++] = a; }
void _far upper_of_two(void) { int old = two.w[1]; two.f = z * z; take(old); }
void _far lower_of_two(void) { int old = small.w[0]; small.f = z * z; take(old); }
void _far last_of_four(void) { int old = four.w[3]; four.d = big * big; take(old); }
void _far second_of_four(void) { int old = four.w[1]; four.d = big + big; take(old); }
void _far another(void) { int old = beside; two.f = z + z; take(old); }
void _far through(union Four *p) { int old = p->w[2]; p->d = big * 3; take(old); }
void _far start(void) {
    int i;
    two.w[1] = 77; upper_of_two(); small.w[0] = 55; lower_of_two(); four.w[3] = 44; last_of_four(); four.w[1] = 33; second_of_four(); another(); four.w[2] = 22; through(&four);
    for (i = 0; i < n; i++) results[i] = got[i];
    results[6] = two.w[1]; results[7] = four.w[3]; results[8] = beside;
}
