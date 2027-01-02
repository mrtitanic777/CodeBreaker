/* lzexpand.dll -- types, declarations and globals used by the functions in lzexpand.c.
 * Globals are bound to their addresses in the original until the module's data is
 * reconstructed. */

typedef long long int8; typedef unsigned long long uint8; typedef unsigned long long xunknown8;
typedef double float8; typedef long double float10;
typedef unsigned long unkbyte3; typedef long unkint3; typedef unsigned long unkuint3; typedef long int3;
typedef unsigned long uint3; typedef unsigned long long unkbyte6; typedef long double unkbyte10;
typedef signed char int1; typedef short int2; typedef long int4;
typedef unsigned char uint1; typedef unsigned short uint2; typedef unsigned long uint4;
typedef unsigned char xunknown1; typedef unsigned short xunknown2; typedef unsigned long xunknown4;
typedef unsigned char undefined; typedef unsigned char undefined1; typedef unsigned short undefined2;
typedef unsigned long undefined4; typedef unsigned char bool; typedef float float4;
typedef int2 __cdecl code();                    /* (a convention named: Watcom's own would pass the arguments in registers) */
typedef int4 __cdecl code4();                   /* a call through a pointer whose DX:AX the caller keeps (a far pointer, a long) */
typedef int2 __stdcall code_callee_pops();      /* a call through a pointer whose callee removes its arguments */
typedef int4 __stdcall code4_callee_pops();     /* ... and whose DX:AX the caller keeps */
/* (it may remove another number of bytes than it was given -- RUNDLL calls whatever function it is told to: the function that calls it
   sets SP back from BP before it returns, as Microsoft C's LEAVE does) */
#pragma aux code_callee_pops __modify [__ax __bx __cx __dx __es __sp];
#pragma aux code4_callee_pops __modify [__ax __bx __cx __dx __es __sp];
#define true 1
uint2 codebreaker_ss(void);
#pragma aux codebreaker_ss = "mov ax,ss" value [ax] modify exact [ax];
uint2 codebreaker_ds(void);
#pragma aux codebreaker_ds = "mov ax,ds" value [ax] modify exact [ax];
uint2 codebreaker_cs(void);
#pragma aux codebreaker_cs = "mov ax,cs" value [ax] modify exact [ax];
/* a register as the function was entered with it (no code: what the register holds where the call is, the first thing the
   function does) -- a value the decompiler read from the caller, `in_DX`, `unaff_SI` */
uint2 codebreaker_ax(void);
#pragma aux codebreaker_ax = value [ax] modify exact [];
uint2 codebreaker_bx(void);
#pragma aux codebreaker_bx = value [bx] modify exact [];
uint2 codebreaker_cx(void);
#pragma aux codebreaker_cx = value [cx] modify exact [];
uint2 codebreaker_dx(void);
#pragma aux codebreaker_dx = value [dx] modify exact [];
uint2 codebreaker_si(void);
#pragma aux codebreaker_si = value [si] modify exact [];
uint2 codebreaker_di(void);
#pragma aux codebreaker_di = value [di] modify exact [];
uint2 codebreaker_es(void);
#pragma aux codebreaker_es = "mov ax,es" value [ax] modify exact [ax];
/* the stack pointer as the function was entered (where its return address is): with the
   function's frame (BP pushed, then BP = SP) that is BP+2 */
uint2 codebreaker_entry_sp(void);
#pragma aux codebreaker_entry_sp = "lea ax,[bp+2]" value [ax] modify exact [ax];
/* a word of the caller's stack: the stack segment, at the entry SP plus `off` */
#define codebreaker_stack(T, off) (*(T __based(__segname("_STACK")) *)(codebreaker_entry_sp() + (off)))
/* a virtual device driver's entry, called with a service's number in AX: it reads the arguments from its caller's frame */
typedef int2 __far codebreaker_service(uint2);
#pragma aux codebreaker_service parm [ax] value [ax] modify exact [ax bx cx dx es];
#define false 0
#define __stdcall16far __far __stdcall
#define __stdcall16near __near __stdcall
#define __cdecl16far __far __cdecl
#define __cdecl16near __near __cdecl
#ifdef __WATCOMC__
/* Microsoft's _fastcall (describe: a near function reading AX, DX or BX before it writes them):
   its arguments in AX, DX, BX, its result where Watcom puts one too (AL, AX, DX:AX: a `value
   [ax]` here made every long-returning one "invalid return register"), and the registers
   Microsoft C lets a function overwrite. Watcom has no keyword for it: each such function is
   named in a pragma after its declaration. */
