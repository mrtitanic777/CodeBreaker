/* The ways to name an operand of the coprocessor, its registers, its environment and its state. The results are those of the 80287, by its description: it has to be run where there is none. */
#include <stdio.h>
#include <string.h>
static double __near d[8] = {1.5, -2.25, 3.125, 4.0625, 5.5, 6.75, 7.875, 8.5}; static double __near *near_d = d; static float f = 0.75f; static short i2 = -7; static long i4 = 100000L;
static double far_d[3] = {11, 12, 13}; static unsigned short state[47], environment[7], again[7]; static double got[8]; static unsigned short sw, cw;
static void show(const char *what, double v) { printf("%s %.17g\n", what, v); }
static void many(double a, double b) {
    double l[4]; double r; l[0] = a; l[1] = b; l[2] = a + b; l[3] = a * b;
    __asm { mov si, 8 } __asm { fld qword ptr l[si] } __asm { fadd qword ptr l[si+8] } __asm { fstp qword ptr r } __asm { fwait } show("bp+si", r);
    __asm { mov di, 24 } __asm { fld qword ptr l[di] } __asm { fsub qword ptr l } __asm { fstp qword ptr r } __asm { fwait } show("bp+di", r);
    __asm { mov bx, near_d } __asm { fld qword ptr [bx] } __asm { fmul qword ptr [bx+8] } __asm { fdivr qword ptr [bx+100h-0E8h] } __asm { fstp qword ptr r } __asm { fwait } show("bx", r);
    __asm { mov bx, near_d } __asm { mov si, 16 } __asm { fld qword ptr [bx+si] } __asm { fsubr qword ptr [bx+si+16] } __asm { fstp qword ptr r } __asm { fwait } show("bx+si", r);
    __asm { mov bx, near_d } __asm { mov di, 40 } __asm { fld qword ptr [bx+di] } __asm { fcomp qword ptr [bx+di-8] } __asm { fstsw sw } __asm { fwait } printf("fcomp %04x\n", sw & 0x4500);
    __asm { mov si, near_d } __asm { fld qword ptr [si] } __asm { mov di, near_d } __asm { fdiv qword ptr [di+1*8] } __asm { fstp qword ptr r } __asm { fwait } show("si di", r);
    __asm { push ds } __asm { pop es } __asm { mov bx, offset far_d } __asm { fld qword ptr es:[bx] } __asm { fadd qword ptr es:[bx+8] } __asm { fstp qword ptr r } __asm { fwait } show("es", r);
    __asm { mov bx, offset d } __asm { fld qword ptr cs:[bx] } __asm { fstp st(0) } __asm { fld qword ptr ss:[bx] } __asm { fstp qword ptr r } __asm { fwait } show("ss", r);
    __asm { fld f } __asm { fadd f } __asm { fiadd i2 } __asm { fimul i4 } __asm { fidiv i2 } __asm { fisub i4 } __asm { fisubr i2 } __asm { fidivr i4 } __asm { fst qword ptr r } __asm { ficom i2 } __asm { fstsw ax } __asm { mov sw, ax } __asm { ficomp i4 } __asm { fwait } show("mixed", r); printf("ficom %04x\n", sw & 0x4500);
}
int main(void) {
    int i;
    __asm fnop
    many(3.5, -0.125);
    __asm { finit } __asm { fstcw cw } __asm { fstsw sw } __asm { fwait } printf("init %04x %04x\n", cw, sw);
    for (i = 0; i < 6; ++i) { int at = i * 8; __asm { mov bx, at } __asm { fld qword ptr d[bx] } }
    __asm { fadd st, st(3) } __asm { fadd st(2), st } __asm { faddp st(1), st } __asm { fsub st(2), st } __asm { fsubr st(1), st } __asm { fsubp st(4), st } __asm { fmul st(1), st } __asm { fdivr st(2), st } __asm { fdivp st(1), st } __asm { fxch st(2) } __asm { fst st(5) } __asm { fxch } __asm { fld st(1) } __asm { fcompp } __asm { fstsw sw } __asm { fwait }
    printf("compp %04x\n", sw & 0x7d00);
    __asm { fstenv environment } __asm { fwait } printf("env %04x %04x %04x\n", environment[0], environment[1] & 0x7d7f, environment[2]);
    __asm { fsave state } __asm { fwait } printf("save"); for (i = 0; i < 3; ++i) printf(" %04x", i == 1 ? state[1] & 0x7d7f : state[i]); for (i = 7; i < 47; ++i) printf("%s%04x", (i - 7) % 5 ? "" : "\n  ", state[i]); printf("\n");
    __asm { fstsw sw } __asm { fwait } printf("after save %04x\n", sw);
    __asm { frstor state } __asm { fstenv again } __asm { fwait } printf("again %04x %04x %04x\n", again[0], again[1] & 0x7d7f, again[2]);
    __asm { fdecstp } __asm { fincstp } __asm { fincstp } __asm { fstsw sw } __asm { fdecstp } __asm { ffree st(0) } __asm { fincstp } __asm { fstenv again } __asm { fwait } printf("moved %04x %04x\n", sw & 0x7800, again[2]);
    __asm { fldenv environment } __asm { fstenv again } __asm { fwait } printf("back %04x %04x %04x\n", again[0], again[1] & 0x7d7f, again[2]);
    __asm { finit } __asm { fld1 } __asm { fstp st(1) } __asm { fstsw sw } __asm { fwait } printf("nothing there %04x\n", sw & 0x7d7f);
    __asm { finit } for (i = 0; i < 9; ++i) { __asm { fld1 } } __asm { fstsw sw } __asm { fstp qword ptr got } __asm { fwait } printf("nine %04x %04x%04x%04x%04x\n", sw & 0x7d7f, ((unsigned short *)got)[3], ((unsigned short *)got)[2], ((unsigned short *)got)[1], ((unsigned short *)got)[0]);
    __asm { finit } __asm { fld1 } __asm { fldz } __asm { fdiv } __asm { fstsw sw } __asm { fstp qword ptr got } __asm { fwait } printf("by zero %04x\n", sw & 0x7d7f); show("  ", got[0]);
    __asm { finit }
    return 0;
}
