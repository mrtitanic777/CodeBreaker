#include "ppc_recomp_shared.h"

PPC_EXTERN_FUNC(sub_82061438);
PPC_EXTERN_FUNC(sub_8208BD48);
PPC_EXTERN_FUNC(sub_822864A8);

__attribute__((alias("__imp__sub_82060088"))) PPC_WEAK_FUNC(sub_82060088);
PPC_FUNC_IMPL(__imp__sub_82060088) {
	PPC_FUNC_PROLOGUE();
	// mfspr r12,LR
	ctx.r12.u64 = ctx.lr;
	// stw r12,-0x8(r1)
	PPC_STORE_U32(ctx.r1.u64 - 8, ctx.r12.u32);
	// stwu r1,-0x60(r1)
	PPC_STORE_U32(ctx.r1.u64 - 96, ctx.r1.u32);
	ctx.r1.u64 = ctx.r1.u64 - 96;
	// addi r3,r1,0x50
	ctx.r3.u64 = ctx.r1.u64 + 80;
	// bl 0x82061438
	ctx.lr = 0x8206009C;
	sub_82061438(ctx, base);
	// lis r9,-0x7dd5
	ctx.r9.u64 = -2111111168;
	// ld r10,0x50(r1)
	ctx.r10.u64 = PPC_LOAD_U64(ctx.r1.u64 + 80);
	// addi r8,r9,0x7940
	ctx.r8.u64 = ctx.r9.u64 + 31040;
	// ld r11,0x7940(r9)
	ctx.r11.u64 = PPC_LOAD_U64(ctx.r9.u64 + 31040);
	// std r10,0x7940(r9)
	PPC_STORE_U64(ctx.r9.u64 + 31040, ctx.r10.u64);
	// subf r11,r11,r10
	ctx.r11.u64 = ctx.r10.u64 - ctx.r11.u64;
	// lfs f0,0x18(r8)
	ctx.fpscr.disableFlushMode();
	ctx.f0.f64 = double(__builtin_bit_cast(float, uint32_t(PPC_LOAD_U32(ctx.r8.u64 + 24))));
	// std r11,0x50(r1)
	PPC_STORE_U64(ctx.r1.u64 + 80, ctx.r11.u64);
	// lfd f13,0x50(r1)
	ctx.f13.u64 = PPC_LOAD_U64(ctx.r1.u64 + 80);
	// fcfid f12,f13
	ctx.f12.f64 = double(int64_t(ctx.f13.u64));
	// ld r9,0x8(r8)
	ctx.r9.u64 = PPC_LOAD_U64(ctx.r8.u64 + 8);
	// frsp f12,f12
	ctx.f12.f64 = double(float(ctx.f12.f64));
	// add r11,r9,r11
	ctx.r11.u64 = ctx.r9.u64 + ctx.r11.u64;
	// std r11,0x8(r8)
	PPC_STORE_U64(ctx.r8.u64 + 8, ctx.r11.u64);
	// lfd f13,0x8(r8)
	ctx.f13.u64 = PPC_LOAD_U64(ctx.r8.u64 + 8);
	// fcfid f13,f13
	ctx.f13.f64 = double(int64_t(ctx.f13.u64));
	// frsp f11,f13
	ctx.f11.f64 = double(float(ctx.f13.f64));
	// fmuls f13,f12,f0
	ctx.f13.f64 = double(float(ctx.f12.f64 * ctx.f0.f64));
	// stfs f13,0x14(r8)
	PPC_STORE_U32(ctx.r8.u64 + 20, __builtin_bit_cast(uint32_t, float(float(ctx.f13.f64))));
	// fmuls f0,f11,f0
	ctx.f0.f64 = double(float(ctx.f11.f64 * ctx.f0.f64));
	// stfs f0,0x10(r8)
	PPC_STORE_U32(ctx.r8.u64 + 16, __builtin_bit_cast(uint32_t, float(float(ctx.f0.f64))));
	// addi r1,r1,0x60
	ctx.r1.u64 = ctx.r1.u64 + 96;
	// lwz r12,-0x8(r1)
	ctx.r12.u64 = PPC_LOAD_U32(ctx.r1.u64 - 8);
	// mtspr LR,r12
	ctx.lr = ctx.r12.u64;
	// blr 
	return;
	// mfspr r12,LR
	ctx.r12.u64 = ctx.lr;
	// stw r12,-0x8(r1)
	PPC_STORE_U32(ctx.r1.u64 - 8, ctx.r12.u32);
	// std r31,-0x10(r1)
	PPC_STORE_U64(ctx.r1.u64 - 16, ctx.r31.u64);
	// stwu r1,-0x60(r1)
	PPC_STORE_U32(ctx.r1.u64 - 96, ctx.r1.u32);
	ctx.r1.u64 = ctx.r1.u64 - 96;
	// or r31,r3,r3
	ctx.r31.u64 = ctx.r3.u64;
	// lwz r3,0x0(r3)
	ctx.r3.u64 = PPC_LOAD_U32(ctx.r3.u64);
	// cmplwi cr6,r3,0x0
	ctx.cr6.compare<uint32_t>(ctx.r3.u32, 0u, ctx.xer);
	// beq cr6,0x82060138
	if (ctx.cr6.eq) goto loc_82060138;
	// lwz r11,0x0(r3)
	ctx.r11.u64 = PPC_LOAD_U32(ctx.r3.u64);
	// lwz r11,0x8(r11)
	ctx.r11.u64 = PPC_LOAD_U32(ctx.r11.u64 + 8);
	// mtspr CTR,r11
	ctx.ctr.u64 = ctx.r11.u64;
	// bctrl 
	ctx.lr = 0x82060130;
	PPC_CALL_INDIRECT_FUNC(uint32_t(ctx.ctr.u64));
	// li r11,0x0
	ctx.r11.u64 = 0;
	// stw r11,0x0(r31)
	PPC_STORE_U32(ctx.r31.u64, ctx.r11.u32);
loc_82060138:
	// addi r1,r1,0x60
	ctx.r1.u64 = ctx.r1.u64 + 96;
	// lwz r12,-0x8(r1)
	ctx.r12.u64 = PPC_LOAD_U32(ctx.r1.u64 - 8);
	// mtspr LR,r12
	ctx.lr = ctx.r12.u64;
	// ld r31,-0x10(r1)
	ctx.r31.u64 = PPC_LOAD_U64(ctx.r1.u64 - 16);
	// blr 
	return;
	// .long 0x00000000
	// mfspr r12,LR
	ctx.r12.u64 = ctx.lr;
	// stw r12,-0x8(r1)
	PPC_STORE_U32(ctx.r1.u64 - 8, ctx.r12.u32);
	// std r31,-0x10(r1)
	PPC_STORE_U64(ctx.r1.u64 - 16, ctx.r31.u64);
	// subi r12,r1,0x10
	ctx.r12.u64 = ctx.r1.u64 - 16;
	// bl 0x822864a8
	ctx.lr = 0x82060164;
	sub_822864A8(ctx, base);
	// stwu r1,-0x140(r1)
	PPC_STORE_U32(ctx.r1.u64 - 320, ctx.r1.u32);
	ctx.r1.u64 = ctx.r1.u64 - 320;
	// lis r11,-0x7dd5
	ctx.r11.u64 = -2111111168;
	// lis r10,-0x7e00
	ctx.r10.u64 = -2113929216;
	// addi r31,r11,0x7940
	ctx.r31.u64 = ctx.r11.u64 + 31040;
	// addi r3,r1,0xd0
	ctx.r3.u64 = ctx.r1.u64 + 208;
	// lfs f0,0x17e8(r10)
	ctx.fpscr.disableFlushMode();
	ctx.f0.f64 = double(__builtin_bit_cast(float, uint32_t(PPC_LOAD_U32(ctx.r10.u64 + 6120))));
	// lfs f31,0x10(r31)
	ctx.f31.f64 = double(__builtin_bit_cast(float, uint32_t(PPC_LOAD_U32(ctx.r31.u64 + 16))));
	// fmuls f1,f31,f0
	ctx.f1.f64 = double(float(ctx.f31.f64 * ctx.f0.f64));
	// bl 0x8208bd48
	ctx.lr = 0x82060188;
	sub_8208BD48(ctx, base);
}

