/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int, int); extern int g, h;
void f_aau(int p) { p = g; p = g; e1(p); }
void f_aas(int p) { p = g; p = g; h = p; }
void f_aaj(int p) { p = g; p = g; if (g) e1(p); }
void f_acu(int p) { p = g; if (g) p = 5; e1(p); }
void f_acs(int p) { p = g; if (g) p = 5; h = p; }
void f_acj(int p) { p = g; if (g) p = 5; if (g) e1(p); }
void f_adu(int p) { p = g; if (p == 0) p = 5; e1(p); }
void f_ads(int p) { p = g; if (p == 0) p = 5; h = p; }
void f_adj(int p) { p = g; if (p == 0) p = 5; if (g) e1(p); }
void f_au(int p) { p = g; e1(p); }
void f_auu(int p) { p = g; e1(p); e1(p); }
void f_aus(int p) { p = g; e1(p); h = p; }
void f_auj(int p) { p = g; e1(p); if (g) e1(p); }
void f_anu(int p) { p = g; e0(); e1(p); }
void f_ans(int p) { p = g; e0(); h = p; }
void f_anj(int p) { p = g; e0(); if (g) e1(p); }
void f_as(int p) { p = g; h = p; }
void f_asu(int p) { p = g; h = p; e1(p); }
void f_ass(int p) { p = g; h = p; h = p; }
void f_asj(int p) { p = g; h = p; if (g) e1(p); }
void f_aiu(int p) { p = g; p = p + 1; e1(p); }
void f_ais(int p) { p = g; p = p + 1; h = p; }
void f_aij(int p) { p = g; p = p + 1; if (g) e1(p); }
void f_aru(int p) { p = g; p = e0(); e1(p); }
void f_ars(int p) { p = g; p = e0(); h = p; }
void f_arj(int p) { p = g; p = e0(); if (g) e1(p); }
void f_aj(int p) { p = g; if (g) e1(p); }
void f_aju(int p) { p = g; if (g) e1(p); e1(p); }
void f_ajs(int p) { p = g; if (g) e1(p); h = p; }
void f_ajj(int p) { p = g; if (g) e1(p); if (g) e1(p); }
void f_cau(int p) { if (g) p = 5; p = g; e1(p); }
void f_cas(int p) { if (g) p = 5; p = g; h = p; }
void f_caj(int p) { if (g) p = 5; p = g; if (g) e1(p); }
void f_ccu(int p) { if (g) p = 5; if (g) p = 5; e1(p); }
void f_ccs(int p) { if (g) p = 5; if (g) p = 5; h = p; }
void f_ccj(int p) { if (g) p = 5; if (g) p = 5; if (g) e1(p); }
void f_cdu(int p) { if (g) p = 5; if (p == 0) p = 5; e1(p); }
void f_cds(int p) { if (g) p = 5; if (p == 0) p = 5; h = p; }
void f_cdj(int p) { if (g) p = 5; if (p == 0) p = 5; if (g) e1(p); }
void f_cu(int p) { if (g) p = 5; e1(p); }
void f_cuu(int p) { if (g) p = 5; e1(p); e1(p); }
void f_cus(int p) { if (g) p = 5; e1(p); h = p; }
void f_cuj(int p) { if (g) p = 5; e1(p); if (g) e1(p); }
void f_cnu(int p) { if (g) p = 5; e0(); e1(p); }
void f_cns(int p) { if (g) p = 5; e0(); h = p; }
void f_cnj(int p) { if (g) p = 5; e0(); if (g) e1(p); }
void f_cs(int p) { if (g) p = 5; h = p; }
void f_csu(int p) { if (g) p = 5; h = p; e1(p); }
void f_css(int p) { if (g) p = 5; h = p; h = p; }
void f_csj(int p) { if (g) p = 5; h = p; if (g) e1(p); }
void f_ciu(int p) { if (g) p = 5; p = p + 1; e1(p); }
void f_cis(int p) { if (g) p = 5; p = p + 1; h = p; }
void f_cij(int p) { if (g) p = 5; p = p + 1; if (g) e1(p); }
void f_cru(int p) { if (g) p = 5; p = e0(); e1(p); }
void f_crs(int p) { if (g) p = 5; p = e0(); h = p; }
void f_crj(int p) { if (g) p = 5; p = e0(); if (g) e1(p); }
void f_cj(int p) { if (g) p = 5; if (g) e1(p); }
void f_cju(int p) { if (g) p = 5; if (g) e1(p); e1(p); }
void f_cjs(int p) { if (g) p = 5; if (g) e1(p); h = p; }
void f_cjj(int p) { if (g) p = 5; if (g) e1(p); if (g) e1(p); }
void f_dau(int p) { if (p == 0) p = 5; p = g; e1(p); }
void f_das(int p) { if (p == 0) p = 5; p = g; h = p; }
void f_daj(int p) { if (p == 0) p = 5; p = g; if (g) e1(p); }
void f_dcu(int p) { if (p == 0) p = 5; if (g) p = 5; e1(p); }
void f_dcs(int p) { if (p == 0) p = 5; if (g) p = 5; h = p; }
void f_dcj(int p) { if (p == 0) p = 5; if (g) p = 5; if (g) e1(p); }
void f_ddu(int p) { if (p == 0) p = 5; if (p == 0) p = 5; e1(p); }
void f_dds(int p) { if (p == 0) p = 5; if (p == 0) p = 5; h = p; }
void f_ddj(int p) { if (p == 0) p = 5; if (p == 0) p = 5; if (g) e1(p); }
void f_du(int p) { if (p == 0) p = 5; e1(p); }
void f_duu(int p) { if (p == 0) p = 5; e1(p); e1(p); }
void f_dus(int p) { if (p == 0) p = 5; e1(p); h = p; }
void f_duj(int p) { if (p == 0) p = 5; e1(p); if (g) e1(p); }
void f_dnu(int p) { if (p == 0) p = 5; e0(); e1(p); }
void f_dns(int p) { if (p == 0) p = 5; e0(); h = p; }
void f_dnj(int p) { if (p == 0) p = 5; e0(); if (g) e1(p); }
void f_ds(int p) { if (p == 0) p = 5; h = p; }
void f_dsu(int p) { if (p == 0) p = 5; h = p; e1(p); }
void f_dss(int p) { if (p == 0) p = 5; h = p; h = p; }
void f_dsj(int p) { if (p == 0) p = 5; h = p; if (g) e1(p); }
void f_diu(int p) { if (p == 0) p = 5; p = p + 1; e1(p); }
void f_dis(int p) { if (p == 0) p = 5; p = p + 1; h = p; }
void f_dij(int p) { if (p == 0) p = 5; p = p + 1; if (g) e1(p); }
void f_dru(int p) { if (p == 0) p = 5; p = e0(); e1(p); }
void f_drs(int p) { if (p == 0) p = 5; p = e0(); h = p; }
void f_drj(int p) { if (p == 0) p = 5; p = e0(); if (g) e1(p); }
void f_dj(int p) { if (p == 0) p = 5; if (g) e1(p); }
void f_dju(int p) { if (p == 0) p = 5; if (g) e1(p); e1(p); }
void f_djs(int p) { if (p == 0) p = 5; if (g) e1(p); h = p; }
void f_djj(int p) { if (p == 0) p = 5; if (g) e1(p); if (g) e1(p); }
void f_uau(int p) { e1(p); p = g; e1(p); }
void f_uas(int p) { e1(p); p = g; h = p; }
void f_uaj(int p) { e1(p); p = g; if (g) e1(p); }
void f_ucu(int p) { e1(p); if (g) p = 5; e1(p); }
void f_ucs(int p) { e1(p); if (g) p = 5; h = p; }
void f_ucj(int p) { e1(p); if (g) p = 5; if (g) e1(p); }
void f_udu(int p) { e1(p); if (p == 0) p = 5; e1(p); }
void f_uds(int p) { e1(p); if (p == 0) p = 5; h = p; }
void f_udj(int p) { e1(p); if (p == 0) p = 5; if (g) e1(p); }
void f_uiu(int p) { e1(p); p = p + 1; e1(p); }
void f_uis(int p) { e1(p); p = p + 1; h = p; }
void f_uij(int p) { e1(p); p = p + 1; if (g) e1(p); }
void f_uru(int p) { e1(p); p = e0(); e1(p); }
void f_urs(int p) { e1(p); p = e0(); h = p; }
void f_urj(int p) { e1(p); p = e0(); if (g) e1(p); }
void f_nau(int p) { e0(); p = g; e1(p); }
void f_nas(int p) { e0(); p = g; h = p; }
void f_naj(int p) { e0(); p = g; if (g) e1(p); }
void f_ncu(int p) { e0(); if (g) p = 5; e1(p); }
void f_ncs(int p) { e0(); if (g) p = 5; h = p; }
void f_ncj(int p) { e0(); if (g) p = 5; if (g) e1(p); }
void f_ndu(int p) { e0(); if (p == 0) p = 5; e1(p); }
void f_nds(int p) { e0(); if (p == 0) p = 5; h = p; }
void f_ndj(int p) { e0(); if (p == 0) p = 5; if (g) e1(p); }
void f_niu(int p) { e0(); p = p + 1; e1(p); }
void f_nis(int p) { e0(); p = p + 1; h = p; }
void f_nij(int p) { e0(); p = p + 1; if (g) e1(p); }
void f_nru(int p) { e0(); p = e0(); e1(p); }
void f_nrs(int p) { e0(); p = e0(); h = p; }
void f_nrj(int p) { e0(); p = e0(); if (g) e1(p); }
void f_sau(int p) { h = p; p = g; e1(p); }
void f_sas(int p) { h = p; p = g; h = p; }
void f_saj(int p) { h = p; p = g; if (g) e1(p); }
void f_scu(int p) { h = p; if (g) p = 5; e1(p); }
void f_scs(int p) { h = p; if (g) p = 5; h = p; }
void f_scj(int p) { h = p; if (g) p = 5; if (g) e1(p); }
void f_sdu(int p) { h = p; if (p == 0) p = 5; e1(p); }
void f_sds(int p) { h = p; if (p == 0) p = 5; h = p; }
void f_sdj(int p) { h = p; if (p == 0) p = 5; if (g) e1(p); }
void f_siu(int p) { h = p; p = p + 1; e1(p); }
void f_sis(int p) { h = p; p = p + 1; h = p; }
void f_sij(int p) { h = p; p = p + 1; if (g) e1(p); }
void f_sru(int p) { h = p; p = e0(); e1(p); }
void f_srs(int p) { h = p; p = e0(); h = p; }
void f_srj(int p) { h = p; p = e0(); if (g) e1(p); }
void f_iau(int p) { p = p + 1; p = g; e1(p); }
void f_ias(int p) { p = p + 1; p = g; h = p; }
void f_iaj(int p) { p = p + 1; p = g; if (g) e1(p); }
void f_icu(int p) { p = p + 1; if (g) p = 5; e1(p); }
void f_ics(int p) { p = p + 1; if (g) p = 5; h = p; }
void f_icj(int p) { p = p + 1; if (g) p = 5; if (g) e1(p); }
void f_idu(int p) { p = p + 1; if (p == 0) p = 5; e1(p); }
void f_ids(int p) { p = p + 1; if (p == 0) p = 5; h = p; }
void f_idj(int p) { p = p + 1; if (p == 0) p = 5; if (g) e1(p); }
void f_iu(int p) { p = p + 1; e1(p); }
void f_iuu(int p) { p = p + 1; e1(p); e1(p); }
void f_ius(int p) { p = p + 1; e1(p); h = p; }
void f_iuj(int p) { p = p + 1; e1(p); if (g) e1(p); }
void f_inu(int p) { p = p + 1; e0(); e1(p); }
void f_ins(int p) { p = p + 1; e0(); h = p; }
void f_inj(int p) { p = p + 1; e0(); if (g) e1(p); }
void f_is(int p) { p = p + 1; h = p; }
void f_isu(int p) { p = p + 1; h = p; e1(p); }
void f_iss(int p) { p = p + 1; h = p; h = p; }
void f_isj(int p) { p = p + 1; h = p; if (g) e1(p); }
void f_iiu(int p) { p = p + 1; p = p + 1; e1(p); }
void f_iis(int p) { p = p + 1; p = p + 1; h = p; }
void f_iij(int p) { p = p + 1; p = p + 1; if (g) e1(p); }
void f_iru(int p) { p = p + 1; p = e0(); e1(p); }
void f_irs(int p) { p = p + 1; p = e0(); h = p; }
void f_irj(int p) { p = p + 1; p = e0(); if (g) e1(p); }
void f_ij(int p) { p = p + 1; if (g) e1(p); }
void f_iju(int p) { p = p + 1; if (g) e1(p); e1(p); }
void f_ijs(int p) { p = p + 1; if (g) e1(p); h = p; }
void f_ijj(int p) { p = p + 1; if (g) e1(p); if (g) e1(p); }
void f_rau(int p) { p = e0(); p = g; e1(p); }
void f_ras(int p) { p = e0(); p = g; h = p; }
void f_raj(int p) { p = e0(); p = g; if (g) e1(p); }
void f_rcu(int p) { p = e0(); if (g) p = 5; e1(p); }
void f_rcs(int p) { p = e0(); if (g) p = 5; h = p; }
void f_rcj(int p) { p = e0(); if (g) p = 5; if (g) e1(p); }
void f_rdu(int p) { p = e0(); if (p == 0) p = 5; e1(p); }
void f_rds(int p) { p = e0(); if (p == 0) p = 5; h = p; }
void f_rdj(int p) { p = e0(); if (p == 0) p = 5; if (g) e1(p); }
void f_ru(int p) { p = e0(); e1(p); }
void f_ruu(int p) { p = e0(); e1(p); e1(p); }
void f_rus(int p) { p = e0(); e1(p); h = p; }
void f_ruj(int p) { p = e0(); e1(p); if (g) e1(p); }
void f_rnu(int p) { p = e0(); e0(); e1(p); }
void f_rns(int p) { p = e0(); e0(); h = p; }
void f_rnj(int p) { p = e0(); e0(); if (g) e1(p); }
void f_rs(int p) { p = e0(); h = p; }
void f_rsu(int p) { p = e0(); h = p; e1(p); }
void f_rss(int p) { p = e0(); h = p; h = p; }
void f_rsj(int p) { p = e0(); h = p; if (g) e1(p); }
void f_riu(int p) { p = e0(); p = p + 1; e1(p); }
void f_ris(int p) { p = e0(); p = p + 1; h = p; }
void f_rij(int p) { p = e0(); p = p + 1; if (g) e1(p); }
void f_rru(int p) { p = e0(); p = e0(); e1(p); }
void f_rrs(int p) { p = e0(); p = e0(); h = p; }
void f_rrj(int p) { p = e0(); p = e0(); if (g) e1(p); }
void f_rj(int p) { p = e0(); if (g) e1(p); }
void f_rju(int p) { p = e0(); if (g) e1(p); e1(p); }
void f_rjs(int p) { p = e0(); if (g) e1(p); h = p; }
void f_rjj(int p) { p = e0(); if (g) e1(p); if (g) e1(p); }
void f_jau(int p) { if (g) e1(p); p = g; e1(p); }
void f_jas(int p) { if (g) e1(p); p = g; h = p; }
void f_jaj(int p) { if (g) e1(p); p = g; if (g) e1(p); }
void f_jcu(int p) { if (g) e1(p); if (g) p = 5; e1(p); }
void f_jcs(int p) { if (g) e1(p); if (g) p = 5; h = p; }
void f_jcj(int p) { if (g) e1(p); if (g) p = 5; if (g) e1(p); }
void f_jdu(int p) { if (g) e1(p); if (p == 0) p = 5; e1(p); }
void f_jds(int p) { if (g) e1(p); if (p == 0) p = 5; h = p; }
void f_jdj(int p) { if (g) e1(p); if (p == 0) p = 5; if (g) e1(p); }
void f_jiu(int p) { if (g) e1(p); p = p + 1; e1(p); }
void f_jis(int p) { if (g) e1(p); p = p + 1; h = p; }
void f_jij(int p) { if (g) e1(p); p = p + 1; if (g) e1(p); }
void f_jru(int p) { if (g) e1(p); p = e0(); e1(p); }
void f_jrs(int p) { if (g) e1(p); p = e0(); h = p; }
void f_jrj(int p) { if (g) e1(p); p = e0(); if (g) e1(p); }