#pragma aux codebreaker_fastcall "_*" parm routine [ax] [dx] [bx] modify [ax bx cx dx es];
/* ... and one that reads only some of them (a near pointer is passed in BX, whatever AX and DX hold): no argument for the rest. */
#pragma aux codebreaker_fastcall_ax "_*" parm routine [ax] modify [ax bx cx dx es];
#pragma aux codebreaker_fastcall_dx "_*" parm routine [dx] modify [ax bx cx dx es];
#pragma aux codebreaker_fastcall_bx "_*" parm routine [bx] modify [ax bx cx dx es];
#pragma aux codebreaker_fastcall_ax_dx "_*" parm routine [ax] [dx] modify [ax bx cx dx es];
#pragma aux codebreaker_fastcall_ax_bx "_*" parm routine [ax] [bx] modify [ax bx cx dx es];
#pragma aux codebreaker_fastcall_dx_bx "_*" parm routine [dx] [bx] modify [ax bx cx dx es];
#define __fastcall16near __near
#define __fastcall16far __far
/* The C runtime's long shifts (_LSHL, _LSHR, _aNulshr: describe's long_shift): the long in DX:AX
   shifted CL places, the result in DX:AX; CX is spent counting. (The count is given CX: an int does not fit CL, and went on the stack.) */
#pragma aux codebreaker_lshift "_*" parm caller [dx ax] [cx] value [dx ax] modify [cx];
#define __lshift16near __near
#define __lshift16far __far
#endif
#define CONCAT11(a,b) ((uint2)(((uint2)(uint1)(a) << 8) | (uint1)(b)))
#define CONCAT22(a,b) ((uint4)(((uint4)(uint2)(a) << 16) | (uint2)(b)))
#define CONCAT13(a,b) ((uint4)(((uint4)(uint1)(a) << 24) | ((uint4)(b) & 0xFFFFFFUL)))
#define CONCAT31(a,b) ((uint4)(((uint4)(a) << 8) | (uint1)(b)))
#define CONCAT12(a,b) ((uint4)(((uint4)(uint1)(a) << 16) | (uint2)(b)))
#define CONCAT21(a,b) ((uint4)(((uint4)(uint2)(a) << 8) | (uint1)(b)))
#define SUB21(x,n) ((uint1)((uint2)(x) >> ((n) * 8)))
#define SUB41(x,n) ((uint1)((uint4)(x) >> ((n) * 8)))
#define SUB42(x,n) ((uint2)((uint4)(x) >> ((n) * 8)))
#define SUB43(x,n) (((uint4)(x) >> ((n) * 8)) & 0xFFFFFFUL)
#define ZEXT12(x) ((uint2)(uint1)(x))
#define ZEXT14(x) ((uint4)(uint1)(x))
#define ZEXT24(x) ((uint4)(uint2)(x))
#define SEXT12(x) ((int2)(int1)(x))
#define SEXT14(x) ((int4)(int1)(x))
#define SEXT24(x) ((int4)(int2)(x))
#define CARRY1(a,b) ((uint1)((uint1)(a) + (uint1)(b)) < (uint1)(a))
#define CARRY2(a,b) ((uint2)((uint2)(a) + (uint2)(b)) < (uint2)(a))
#define CARRY4(a,b) ((uint4)((uint4)(a) + (uint4)(b)) < (uint4)(a))
#define SBORROW1(a,b) ((int1)(((int1)(a) ^ (int1)(b)) & ((int1)(a) ^ (int1)((a) - (b)))) < 0)
#define SBORROW2(a,b) ((int2)(((int2)(a) ^ (int2)(b)) & ((int2)(a) ^ (int2)((a) - (b)))) < 0)
#define SBORROW4(a,b) ((int4)(((int4)(a) ^ (int4)(b)) & ((int4)(a) ^ (int4)((a) - (b)))) < 0)
#define SCARRY1(a,b) ((int1)(((int1)(a) ^ (int1)((a) + (b))) & ((int1)(b) ^ (int1)((a) + (b)))) < 0)
#define SCARRY2(a,b) ((int2)(((int2)(a) ^ (int2)((a) + (b))) & ((int2)(b) ^ (int2)((a) + (b)))) < 0)
#define SCARRY4(a,b) ((int4)(((int4)(a) ^ (int4)((a) + (b))) & ((int4)(b) ^ (int4)((a) + (b)))) < 0)
#define CODEBREAKER_FAR(seg, off) ((void __far *)(((uint4)(uint2)(seg) << 16) | (uint2)(off)))

