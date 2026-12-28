/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int);
void f_l_cba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); }
void f_p_cba(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); }
void f_l_bca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); }
void f_p_bca(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); }
void f_l_cab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); }
void f_p_cab(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); }
void f_l_acb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); }
void f_p_acb(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); }
void f_l_bac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); }
void f_p_bac(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); }
void f_l_abc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); }
void f_p_abc(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); }
void f_l_cbaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(a); }
void f_p_cbaa(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(a); }
void f_l_bcaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(a); }
void f_p_bcaa(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(a); }
void f_l_caba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(a); }
void f_p_caba(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(a); }
void f_l_cbba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(b); e1(a); }
void f_p_cbba(int a, int b, int c) { e0(); e1(c); e1(b); e1(b); e1(a); }
void f_l_acba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(a); }
void f_p_acba(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(a); }
void f_l_bcba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(b); e1(a); }
void f_p_bcba(int a, int b, int c) { e0(); e1(b); e1(c); e1(b); e1(a); }
void f_l_ccba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(b); e1(a); }
void f_p_ccba(int a, int b, int c) { e0(); e1(c); e1(c); e1(b); e1(a); }
void f_l_baca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(a); }
void f_p_baca(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(a); }
void f_l_abca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(a); }
void f_p_abca(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(a); }
void f_l_bbca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(c); e1(a); }
void f_p_bbca(int a, int b, int c) { e0(); e1(b); e1(b); e1(c); e1(a); }
void f_l_cbca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(c); e1(a); }
void f_p_cbca(int a, int b, int c) { e0(); e1(c); e1(b); e1(c); e1(a); }
void f_l_bcca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(c); e1(a); }
void f_p_bcca(int a, int b, int c) { e0(); e1(b); e1(c); e1(c); e1(a); }
void f_l_caab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(a); e1(b); }
void f_p_caab(int a, int b, int c) { e0(); e1(c); e1(a); e1(a); e1(b); }
void f_l_cbab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(b); }
void f_p_cbab(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(b); }
void f_l_acab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(a); e1(b); }
void f_p_acab(int a, int b, int c) { e0(); e1(a); e1(c); e1(a); e1(b); }
void f_l_bcab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(b); }
void f_p_bcab(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(b); }
void f_l_ccab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(a); e1(b); }
void f_p_ccab(int a, int b, int c) { e0(); e1(c); e1(c); e1(a); e1(b); }
void f_l_cabb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(b); }
void f_p_cabb(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(b); }
void f_l_acbb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(b); }
void f_p_acbb(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(b); }
void f_l_aacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(c); e1(b); }
void f_p_aacb(int a, int b, int c) { e0(); e1(a); e1(a); e1(c); e1(b); }
void f_l_bacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(b); }
void f_p_bacb(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(b); }
void f_l_cacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(c); e1(b); }
void f_p_cacb(int a, int b, int c) { e0(); e1(c); e1(a); e1(c); e1(b); }
void f_l_abcb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(b); }
void f_p_abcb(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(b); }
void f_l_accb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(c); e1(b); }
void f_p_accb(int a, int b, int c) { e0(); e1(a); e1(c); e1(c); e1(b); }
void f_l_baac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(a); e1(c); }
void f_p_baac(int a, int b, int c) { e0(); e1(b); e1(a); e1(a); e1(c); }
void f_l_abac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(a); e1(c); }
void f_p_abac(int a, int b, int c) { e0(); e1(a); e1(b); e1(a); e1(c); }
void f_l_bbac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(a); e1(c); }
void f_p_bbac(int a, int b, int c) { e0(); e1(b); e1(b); e1(a); e1(c); }
void f_l_cbac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(c); }
void f_p_cbac(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(c); }
void f_l_bcac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(c); }
void f_p_bcac(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(c); }
void f_l_aabc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(b); e1(c); }
void f_p_aabc(int a, int b, int c) { e0(); e1(a); e1(a); e1(b); e1(c); }
void f_l_babc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(b); e1(c); }
void f_p_babc(int a, int b, int c) { e0(); e1(b); e1(a); e1(b); e1(c); }
void f_l_cabc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(c); }
void f_p_cabc(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(c); }
void f_l_abbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(b); e1(c); }
void f_p_abbc(int a, int b, int c) { e0(); e1(a); e1(b); e1(b); e1(c); }
void f_l_acbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(c); }
void f_p_acbc(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(c); }
void f_l_bacc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(c); }
void f_p_bacc(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(c); }
void f_l_abcc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(c); }
void f_p_abcc(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(c); }
void f_l_cbaaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(a); e1(a); }
void f_p_cbaaa(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(a); e1(a); }
void f_l_bcaaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(a); e1(a); }
void f_p_bcaaa(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(a); e1(a); }
void f_l_cabaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(a); e1(a); }
void f_p_cabaa(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(a); e1(a); }
void f_l_cbbaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(b); e1(a); e1(a); }
void f_p_cbbaa(int a, int b, int c) { e0(); e1(c); e1(b); e1(b); e1(a); e1(a); }
void f_l_acbaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(a); e1(a); }
void f_p_acbaa(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(a); e1(a); }
void f_l_bcbaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(b); e1(a); e1(a); }
void f_p_bcbaa(int a, int b, int c) { e0(); e1(b); e1(c); e1(b); e1(a); e1(a); }
void f_l_ccbaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(b); e1(a); e1(a); }
void f_p_ccbaa(int a, int b, int c) { e0(); e1(c); e1(c); e1(b); e1(a); e1(a); }
void f_l_bacaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(a); e1(a); }
void f_p_bacaa(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(a); e1(a); }
void f_l_abcaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(a); e1(a); }
void f_p_abcaa(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(a); e1(a); }
void f_l_bbcaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(c); e1(a); e1(a); }
void f_p_bbcaa(int a, int b, int c) { e0(); e1(b); e1(b); e1(c); e1(a); e1(a); }
void f_l_cbcaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(c); e1(a); e1(a); }
void f_p_cbcaa(int a, int b, int c) { e0(); e1(c); e1(b); e1(c); e1(a); e1(a); }
void f_l_bccaa(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(c); e1(a); e1(a); }
void f_p_bccaa(int a, int b, int c) { e0(); e1(b); e1(c); e1(c); e1(a); e1(a); }
void f_l_caaba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(a); e1(b); e1(a); }
void f_p_caaba(int a, int b, int c) { e0(); e1(c); e1(a); e1(a); e1(b); e1(a); }
void f_l_cbaba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(b); e1(a); }
void f_p_cbaba(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(b); e1(a); }
void f_l_acaba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(a); e1(b); e1(a); }
void f_p_acaba(int a, int b, int c) { e0(); e1(a); e1(c); e1(a); e1(b); e1(a); }
void f_l_bcaba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(b); e1(a); }
void f_p_bcaba(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(b); e1(a); }
void f_l_ccaba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(a); e1(b); e1(a); }
void f_p_ccaba(int a, int b, int c) { e0(); e1(c); e1(c); e1(a); e1(b); e1(a); }
void f_l_cabba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(b); e1(a); }
void f_p_cabba(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(b); e1(a); }
void f_l_cbbba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(b); e1(b); e1(a); }
void f_p_cbbba(int a, int b, int c) { e0(); e1(c); e1(b); e1(b); e1(b); e1(a); }
void f_l_acbba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(b); e1(a); }
void f_p_acbba(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(b); e1(a); }
void f_l_bcbba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(b); e1(b); e1(a); }
void f_p_bcbba(int a, int b, int c) { e0(); e1(b); e1(c); e1(b); e1(b); e1(a); }
void f_l_ccbba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(b); e1(b); e1(a); }
void f_p_ccbba(int a, int b, int c) { e0(); e1(c); e1(c); e1(b); e1(b); e1(a); }
void f_l_aacba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(c); e1(b); e1(a); }
void f_p_aacba(int a, int b, int c) { e0(); e1(a); e1(a); e1(c); e1(b); e1(a); }
void f_l_bacba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(b); e1(a); }
void f_p_bacba(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(b); e1(a); }
void f_l_cacba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(c); e1(b); e1(a); }
void f_p_cacba(int a, int b, int c) { e0(); e1(c); e1(a); e1(c); e1(b); e1(a); }
void f_l_abcba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(b); e1(a); }
void f_p_abcba(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(b); e1(a); }
void f_l_bbcba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(c); e1(b); e1(a); }
void f_p_bbcba(int a, int b, int c) { e0(); e1(b); e1(b); e1(c); e1(b); e1(a); }
void f_l_cbcba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(c); e1(b); e1(a); }
void f_p_cbcba(int a, int b, int c) { e0(); e1(c); e1(b); e1(c); e1(b); e1(a); }
void f_l_accba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(c); e1(b); e1(a); }
void f_p_accba(int a, int b, int c) { e0(); e1(a); e1(c); e1(c); e1(b); e1(a); }
void f_l_bccba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(c); e1(b); e1(a); }
void f_p_bccba(int a, int b, int c) { e0(); e1(b); e1(c); e1(c); e1(b); e1(a); }
void f_l_cccba(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(c); e1(b); e1(a); }
void f_p_cccba(int a, int b, int c) { e0(); e1(c); e1(c); e1(c); e1(b); e1(a); }
void f_l_baaca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(a); e1(c); e1(a); }
void f_p_baaca(int a, int b, int c) { e0(); e1(b); e1(a); e1(a); e1(c); e1(a); }
void f_l_abaca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(a); e1(c); e1(a); }
void f_p_abaca(int a, int b, int c) { e0(); e1(a); e1(b); e1(a); e1(c); e1(a); }
void f_l_bbaca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(a); e1(c); e1(a); }
void f_p_bbaca(int a, int b, int c) { e0(); e1(b); e1(b); e1(a); e1(c); e1(a); }
void f_l_cbaca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(c); e1(a); }
void f_p_cbaca(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(c); e1(a); }
void f_l_bcaca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(c); e1(a); }
void f_p_bcaca(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(c); e1(a); }
void f_l_aabca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(b); e1(c); e1(a); }
void f_p_aabca(int a, int b, int c) { e0(); e1(a); e1(a); e1(b); e1(c); e1(a); }
void f_l_babca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(b); e1(c); e1(a); }
void f_p_babca(int a, int b, int c) { e0(); e1(b); e1(a); e1(b); e1(c); e1(a); }
void f_l_cabca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(c); e1(a); }
void f_p_cabca(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(c); e1(a); }
void f_l_abbca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(b); e1(c); e1(a); }
void f_p_abbca(int a, int b, int c) { e0(); e1(a); e1(b); e1(b); e1(c); e1(a); }
void f_l_bbbca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(b); e1(c); e1(a); }
void f_p_bbbca(int a, int b, int c) { e0(); e1(b); e1(b); e1(b); e1(c); e1(a); }
void f_l_cbbca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(b); e1(c); e1(a); }
void f_p_cbbca(int a, int b, int c) { e0(); e1(c); e1(b); e1(b); e1(c); e1(a); }
void f_l_acbca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(c); e1(a); }
void f_p_acbca(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(c); e1(a); }
void f_l_bcbca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(b); e1(c); e1(a); }
void f_p_bcbca(int a, int b, int c) { e0(); e1(b); e1(c); e1(b); e1(c); e1(a); }
void f_l_ccbca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(b); e1(c); e1(a); }
void f_p_ccbca(int a, int b, int c) { e0(); e1(c); e1(c); e1(b); e1(c); e1(a); }
void f_l_bacca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(c); e1(a); }
void f_p_bacca(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(c); e1(a); }
void f_l_abcca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(c); e1(a); }
void f_p_abcca(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(c); e1(a); }
void f_l_bbcca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(c); e1(c); e1(a); }
void f_p_bbcca(int a, int b, int c) { e0(); e1(b); e1(b); e1(c); e1(c); e1(a); }
void f_l_cbcca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(c); e1(c); e1(a); }
void f_p_cbcca(int a, int b, int c) { e0(); e1(c); e1(b); e1(c); e1(c); e1(a); }
void f_l_bccca(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(c); e1(c); e1(a); }
void f_p_bccca(int a, int b, int c) { e0(); e1(b); e1(c); e1(c); e1(c); e1(a); }
void f_l_caaab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(a); e1(a); e1(b); }
void f_p_caaab(int a, int b, int c) { e0(); e1(c); e1(a); e1(a); e1(a); e1(b); }
void f_l_cbaab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(a); e1(b); }
void f_p_cbaab(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(a); e1(b); }
void f_l_acaab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(a); e1(a); e1(b); }
void f_p_acaab(int a, int b, int c) { e0(); e1(a); e1(c); e1(a); e1(a); e1(b); }
void f_l_bcaab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(a); e1(b); }
void f_p_bcaab(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(a); e1(b); }
void f_l_ccaab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(a); e1(a); e1(b); }
void f_p_ccaab(int a, int b, int c) { e0(); e1(c); e1(c); e1(a); e1(a); e1(b); }
void f_l_cabab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(a); e1(b); }
void f_p_cabab(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(a); e1(b); }
void f_l_cbbab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(b); e1(a); e1(b); }
void f_p_cbbab(int a, int b, int c) { e0(); e1(c); e1(b); e1(b); e1(a); e1(b); }
void f_l_acbab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(a); e1(b); }
void f_p_acbab(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(a); e1(b); }
void f_l_bcbab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(b); e1(a); e1(b); }
void f_p_bcbab(int a, int b, int c) { e0(); e1(b); e1(c); e1(b); e1(a); e1(b); }
void f_l_ccbab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(b); e1(a); e1(b); }
void f_p_ccbab(int a, int b, int c) { e0(); e1(c); e1(c); e1(b); e1(a); e1(b); }
void f_l_aacab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(c); e1(a); e1(b); }
void f_p_aacab(int a, int b, int c) { e0(); e1(a); e1(a); e1(c); e1(a); e1(b); }
void f_l_bacab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(a); e1(b); }
void f_p_bacab(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(a); e1(b); }
void f_l_cacab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(c); e1(a); e1(b); }
void f_p_cacab(int a, int b, int c) { e0(); e1(c); e1(a); e1(c); e1(a); e1(b); }
void f_l_abcab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(a); e1(b); }
void f_p_abcab(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(a); e1(b); }
void f_l_bbcab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(c); e1(a); e1(b); }
void f_p_bbcab(int a, int b, int c) { e0(); e1(b); e1(b); e1(c); e1(a); e1(b); }
void f_l_cbcab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(c); e1(a); e1(b); }
void f_p_cbcab(int a, int b, int c) { e0(); e1(c); e1(b); e1(c); e1(a); e1(b); }
void f_l_accab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(c); e1(a); e1(b); }
void f_p_accab(int a, int b, int c) { e0(); e1(a); e1(c); e1(c); e1(a); e1(b); }
void f_l_bccab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(c); e1(a); e1(b); }
void f_p_bccab(int a, int b, int c) { e0(); e1(b); e1(c); e1(c); e1(a); e1(b); }
void f_l_cccab(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(c); e1(a); e1(b); }
void f_p_cccab(int a, int b, int c) { e0(); e1(c); e1(c); e1(c); e1(a); e1(b); }
void f_l_caabb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(a); e1(b); e1(b); }
void f_p_caabb(int a, int b, int c) { e0(); e1(c); e1(a); e1(a); e1(b); e1(b); }
void f_l_cbabb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(b); e1(b); }
void f_p_cbabb(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(b); e1(b); }
void f_l_acabb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(a); e1(b); e1(b); }
void f_p_acabb(int a, int b, int c) { e0(); e1(a); e1(c); e1(a); e1(b); e1(b); }
void f_l_bcabb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(b); e1(b); }
void f_p_bcabb(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(b); e1(b); }
void f_l_ccabb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(a); e1(b); e1(b); }
void f_p_ccabb(int a, int b, int c) { e0(); e1(c); e1(c); e1(a); e1(b); e1(b); }
void f_l_cabbb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(b); e1(b); }
void f_p_cabbb(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(b); e1(b); }
void f_l_acbbb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(b); e1(b); }
void f_p_acbbb(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(b); e1(b); }
void f_l_aacbb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(c); e1(b); e1(b); }
void f_p_aacbb(int a, int b, int c) { e0(); e1(a); e1(a); e1(c); e1(b); e1(b); }
void f_l_bacbb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(b); e1(b); }
void f_p_bacbb(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(b); e1(b); }
void f_l_cacbb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(c); e1(b); e1(b); }
void f_p_cacbb(int a, int b, int c) { e0(); e1(c); e1(a); e1(c); e1(b); e1(b); }
void f_l_abcbb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(b); e1(b); }
void f_p_abcbb(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(b); e1(b); }
void f_l_accbb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(c); e1(b); e1(b); }
void f_p_accbb(int a, int b, int c) { e0(); e1(a); e1(c); e1(c); e1(b); e1(b); }
void f_l_aaacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(a); e1(c); e1(b); }
void f_p_aaacb(int a, int b, int c) { e0(); e1(a); e1(a); e1(a); e1(c); e1(b); }
void f_l_baacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(a); e1(c); e1(b); }
void f_p_baacb(int a, int b, int c) { e0(); e1(b); e1(a); e1(a); e1(c); e1(b); }
void f_l_caacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(a); e1(c); e1(b); }
void f_p_caacb(int a, int b, int c) { e0(); e1(c); e1(a); e1(a); e1(c); e1(b); }
void f_l_abacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(a); e1(c); e1(b); }
void f_p_abacb(int a, int b, int c) { e0(); e1(a); e1(b); e1(a); e1(c); e1(b); }
void f_l_bbacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(a); e1(c); e1(b); }
void f_p_bbacb(int a, int b, int c) { e0(); e1(b); e1(b); e1(a); e1(c); e1(b); }
void f_l_cbacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(c); e1(b); }
void f_p_cbacb(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(c); e1(b); }
void f_l_acacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(a); e1(c); e1(b); }
void f_p_acacb(int a, int b, int c) { e0(); e1(a); e1(c); e1(a); e1(c); e1(b); }
void f_l_bcacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(c); e1(b); }
void f_p_bcacb(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(c); e1(b); }
void f_l_ccacb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(a); e1(c); e1(b); }
void f_p_ccacb(int a, int b, int c) { e0(); e1(c); e1(c); e1(a); e1(c); e1(b); }
void f_l_aabcb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(b); e1(c); e1(b); }
void f_p_aabcb(int a, int b, int c) { e0(); e1(a); e1(a); e1(b); e1(c); e1(b); }
void f_l_babcb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(b); e1(c); e1(b); }
void f_p_babcb(int a, int b, int c) { e0(); e1(b); e1(a); e1(b); e1(c); e1(b); }
void f_l_cabcb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(c); e1(b); }
void f_p_cabcb(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(c); e1(b); }
void f_l_abbcb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(b); e1(c); e1(b); }
void f_p_abbcb(int a, int b, int c) { e0(); e1(a); e1(b); e1(b); e1(c); e1(b); }
void f_l_acbcb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(c); e1(b); }
void f_p_acbcb(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(c); e1(b); }
void f_l_aaccb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(c); e1(c); e1(b); }
void f_p_aaccb(int a, int b, int c) { e0(); e1(a); e1(a); e1(c); e1(c); e1(b); }
void f_l_baccb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(c); e1(b); }
void f_p_baccb(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(c); e1(b); }
void f_l_caccb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(c); e1(c); e1(b); }
void f_p_caccb(int a, int b, int c) { e0(); e1(c); e1(a); e1(c); e1(c); e1(b); }
void f_l_abccb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(c); e1(b); }
void f_p_abccb(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(c); e1(b); }
void f_l_acccb(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(c); e1(c); e1(b); }
void f_p_acccb(int a, int b, int c) { e0(); e1(a); e1(c); e1(c); e1(c); e1(b); }
void f_l_baaac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(a); e1(a); e1(c); }
void f_p_baaac(int a, int b, int c) { e0(); e1(b); e1(a); e1(a); e1(a); e1(c); }
void f_l_abaac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(a); e1(a); e1(c); }
void f_p_abaac(int a, int b, int c) { e0(); e1(a); e1(b); e1(a); e1(a); e1(c); }
void f_l_bbaac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(a); e1(a); e1(c); }
void f_p_bbaac(int a, int b, int c) { e0(); e1(b); e1(b); e1(a); e1(a); e1(c); }
void f_l_cbaac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(a); e1(c); }
void f_p_cbaac(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(a); e1(c); }
void f_l_bcaac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(a); e1(c); }
void f_p_bcaac(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(a); e1(c); }
void f_l_aabac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(b); e1(a); e1(c); }
void f_p_aabac(int a, int b, int c) { e0(); e1(a); e1(a); e1(b); e1(a); e1(c); }
void f_l_babac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(b); e1(a); e1(c); }
void f_p_babac(int a, int b, int c) { e0(); e1(b); e1(a); e1(b); e1(a); e1(c); }
void f_l_cabac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(a); e1(c); }
void f_p_cabac(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(a); e1(c); }
void f_l_abbac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(b); e1(a); e1(c); }
void f_p_abbac(int a, int b, int c) { e0(); e1(a); e1(b); e1(b); e1(a); e1(c); }
void f_l_bbbac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(b); e1(a); e1(c); }
void f_p_bbbac(int a, int b, int c) { e0(); e1(b); e1(b); e1(b); e1(a); e1(c); }
void f_l_cbbac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(b); e1(a); e1(c); }
void f_p_cbbac(int a, int b, int c) { e0(); e1(c); e1(b); e1(b); e1(a); e1(c); }
void f_l_acbac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(a); e1(c); }
void f_p_acbac(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(a); e1(c); }
void f_l_bcbac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(b); e1(a); e1(c); }
void f_p_bcbac(int a, int b, int c) { e0(); e1(b); e1(c); e1(b); e1(a); e1(c); }
void f_l_ccbac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(b); e1(a); e1(c); }
void f_p_ccbac(int a, int b, int c) { e0(); e1(c); e1(c); e1(b); e1(a); e1(c); }
void f_l_bacac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(a); e1(c); }
void f_p_bacac(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(a); e1(c); }
void f_l_abcac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(a); e1(c); }
void f_p_abcac(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(a); e1(c); }
void f_l_bbcac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(c); e1(a); e1(c); }
void f_p_bbcac(int a, int b, int c) { e0(); e1(b); e1(b); e1(c); e1(a); e1(c); }
void f_l_cbcac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(c); e1(a); e1(c); }
void f_p_cbcac(int a, int b, int c) { e0(); e1(c); e1(b); e1(c); e1(a); e1(c); }
void f_l_bccac(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(c); e1(a); e1(c); }
void f_p_bccac(int a, int b, int c) { e0(); e1(b); e1(c); e1(c); e1(a); e1(c); }
void f_l_aaabc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(a); e1(b); e1(c); }
void f_p_aaabc(int a, int b, int c) { e0(); e1(a); e1(a); e1(a); e1(b); e1(c); }
void f_l_baabc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(a); e1(b); e1(c); }
void f_p_baabc(int a, int b, int c) { e0(); e1(b); e1(a); e1(a); e1(b); e1(c); }
void f_l_caabc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(a); e1(b); e1(c); }
void f_p_caabc(int a, int b, int c) { e0(); e1(c); e1(a); e1(a); e1(b); e1(c); }
void f_l_ababc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(a); e1(b); e1(c); }
void f_p_ababc(int a, int b, int c) { e0(); e1(a); e1(b); e1(a); e1(b); e1(c); }
void f_l_bbabc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(a); e1(b); e1(c); }
void f_p_bbabc(int a, int b, int c) { e0(); e1(b); e1(b); e1(a); e1(b); e1(c); }
void f_l_cbabc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(b); e1(c); }
void f_p_cbabc(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(b); e1(c); }
void f_l_acabc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(a); e1(b); e1(c); }
void f_p_acabc(int a, int b, int c) { e0(); e1(a); e1(c); e1(a); e1(b); e1(c); }
void f_l_bcabc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(b); e1(c); }
void f_p_bcabc(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(b); e1(c); }
void f_l_ccabc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(c); e1(a); e1(b); e1(c); }
void f_p_ccabc(int a, int b, int c) { e0(); e1(c); e1(c); e1(a); e1(b); e1(c); }
void f_l_aabbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(b); e1(b); e1(c); }
void f_p_aabbc(int a, int b, int c) { e0(); e1(a); e1(a); e1(b); e1(b); e1(c); }
void f_l_babbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(b); e1(b); e1(c); }
void f_p_babbc(int a, int b, int c) { e0(); e1(b); e1(a); e1(b); e1(b); e1(c); }
void f_l_cabbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(b); e1(c); }
void f_p_cabbc(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(b); e1(c); }
void f_l_abbbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(b); e1(b); e1(c); }
void f_p_abbbc(int a, int b, int c) { e0(); e1(a); e1(b); e1(b); e1(b); e1(c); }
void f_l_acbbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(b); e1(c); }
void f_p_acbbc(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(b); e1(c); }
void f_l_aacbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(c); e1(b); e1(c); }
void f_p_aacbc(int a, int b, int c) { e0(); e1(a); e1(a); e1(c); e1(b); e1(c); }
void f_l_bacbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(b); e1(c); }
void f_p_bacbc(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(b); e1(c); }
void f_l_cacbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(c); e1(b); e1(c); }
void f_p_cacbc(int a, int b, int c) { e0(); e1(c); e1(a); e1(c); e1(b); e1(c); }
void f_l_abcbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(b); e1(c); }
void f_p_abcbc(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(b); e1(c); }
void f_l_accbc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(c); e1(b); e1(c); }
void f_p_accbc(int a, int b, int c) { e0(); e1(a); e1(c); e1(c); e1(b); e1(c); }
void f_l_baacc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(a); e1(c); e1(c); }
void f_p_baacc(int a, int b, int c) { e0(); e1(b); e1(a); e1(a); e1(c); e1(c); }
void f_l_abacc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(a); e1(c); e1(c); }
void f_p_abacc(int a, int b, int c) { e0(); e1(a); e1(b); e1(a); e1(c); e1(c); }
void f_l_bbacc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(b); e1(a); e1(c); e1(c); }
void f_p_bbacc(int a, int b, int c) { e0(); e1(b); e1(b); e1(a); e1(c); e1(c); }
void f_l_cbacc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(b); e1(a); e1(c); e1(c); }
void f_p_cbacc(int a, int b, int c) { e0(); e1(c); e1(b); e1(a); e1(c); e1(c); }
void f_l_bcacc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(c); e1(a); e1(c); e1(c); }
void f_p_bcacc(int a, int b, int c) { e0(); e1(b); e1(c); e1(a); e1(c); e1(c); }
void f_l_aabcc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(a); e1(b); e1(c); e1(c); }
void f_p_aabcc(int a, int b, int c) { e0(); e1(a); e1(a); e1(b); e1(c); e1(c); }
void f_l_babcc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(b); e1(c); e1(c); }
void f_p_babcc(int a, int b, int c) { e0(); e1(b); e1(a); e1(b); e1(c); e1(c); }
void f_l_cabcc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(c); e1(a); e1(b); e1(c); e1(c); }
void f_p_cabcc(int a, int b, int c) { e0(); e1(c); e1(a); e1(b); e1(c); e1(c); }
void f_l_abbcc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(b); e1(c); e1(c); }
void f_p_abbcc(int a, int b, int c) { e0(); e1(a); e1(b); e1(b); e1(c); e1(c); }
void f_l_acbcc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(c); e1(b); e1(c); e1(c); }
void f_p_acbcc(int a, int b, int c) { e0(); e1(a); e1(c); e1(b); e1(c); e1(c); }
void f_l_baccc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(b); e1(a); e1(c); e1(c); e1(c); }
void f_p_baccc(int a, int b, int c) { e0(); e1(b); e1(a); e1(c); e1(c); e1(c); }
void f_l_abccc(void) { int a, b, c; a = e0(); b = e0(); c = e0(); e0(); e1(a); e1(b); e1(c); e1(c); e1(c); }
void f_p_abccc(int a, int b, int c) { e0(); e1(a); e1(b); e1(c); e1(c); e1(c); }
