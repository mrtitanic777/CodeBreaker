/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e3(int *); extern int g, h, t[];
void i_s(int p) { g = p; }
void i_ss(int p) { g = p; g = p; }
void i_sss(int p) { g = p; g = p; g = p; }
void i_ssa(int p) { g = p; g = p; h = p + 1; }
void i_ssx(int p) { g = p; g = p; t[p] = 1; }
void i_ssc(int p) { g = p; g = p; e0(); }
void i_ssp(int p) { g = p; g = p; e1(p); }
void i_sa(int p) { g = p; h = p + 1; }
void i_sas(int p) { g = p; h = p + 1; g = p; }
void i_saa(int p) { g = p; h = p + 1; h = p + 1; }
void i_sax(int p) { g = p; h = p + 1; t[p] = 1; }
void i_sac(int p) { g = p; h = p + 1; e0(); }
void i_sap(int p) { g = p; h = p + 1; e1(p); }
void i_sx(int p) { g = p; t[p] = 1; }
void i_sxs(int p) { g = p; t[p] = 1; g = p; }
void i_sxa(int p) { g = p; t[p] = 1; h = p + 1; }
void i_sxx(int p) { g = p; t[p] = 1; t[p] = 1; }
void i_sxc(int p) { g = p; t[p] = 1; e0(); }
void i_sxp(int p) { g = p; t[p] = 1; e1(p); }
void i_sc(int p) { g = p; e0(); }
void i_scs(int p) { g = p; e0(); g = p; }
void i_sca(int p) { g = p; e0(); h = p + 1; }
void i_scx(int p) { g = p; e0(); t[p] = 1; }
void i_scc(int p) { g = p; e0(); e0(); }
void i_scp(int p) { g = p; e0(); e1(p); }
void i_sp(int p) { g = p; e1(p); }
void i_sps(int p) { g = p; e1(p); g = p; }
void i_spa(int p) { g = p; e1(p); h = p + 1; }
void i_spx(int p) { g = p; e1(p); t[p] = 1; }
void i_spc(int p) { g = p; e1(p); e0(); }
void i_spp(int p) { g = p; e1(p); e1(p); }
void i_a(int p) { h = p + 1; }
void i_as(int p) { h = p + 1; g = p; }
void i_ass(int p) { h = p + 1; g = p; g = p; }
void i_asa(int p) { h = p + 1; g = p; h = p + 1; }
void i_asx(int p) { h = p + 1; g = p; t[p] = 1; }
void i_asc(int p) { h = p + 1; g = p; e0(); }
void i_asp(int p) { h = p + 1; g = p; e1(p); }
void i_aa(int p) { h = p + 1; h = p + 1; }
void i_aas(int p) { h = p + 1; h = p + 1; g = p; }
void i_aaa(int p) { h = p + 1; h = p + 1; h = p + 1; }
void i_aax(int p) { h = p + 1; h = p + 1; t[p] = 1; }
void i_aac(int p) { h = p + 1; h = p + 1; e0(); }
void i_aap(int p) { h = p + 1; h = p + 1; e1(p); }
void i_ax(int p) { h = p + 1; t[p] = 1; }
void i_axs(int p) { h = p + 1; t[p] = 1; g = p; }
void i_axa(int p) { h = p + 1; t[p] = 1; h = p + 1; }
void i_axx(int p) { h = p + 1; t[p] = 1; t[p] = 1; }
void i_axc(int p) { h = p + 1; t[p] = 1; e0(); }
void i_axp(int p) { h = p + 1; t[p] = 1; e1(p); }
void i_ac(int p) { h = p + 1; e0(); }
void i_acs(int p) { h = p + 1; e0(); g = p; }
void i_aca(int p) { h = p + 1; e0(); h = p + 1; }
void i_acx(int p) { h = p + 1; e0(); t[p] = 1; }
void i_acc(int p) { h = p + 1; e0(); e0(); }
void i_acp(int p) { h = p + 1; e0(); e1(p); }
void i_ap(int p) { h = p + 1; e1(p); }
void i_aps(int p) { h = p + 1; e1(p); g = p; }
void i_apa(int p) { h = p + 1; e1(p); h = p + 1; }
void i_apx(int p) { h = p + 1; e1(p); t[p] = 1; }
void i_apc(int p) { h = p + 1; e1(p); e0(); }
void i_app(int p) { h = p + 1; e1(p); e1(p); }
void i_x(int p) { t[p] = 1; }
void i_xs(int p) { t[p] = 1; g = p; }
void i_xss(int p) { t[p] = 1; g = p; g = p; }
void i_xsa(int p) { t[p] = 1; g = p; h = p + 1; }
void i_xsx(int p) { t[p] = 1; g = p; t[p] = 1; }
void i_xsc(int p) { t[p] = 1; g = p; e0(); }
void i_xsp(int p) { t[p] = 1; g = p; e1(p); }
void i_xa(int p) { t[p] = 1; h = p + 1; }
void i_xas(int p) { t[p] = 1; h = p + 1; g = p; }
void i_xaa(int p) { t[p] = 1; h = p + 1; h = p + 1; }
void i_xax(int p) { t[p] = 1; h = p + 1; t[p] = 1; }
void i_xac(int p) { t[p] = 1; h = p + 1; e0(); }
void i_xap(int p) { t[p] = 1; h = p + 1; e1(p); }
void i_xx(int p) { t[p] = 1; t[p] = 1; }
void i_xxs(int p) { t[p] = 1; t[p] = 1; g = p; }
void i_xxa(int p) { t[p] = 1; t[p] = 1; h = p + 1; }
void i_xxx(int p) { t[p] = 1; t[p] = 1; t[p] = 1; }
void i_xxc(int p) { t[p] = 1; t[p] = 1; e0(); }
void i_xxp(int p) { t[p] = 1; t[p] = 1; e1(p); }
void i_xc(int p) { t[p] = 1; e0(); }
void i_xcs(int p) { t[p] = 1; e0(); g = p; }
void i_xca(int p) { t[p] = 1; e0(); h = p + 1; }
void i_xcx(int p) { t[p] = 1; e0(); t[p] = 1; }
void i_xcc(int p) { t[p] = 1; e0(); e0(); }
void i_xcp(int p) { t[p] = 1; e0(); e1(p); }
void i_xp(int p) { t[p] = 1; e1(p); }
void i_xps(int p) { t[p] = 1; e1(p); g = p; }
void i_xpa(int p) { t[p] = 1; e1(p); h = p + 1; }
void i_xpx(int p) { t[p] = 1; e1(p); t[p] = 1; }
void i_xpc(int p) { t[p] = 1; e1(p); e0(); }
void i_xpp(int p) { t[p] = 1; e1(p); e1(p); }
void i_c(int p) { e0(); }
void i_cs(int p) { e0(); g = p; }
void i_css(int p) { e0(); g = p; g = p; }
void i_csa(int p) { e0(); g = p; h = p + 1; }
void i_csx(int p) { e0(); g = p; t[p] = 1; }
void i_csc(int p) { e0(); g = p; e0(); }
void i_csp(int p) { e0(); g = p; e1(p); }
void i_ca(int p) { e0(); h = p + 1; }
void i_cas(int p) { e0(); h = p + 1; g = p; }
void i_caa(int p) { e0(); h = p + 1; h = p + 1; }
void i_cax(int p) { e0(); h = p + 1; t[p] = 1; }
void i_cac(int p) { e0(); h = p + 1; e0(); }
void i_cap(int p) { e0(); h = p + 1; e1(p); }
void i_cx(int p) { e0(); t[p] = 1; }
void i_cxs(int p) { e0(); t[p] = 1; g = p; }
void i_cxa(int p) { e0(); t[p] = 1; h = p + 1; }
void i_cxx(int p) { e0(); t[p] = 1; t[p] = 1; }
void i_cxc(int p) { e0(); t[p] = 1; e0(); }
void i_cxp(int p) { e0(); t[p] = 1; e1(p); }
void i_cc(int p) { e0(); e0(); }
void i_ccs(int p) { e0(); e0(); g = p; }
void i_cca(int p) { e0(); e0(); h = p + 1; }
void i_ccx(int p) { e0(); e0(); t[p] = 1; }
void i_ccc(int p) { e0(); e0(); e0(); }
void i_ccp(int p) { e0(); e0(); e1(p); }
void i_cp(int p) { e0(); e1(p); }
void i_cps(int p) { e0(); e1(p); g = p; }
void i_cpa(int p) { e0(); e1(p); h = p + 1; }
void i_cpx(int p) { e0(); e1(p); t[p] = 1; }
void i_cpc(int p) { e0(); e1(p); e0(); }
void i_cpp(int p) { e0(); e1(p); e1(p); }
void i_p(int p) { e1(p); }
void i_ps(int p) { e1(p); g = p; }
void i_pss(int p) { e1(p); g = p; g = p; }
void i_psa(int p) { e1(p); g = p; h = p + 1; }
void i_psx(int p) { e1(p); g = p; t[p] = 1; }
void i_psc(int p) { e1(p); g = p; e0(); }
void i_psp(int p) { e1(p); g = p; e1(p); }
void i_pa(int p) { e1(p); h = p + 1; }
void i_pas(int p) { e1(p); h = p + 1; g = p; }
void i_paa(int p) { e1(p); h = p + 1; h = p + 1; }
void i_pax(int p) { e1(p); h = p + 1; t[p] = 1; }
void i_pac(int p) { e1(p); h = p + 1; e0(); }
void i_pap(int p) { e1(p); h = p + 1; e1(p); }
void i_px(int p) { e1(p); t[p] = 1; }
void i_pxs(int p) { e1(p); t[p] = 1; g = p; }
void i_pxa(int p) { e1(p); t[p] = 1; h = p + 1; }
void i_pxx(int p) { e1(p); t[p] = 1; t[p] = 1; }
void i_pxc(int p) { e1(p); t[p] = 1; e0(); }
void i_pxp(int p) { e1(p); t[p] = 1; e1(p); }
void i_pc(int p) { e1(p); e0(); }
void i_pcs(int p) { e1(p); e0(); g = p; }
void i_pca(int p) { e1(p); e0(); h = p + 1; }
void i_pcx(int p) { e1(p); e0(); t[p] = 1; }
void i_pcc(int p) { e1(p); e0(); e0(); }
void i_pcp(int p) { e1(p); e0(); e1(p); }
void i_pp(int p) { e1(p); e1(p); }
void i_pps(int p) { e1(p); e1(p); g = p; }
void i_ppa(int p) { e1(p); e1(p); h = p + 1; }
void i_ppx(int p) { e1(p); e1(p); t[p] = 1; }
void i_ppc(int p) { e1(p); e1(p); e0(); }
void i_ppp(int p) { e1(p); e1(p); e1(p); }
void q_d(int *q) { *q = 1; }
void q_dd(int *q) { *q = 1; *q = 1; }
void q_ddd(int *q) { *q = 1; *q = 1; *q = 1; }
void q_ddf(int *q) { *q = 1; *q = 1; q[1] = 2; }
void q_ddl(int *q) { *q = 1; *q = 1; g = *q; }
void q_ddc(int *q) { *q = 1; *q = 1; e0(); }
void q_ddp(int *q) { *q = 1; *q = 1; e3(q); }
void q_df(int *q) { *q = 1; q[1] = 2; }
void q_dfd(int *q) { *q = 1; q[1] = 2; *q = 1; }
void q_dff(int *q) { *q = 1; q[1] = 2; q[1] = 2; }
void q_dfl(int *q) { *q = 1; q[1] = 2; g = *q; }
void q_dfc(int *q) { *q = 1; q[1] = 2; e0(); }
void q_dfp(int *q) { *q = 1; q[1] = 2; e3(q); }
void q_dl(int *q) { *q = 1; g = *q; }
void q_dld(int *q) { *q = 1; g = *q; *q = 1; }
void q_dlf(int *q) { *q = 1; g = *q; q[1] = 2; }
void q_dll(int *q) { *q = 1; g = *q; g = *q; }
void q_dlc(int *q) { *q = 1; g = *q; e0(); }
void q_dlp(int *q) { *q = 1; g = *q; e3(q); }
void q_dc(int *q) { *q = 1; e0(); }
void q_dcd(int *q) { *q = 1; e0(); *q = 1; }
void q_dcf(int *q) { *q = 1; e0(); q[1] = 2; }
void q_dcl(int *q) { *q = 1; e0(); g = *q; }
void q_dcc(int *q) { *q = 1; e0(); e0(); }
void q_dcp(int *q) { *q = 1; e0(); e3(q); }
void q_dp(int *q) { *q = 1; e3(q); }
void q_dpd(int *q) { *q = 1; e3(q); *q = 1; }
void q_dpf(int *q) { *q = 1; e3(q); q[1] = 2; }
void q_dpl(int *q) { *q = 1; e3(q); g = *q; }
void q_dpc(int *q) { *q = 1; e3(q); e0(); }
void q_dpp(int *q) { *q = 1; e3(q); e3(q); }
void q_f(int *q) { q[1] = 2; }
void q_fd(int *q) { q[1] = 2; *q = 1; }
void q_fdd(int *q) { q[1] = 2; *q = 1; *q = 1; }
void q_fdf(int *q) { q[1] = 2; *q = 1; q[1] = 2; }
void q_fdl(int *q) { q[1] = 2; *q = 1; g = *q; }
void q_fdc(int *q) { q[1] = 2; *q = 1; e0(); }
void q_fdp(int *q) { q[1] = 2; *q = 1; e3(q); }
void q_ff(int *q) { q[1] = 2; q[1] = 2; }
void q_ffd(int *q) { q[1] = 2; q[1] = 2; *q = 1; }
void q_fff(int *q) { q[1] = 2; q[1] = 2; q[1] = 2; }
void q_ffl(int *q) { q[1] = 2; q[1] = 2; g = *q; }
void q_ffc(int *q) { q[1] = 2; q[1] = 2; e0(); }
void q_ffp(int *q) { q[1] = 2; q[1] = 2; e3(q); }
void q_fl(int *q) { q[1] = 2; g = *q; }
void q_fld(int *q) { q[1] = 2; g = *q; *q = 1; }
void q_flf(int *q) { q[1] = 2; g = *q; q[1] = 2; }
void q_fll(int *q) { q[1] = 2; g = *q; g = *q; }
void q_flc(int *q) { q[1] = 2; g = *q; e0(); }
void q_flp(int *q) { q[1] = 2; g = *q; e3(q); }
void q_fc(int *q) { q[1] = 2; e0(); }
void q_fcd(int *q) { q[1] = 2; e0(); *q = 1; }
void q_fcf(int *q) { q[1] = 2; e0(); q[1] = 2; }
void q_fcl(int *q) { q[1] = 2; e0(); g = *q; }
void q_fcc(int *q) { q[1] = 2; e0(); e0(); }
void q_fcp(int *q) { q[1] = 2; e0(); e3(q); }
void q_fp(int *q) { q[1] = 2; e3(q); }
void q_fpd(int *q) { q[1] = 2; e3(q); *q = 1; }
void q_fpf(int *q) { q[1] = 2; e3(q); q[1] = 2; }
void q_fpl(int *q) { q[1] = 2; e3(q); g = *q; }
void q_fpc(int *q) { q[1] = 2; e3(q); e0(); }
void q_fpp(int *q) { q[1] = 2; e3(q); e3(q); }
void q_l(int *q) { g = *q; }
void q_ld(int *q) { g = *q; *q = 1; }
void q_ldd(int *q) { g = *q; *q = 1; *q = 1; }
void q_ldf(int *q) { g = *q; *q = 1; q[1] = 2; }
void q_ldl(int *q) { g = *q; *q = 1; g = *q; }
void q_ldc(int *q) { g = *q; *q = 1; e0(); }
void q_ldp(int *q) { g = *q; *q = 1; e3(q); }
void q_lf(int *q) { g = *q; q[1] = 2; }
void q_lfd(int *q) { g = *q; q[1] = 2; *q = 1; }
void q_lff(int *q) { g = *q; q[1] = 2; q[1] = 2; }
void q_lfl(int *q) { g = *q; q[1] = 2; g = *q; }
void q_lfc(int *q) { g = *q; q[1] = 2; e0(); }
void q_lfp(int *q) { g = *q; q[1] = 2; e3(q); }
void q_ll(int *q) { g = *q; g = *q; }
void q_lld(int *q) { g = *q; g = *q; *q = 1; }
void q_llf(int *q) { g = *q; g = *q; q[1] = 2; }
void q_lll(int *q) { g = *q; g = *q; g = *q; }
void q_llc(int *q) { g = *q; g = *q; e0(); }
void q_llp(int *q) { g = *q; g = *q; e3(q); }
void q_lc(int *q) { g = *q; e0(); }
void q_lcd(int *q) { g = *q; e0(); *q = 1; }
void q_lcf(int *q) { g = *q; e0(); q[1] = 2; }
void q_lcl(int *q) { g = *q; e0(); g = *q; }
void q_lcc(int *q) { g = *q; e0(); e0(); }
void q_lcp(int *q) { g = *q; e0(); e3(q); }
void q_lp(int *q) { g = *q; e3(q); }
void q_lpd(int *q) { g = *q; e3(q); *q = 1; }
void q_lpf(int *q) { g = *q; e3(q); q[1] = 2; }
void q_lpl(int *q) { g = *q; e3(q); g = *q; }
void q_lpc(int *q) { g = *q; e3(q); e0(); }
void q_lpp(int *q) { g = *q; e3(q); e3(q); }
void q_c(int *q) { e0(); }
void q_cd(int *q) { e0(); *q = 1; }
void q_cdd(int *q) { e0(); *q = 1; *q = 1; }
void q_cdf(int *q) { e0(); *q = 1; q[1] = 2; }
void q_cdl(int *q) { e0(); *q = 1; g = *q; }
void q_cdc(int *q) { e0(); *q = 1; e0(); }
void q_cdp(int *q) { e0(); *q = 1; e3(q); }
void q_cf(int *q) { e0(); q[1] = 2; }
void q_cfd(int *q) { e0(); q[1] = 2; *q = 1; }
void q_cff(int *q) { e0(); q[1] = 2; q[1] = 2; }
void q_cfl(int *q) { e0(); q[1] = 2; g = *q; }
void q_cfc(int *q) { e0(); q[1] = 2; e0(); }
void q_cfp(int *q) { e0(); q[1] = 2; e3(q); }
void q_cl(int *q) { e0(); g = *q; }
void q_cld(int *q) { e0(); g = *q; *q = 1; }
void q_clf(int *q) { e0(); g = *q; q[1] = 2; }
void q_cll(int *q) { e0(); g = *q; g = *q; }
void q_clc(int *q) { e0(); g = *q; e0(); }
void q_clp(int *q) { e0(); g = *q; e3(q); }
void q_cc(int *q) { e0(); e0(); }
void q_ccd(int *q) { e0(); e0(); *q = 1; }
void q_ccf(int *q) { e0(); e0(); q[1] = 2; }
void q_ccl(int *q) { e0(); e0(); g = *q; }
void q_ccc(int *q) { e0(); e0(); e0(); }
void q_ccp(int *q) { e0(); e0(); e3(q); }
void q_cp(int *q) { e0(); e3(q); }
void q_cpd(int *q) { e0(); e3(q); *q = 1; }
void q_cpf(int *q) { e0(); e3(q); q[1] = 2; }
void q_cpl(int *q) { e0(); e3(q); g = *q; }
void q_cpc(int *q) { e0(); e3(q); e0(); }
void q_cpp(int *q) { e0(); e3(q); e3(q); }
void q_p(int *q) { e3(q); }
void q_pd(int *q) { e3(q); *q = 1; }
void q_pdd(int *q) { e3(q); *q = 1; *q = 1; }
void q_pdf(int *q) { e3(q); *q = 1; q[1] = 2; }
void q_pdl(int *q) { e3(q); *q = 1; g = *q; }
void q_pdc(int *q) { e3(q); *q = 1; e0(); }
void q_pdp(int *q) { e3(q); *q = 1; e3(q); }
void q_pf(int *q) { e3(q); q[1] = 2; }
void q_pfd(int *q) { e3(q); q[1] = 2; *q = 1; }
void q_pff(int *q) { e3(q); q[1] = 2; q[1] = 2; }
void q_pfl(int *q) { e3(q); q[1] = 2; g = *q; }
void q_pfc(int *q) { e3(q); q[1] = 2; e0(); }
void q_pfp(int *q) { e3(q); q[1] = 2; e3(q); }
void q_pl(int *q) { e3(q); g = *q; }
void q_pld(int *q) { e3(q); g = *q; *q = 1; }
void q_plf(int *q) { e3(q); g = *q; q[1] = 2; }
void q_pll(int *q) { e3(q); g = *q; g = *q; }
void q_plc(int *q) { e3(q); g = *q; e0(); }
void q_plp(int *q) { e3(q); g = *q; e3(q); }
void q_pc(int *q) { e3(q); e0(); }
void q_pcd(int *q) { e3(q); e0(); *q = 1; }
void q_pcf(int *q) { e3(q); e0(); q[1] = 2; }
void q_pcl(int *q) { e3(q); e0(); g = *q; }
void q_pcc(int *q) { e3(q); e0(); e0(); }
void q_pcp(int *q) { e3(q); e0(); e3(q); }
void q_pp(int *q) { e3(q); e3(q); }
void q_ppd(int *q) { e3(q); e3(q); *q = 1; }
void q_ppf(int *q) { e3(q); e3(q); q[1] = 2; }
void q_ppl(int *q) { e3(q); e3(q); g = *q; }
void q_ppc(int *q) { e3(q); e3(q); e0(); }
void q_ppp(int *q) { e3(q); e3(q); e3(q); }