struct codebreaker_registers { uint2 ax, bx, cx, dx, si, di, ds, es; uint1 cf, zf; uint2 set; };
#define codebreaker_int_here ((volatile struct codebreaker_registers __far *)(((uint4)codebreaker_ss() << 16) | (uint2)&codebreaker_int))
#define int_AX codebreaker_int.ax
#define int_BX codebreaker_int.bx
#define int_CX codebreaker_int.cx
#define int_DX codebreaker_int.dx
#define int_SI codebreaker_int.si
#define int_DI codebreaker_int.di
#define int_DS codebreaker_int.ds
#define int_ES codebreaker_int.es
#define int_CF codebreaker_int.cf
#define int_ZF codebreaker_int.zf
#define int_AL (*(volatile uint1 *)&codebreaker_int.ax)
#define int_AH (*((volatile uint1 *)&codebreaker_int.ax + 1))
#define int_BL (*(volatile uint1 *)&codebreaker_int.bx)
#define int_BH (*((volatile uint1 *)&codebreaker_int.bx + 1))
#define int_CL (*(volatile uint1 *)&codebreaker_int.cx)
#define int_CH (*((volatile uint1 *)&codebreaker_int.cx + 1))
#define int_DL (*(volatile uint1 *)&codebreaker_int.dx)
#define int_DH (*((volatile uint1 *)&codebreaker_int.dx + 1))
void __far __cdecl codebreaker_int21(volatile struct codebreaker_registers __far *r);   /* INT 21h */
static uint4 codebreaker_int21_ax(volatile struct codebreaker_registers __far *r, uint2 ax) { r->ax = ax; r->set = 0x01; codebreaker_int21(r); return (uint4)r->dx << 16 | r->ax; }
#define int21_ax(ax) codebreaker_int21_ax(codebreaker_int_here, ax)
static uint4 codebreaker_int21_ax_bx(volatile struct codebreaker_registers __far *r, uint2 ax, uint2 bx) { r->ax = ax; r->bx = bx; r->set = 0x03; codebreaker_int21(r); return (uint4)r->dx << 16 | r->ax; }
#define int21_ax_bx(ax, bx) codebreaker_int21_ax_bx(codebreaker_int_here, ax, bx)
static uint4 codebreaker_int21_ax_bx_cx_dx(volatile struct codebreaker_registers __far *r, uint2 ax, uint2 bx, uint2 cx, uint2 dx) { r->ax = ax; r->bx = bx; r->cx = cx; r->dx = dx; r->set = 0x0f; codebreaker_int21(r); return (uint4)r->dx << 16 | r->ax; }
#define int21_ax_bx_cx_dx(ax, bx, cx, dx) codebreaker_int21_ax_bx_cx_dx(codebreaker_int_here, ax, bx, cx, dx)
static uint4 codebreaker_int21_ax_bx_cx_dx_si_di_ds(volatile struct codebreaker_registers __far *r, uint2 ax, uint2 bx, uint2 cx, uint2 dx, uint2 si, uint2 di, uint2 ds) { r->ax = ax; r->bx = bx; r->cx = cx; r->dx = dx; r->si = si; r->di = di; r->ds = ds; r->set = 0x7f; codebreaker_int21(r); return (uint4)r->dx << 16 | r->ax; }
#define int21_ax_bx_cx_dx_si_di_ds(ax, bx, cx, dx, si, di, ds) codebreaker_int21_ax_bx_cx_dx_si_di_ds(codebreaker_int_here, ax, bx, cx, dx, si, di, ds)
static uint4 codebreaker_int21_ax_cx_dx(volatile struct codebreaker_registers __far *r, uint2 ax, uint2 cx, uint2 dx) { r->ax = ax; r->cx = cx; r->dx = dx; r->set = 0x0d; codebreaker_int21(r); return (uint4)r->dx << 16 | r->ax; }
#define int21_ax_cx_dx(ax, cx, dx) codebreaker_int21_ax_cx_dx(codebreaker_int_here, ax, cx, dx)
static uint4 codebreaker_int21_ax_cx_dx_ds(volatile struct codebreaker_registers __far *r, uint2 ax, uint2 cx, uint2 dx, uint2 ds) { r->ax = ax; r->cx = cx; r->dx = dx; r->ds = ds; r->set = 0x4d; codebreaker_int21(r); return (uint4)r->dx << 16 | r->ax; }
#define int21_ax_cx_dx_ds(ax, cx, dx, ds) codebreaker_int21_ax_cx_dx_ds(codebreaker_int_here, ax, cx, dx, ds)
static uint4 codebreaker_int21_ax_cx_si_di(volatile struct codebreaker_registers __far *r, uint2 ax, uint2 cx, uint2 si, uint2 di) { r->ax = ax; r->cx = cx; r->si = si; r->di = di; r->set = 0x35; codebreaker_int21(r); return (uint4)r->dx << 16 | r->ax; }
#define int21_ax_cx_si_di(ax, cx, si, di) codebreaker_int21_ax_cx_si_di(codebreaker_int_here, ax, cx, si, di)
#define MK_FP(s, o) ((void __far *)(((uint4)(uint2)(s) << 16) | (uint2)(o)))
#define FP_SEG(p) ((uint2)((uint4)(void __far *)(p) >> 16))
#define FP_OFF(p) ((uint2)(uint4)(void __far *)(p))
#define SEG_PTR(T, s) ((T __far *)((uint4)(uint2)(s) << 16))   /* a structure at the start of a segment */
#define g_0030 (*(int2 *)0x30)
#define g_0032 (*(int2 *)0x32)
#define g_0034 (*(xunknown2 *)0x34)
#define g_0036 (*(xunknown2 *)0x36)
#define g_0038 (*(xunknown2 *)0x38)
#define g_003a (*(xunknown2 *)0x3a)
#define g_003c (*(xunknown2 *)0x3c)
#define g_003e (*(xunknown2 *)0x3e)
#define g_0040 (*(xunknown2 *)0x40)
#define g_0042 (*(xunknown2 *)0x42)
#define g_0044 (*(xunknown4 *)0x44)
#define g_0046 (*(int2 *)0x46)
#define g_0048 (*(xunknown4 *)0x48)
#define g_004a (*(int2 *)0x4a)
#define g_004c (*(xunknown4 *)0x4c)
#define g_004e (*(xunknown2 *)0x4e)
#define g_0050 (*(xunknown4 *)0x50)
#define g_0052 (*(int2 *)0x52)
#define g_0054 (*(int2 *)0x54)
#define g_0056 (*(int2 *)0x56)
#define g_0058 (*(int2 *)0x58)
#define g_005a (*(xunknown2 *)0x5a)
#define g_005c (*(xunknown4 *)0x5c)
#define g_005e (*(int2 *)0x5e)
#define g_0087 (*(char *)0x87)
#define g_0095 (*(char *)0x95)
#define g_00a4 (*(xunknown4 *)0xa4)
#define g_00b2 (*(int2 *)0xb2)
#define g_00ba (*(uint1 *)0xba)
#define g_00bd (*(uint1 *)0xbd)
#define g_00dd (*(xunknown2 *)0xdd)
#define g_00e2 (*(char *)0xe2)
#define g_00e3 (*(xunknown1 *)0xe3)
#define g_00e4 (*(xunknown4 *)0xe4)
#define g_00ee (*(xunknown4 *)0xee)
#define g_00f0 (*(int2 *)0xf0)
#define g_00fa (*(int2 *)0xfa)
#define g_0100 (*(xunknown2 *)0x100)
#define g_0260 (*(int2 *)0x260)
#define g_0262 (*(int2 *)0x262)
#define g_0270 (*(int2 *)0x270)
#define g_0272 (*(uint2 *)0x272)
#define g_0274 (*(int2 *)0x274)
#define g_0276 (*(int2 *)0x276)
#define g_0278 (*(int2 *)0x278)
#define g_0279 (*(uint1 *)0x279)
#define g_027b (*(uint1 *)0x27b)
#define g_027c (*(int2 *)0x27c)
#define g_027e (*(int2 *)0x27e)
#define g_0280 (*(uint2 *)0x280)
#define g_0282 (*(int2 *)0x282)
typedef _Packed struct s_0010 { int2 hf; uint1 _pad_2[1]; uint1 f_3; uint1 _pad_4[1]; int2 f_5; int2 f_7; xunknown2 f_9; xunknown2 f_b; uint2 f_d; int2 f_f; uint1 _pad_11[5250]; xunknown1 f_1493[0x40c]; uint2 f_189f; uint2 f_18a1; int2 f_18a3; } s_0010;
#define g_0010 ((int2 *)0x10)
#define g_0060 ((uint1 __far *)MK_FP(codebreaker_ds(), 0x60))
#define g_0072 ((uint1 __far *)MK_FP(codebreaker_ds(), 0x72))
#define g_0110 ((uint1 __far *)MK_FP(codebreaker_ds(), 0x110))
#define g_01e0 ((uint1 __far *)MK_FP(codebreaker_ds(), 0x1e0))
#define iRam6853035f (*(int2 __far *)((uint1 __far *)___EXPORTEDSTUB + 1))
#define uRam68530071 (*(uint2 __far *)(((uint4)(uint2)((uint4)(void __far *)&___EXPORTEDSTUB >> 16) << 16) | 0x71))
typedef struct s_LZSEEK_iVar4 s_LZSEEK_iVar4;
_Packed struct s_LZSEEK_iVar4 { uint1 _pad_0[5]; uint2 f_5; int2 f_7; uint1 _pad_9[4]; uint2 f_d; int2 f_f; };
typedef _Packed struct seg_sub_11_00D8_xVar11 { uint1 _pad_0[164]; xunknown2 f_a4; xunknown2 f_a6; } seg_sub_11_00D8_xVar11;
/* the original's bytes of code segment 11 (006d-0076) that its C reads through CS */
_Packed struct codebreaker_code_11 {
  uint1 at_006d[4];
  uint1 at_0071[5];
};
extern _Packed struct codebreaker_code_11 __based(__segname("_CODE")) codebreaker_code_11;
#ifndef GMEM_MOVEABLE
#define GMEM_MOVEABLE 0x2
#endif
#ifndef GMEM_ZEROINIT
#define GMEM_ZEROINIT 0x40
#endif
#ifndef LZERROR_BADINHANDLE
#define LZERROR_BADINHANDLE (-1)
#endif
#ifndef LZERROR_BADVALUE
#define LZERROR_BADVALUE (-7)
#endif
#ifndef LZERROR_GLOBALLOC
#define LZERROR_GLOBALLOC (-5)
#endif
#ifndef LZERROR_GLOBLOCK
#define LZERROR_GLOBLOCK (-6)
#endif
#ifndef LZERROR_READ
#define LZERROR_READ (-3)
#endif
#ifndef LZERROR_UNKNOWNALG
#define LZERROR_UNKNOWNALG (-8)
#endif
extern uint4 __far __pascal FatalExit(int2);
extern uint4 __far __pascal OutputDebugString(void __far *);
extern uint4 __far __pascal FatalAppExit(uint2, void __far *);
extern uint4 __far __pascal GlobalAlloc(uint2, uint4);
extern uint4 __far __pascal GlobalFree(uint2);
extern uint4 __far __pascal GlobalLock(uint2);
extern uint4 __far __pascal GlobalUnlock(uint2);
extern uint4 __far __pascal OpenFile(void __far *, void __far *, uint2);
extern uint4 __far __pascal _lclose(int2);
extern uint4 __far __pascal _lread(int2, void __far *, uint2);
extern uint4 __far __stdcall _lcreat();
extern uint4 __far __pascal _llseek(int2, int4, int2);
extern uint4 __far __stdcall _lopen();
extern uint4 __far __pascal _lwrite(int2, void __far *, uint2);
extern uint4 __far __pascal lstrcpy(void __far *, void __far *);
extern uint4 __far __pascal lstrcat(void __far *, void __far *);
extern uint4 __far __pascal lstrlen(void __far *);
extern uint4 __far __pascal lstrcmp(void __far *, void __far *);
extern uint4 __far __pascal IsCharUpper(int2);
extern uint4 __far __pascal IsCharLower(int2);
int2 __cdecl16far __export sub_1_0000(void);
int2 __cdecl16far __export sub_1_00B2(void);
int2 __cdecl16far __export sub_1_0116();
int2 __stdcall16far __export LZINIT(int2 a1);
int2 __stdcall16far __export GETEXPANDEDNAME(uint1 __far * a1, uint1 __far * a3);
int2 __stdcall16far __export LZOPENFILE(int2 a1, void __far * a2, uint1 __far * a4);
int4 __stdcall16far __export LZSEEK(int2 a1, int2 a2, int2 a3, int2 a4);
int2 __stdcall16far __export LZREAD(int2 a1, uint1 __far * a2, int2 a4);
xunknown2 __stdcall16far __export LZCLOSE(int2 a1);
xunknown2 __stdcall16far __export WEP(int2 a1);
int2 __cdecl16far __export LZSTART(void);
xunknown2 __cdecl16far __export LZDONE(void);
int4 __stdcall16far __export COPYLZFILE(int2 a1, int2 a2);
int4 __stdcall16far __export LZCOPY(int2 a1, int2 a2);
int2 __cdecl16far __export sub_5_0000();
int2 __cdecl16far __export sub_5_0052();
int2 __cdecl16far __export sub_5_00D0();
int2 __cdecl16far __export sub_6_0000();
int2 __cdecl16far __export sub_6_00A4();
int2 __cdecl16far __export sub_7_0000(int2 param_1, int2 param_2);
int2 __cdecl16far __export sub_7_00F4();
int2 __cdecl16far __export sub_7_01E0(code __far * param_1, int2 param_2, int2 param_3, uint1 __far * param_4, int2 param_6);
int2 __cdecl16far __export sub_8_00AA();
int2 __cdecl16far __export sub_8_01A2(int2 param_1, xunknown2 param_2);
int2 __cdecl16far __export sub_8_01EC(void __far * param_1, xunknown1 param_3, xunknown1 param_4);
int2 __cdecl16far __export sub_9_0000();
int4 __cdecl16far __export sub_10_0000();
int4 __cdecl16far __export sub_10_004E();
int4 __cdecl16far __export sub_10_00A2(uint1 __far * param_1, int2 param_3, int2 param_4);
int2 __cdecl16far __export sub_10_0124(int2 param_1, int2 param_2);
int2 __cdecl16far __export sub_10_01B6();
int2 __cdecl16far __export sub_10_02A8(int2 param_1, int2 param_2);
int2 __cdecl16far __export _dos_getftime(xunknown2 param_1, xunknown2 * param_2, xunknown2 * param_3);
int2 __cdecl16far __export _dos_setftime();
int2 __fastcall16near sub_11_00AB(int2 a1);
int2 __cdecl16far __export sub_11_00D8(void);
int2 __cdecl16far __export sub_11_01B7(xunknown1 param_1);
int2 __cdecl16far __export sub_11_01C5(xunknown1 param_1);
int2 __cdecl16far __export sub_11_01D4(void);
int2 __cdecl16far __export sub_11_01E5(void);
int2 __cdecl16near sub_11_0253(void);
int2 __cdecl16near sub_11_02A0(void);
int2 __stdcall16far __export _NMSG_TEXT(int2 a1);
int2 __stdcall16far __export sub_11_0319(int2 a1);
int2 __cdecl16far _GetDGROUP(void);
int2 __cdecl16far __export ___EXPORTEDSTUB(void);
#ifdef __WATCOMC__
#pragma aux (codebreaker_fastcall_ax) sub_11_00AB;
#endif

/* imports by number:
 *   DOS3CALL                     KERNEL.102
 *   FatalAppExit                 KERNEL.137
 *   FatalExit                    KERNEL.1
 *   GlobalAlloc                  KERNEL.15
 *   GlobalFree                   KERNEL.17
 *   GlobalLock                   KERNEL.18
 *   GlobalUnlock                 KERNEL.19
 *   IsCharLower                  USER.436
 *   IsCharUpper                  USER.435
 *   OpenFile                     KERNEL.74
 *   OutputDebugString            KERNEL.115
 *   __WINFLAGS                   KERNEL.178
 *   _lclose                      KERNEL.81
 *   _lcreat                      KERNEL.83
 *   _llseek                      KERNEL.84
 *   _lopen                       KERNEL.85
 *   _lread                       KERNEL.82
 *   _lwrite                      KERNEL.86
 *   lstrcat                      KERNEL.89
 *   lstrcmp                      USER.430
 *   lstrcpy                      KERNEL.88
 *   lstrlen                      KERNEL.90
 */
