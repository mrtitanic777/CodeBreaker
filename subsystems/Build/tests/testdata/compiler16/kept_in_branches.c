/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int, int); extern int g, h;
void f_n(int p) { e0(); }
void f_nn(int p) { e0(); e0(); }
void f_nnn(int p) { e0(); e0(); e0(); }
void f_nnu(int p) { e0(); e0(); e1(p); }
void f_nni(int p) { e0(); e0(); if (g) e1(p); }
void f_nnj(int p) { e0(); e0(); if (g) { e1(p); e1(p); } }
void f_nnk(int p) { e0(); e0(); if (g) e1(p); else e2(p, 1); }
void f_nnt(int p) { e0(); e0(); if (p) e0(); }
void f_nnw(int p) { e0(); e0(); while (g) e1(p); }
void f_nu(int p) { e0(); e1(p); }
void f_nun(int p) { e0(); e1(p); e0(); }
void f_nuu(int p) { e0(); e1(p); e1(p); }
void f_nui(int p) { e0(); e1(p); if (g) e1(p); }
void f_nuj(int p) { e0(); e1(p); if (g) { e1(p); e1(p); } }
void f_nuk(int p) { e0(); e1(p); if (g) e1(p); else e2(p, 1); }
void f_nut(int p) { e0(); e1(p); if (p) e0(); }
void f_nuw(int p) { e0(); e1(p); while (g) e1(p); }
void f_ni(int p) { e0(); if (g) e1(p); }
void f_nin(int p) { e0(); if (g) e1(p); e0(); }
void f_niu(int p) { e0(); if (g) e1(p); e1(p); }
void f_nii(int p) { e0(); if (g) e1(p); if (g) e1(p); }
void f_nij(int p) { e0(); if (g) e1(p); if (g) { e1(p); e1(p); } }
void f_nik(int p) { e0(); if (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_nit(int p) { e0(); if (g) e1(p); if (p) e0(); }
void f_niw(int p) { e0(); if (g) e1(p); while (g) e1(p); }
void f_nj(int p) { e0(); if (g) { e1(p); e1(p); } }
void f_njn(int p) { e0(); if (g) { e1(p); e1(p); } e0(); }
void f_nju(int p) { e0(); if (g) { e1(p); e1(p); } e1(p); }
void f_nji(int p) { e0(); if (g) { e1(p); e1(p); } if (g) e1(p); }
void f_njj(int p) { e0(); if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } }
void f_njk(int p) { e0(); if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); }
void f_njt(int p) { e0(); if (g) { e1(p); e1(p); } if (p) e0(); }
void f_njw(int p) { e0(); if (g) { e1(p); e1(p); } while (g) e1(p); }
void f_nk(int p) { e0(); if (g) e1(p); else e2(p, 1); }
void f_nkn(int p) { e0(); if (g) e1(p); else e2(p, 1); e0(); }
void f_nku(int p) { e0(); if (g) e1(p); else e2(p, 1); e1(p); }
void f_nki(int p) { e0(); if (g) e1(p); else e2(p, 1); if (g) e1(p); }
void f_nkj(int p) { e0(); if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } }
void f_nkk(int p) { e0(); if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); }
void f_nkt(int p) { e0(); if (g) e1(p); else e2(p, 1); if (p) e0(); }
void f_nkw(int p) { e0(); if (g) e1(p); else e2(p, 1); while (g) e1(p); }
void f_nt(int p) { e0(); if (p) e0(); }
void f_ntn(int p) { e0(); if (p) e0(); e0(); }
void f_ntu(int p) { e0(); if (p) e0(); e1(p); }
void f_nti(int p) { e0(); if (p) e0(); if (g) e1(p); }
void f_ntj(int p) { e0(); if (p) e0(); if (g) { e1(p); e1(p); } }
void f_ntk(int p) { e0(); if (p) e0(); if (g) e1(p); else e2(p, 1); }
void f_ntt(int p) { e0(); if (p) e0(); if (p) e0(); }
void f_ntw(int p) { e0(); if (p) e0(); while (g) e1(p); }
void f_nw(int p) { e0(); while (g) e1(p); }
void f_nwn(int p) { e0(); while (g) e1(p); e0(); }
void f_nwu(int p) { e0(); while (g) e1(p); e1(p); }
void f_nwi(int p) { e0(); while (g) e1(p); if (g) e1(p); }
void f_nwj(int p) { e0(); while (g) e1(p); if (g) { e1(p); e1(p); } }
void f_nwk(int p) { e0(); while (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_nwt(int p) { e0(); while (g) e1(p); if (p) e0(); }
void f_nww(int p) { e0(); while (g) e1(p); while (g) e1(p); }
void f_u(int p) { e1(p); }
void f_un(int p) { e1(p); e0(); }
void f_unn(int p) { e1(p); e0(); e0(); }
void f_unu(int p) { e1(p); e0(); e1(p); }
void f_uni(int p) { e1(p); e0(); if (g) e1(p); }
void f_unj(int p) { e1(p); e0(); if (g) { e1(p); e1(p); } }
void f_unk(int p) { e1(p); e0(); if (g) e1(p); else e2(p, 1); }
void f_unt(int p) { e1(p); e0(); if (p) e0(); }
void f_unw(int p) { e1(p); e0(); while (g) e1(p); }
void f_uu(int p) { e1(p); e1(p); }
void f_uun(int p) { e1(p); e1(p); e0(); }
void f_uuu(int p) { e1(p); e1(p); e1(p); }
void f_uui(int p) { e1(p); e1(p); if (g) e1(p); }
void f_uuj(int p) { e1(p); e1(p); if (g) { e1(p); e1(p); } }
void f_uuk(int p) { e1(p); e1(p); if (g) e1(p); else e2(p, 1); }
void f_uut(int p) { e1(p); e1(p); if (p) e0(); }
void f_uuw(int p) { e1(p); e1(p); while (g) e1(p); }
void f_ui(int p) { e1(p); if (g) e1(p); }
void f_uin(int p) { e1(p); if (g) e1(p); e0(); }
void f_uiu(int p) { e1(p); if (g) e1(p); e1(p); }
void f_uii(int p) { e1(p); if (g) e1(p); if (g) e1(p); }
void f_uij(int p) { e1(p); if (g) e1(p); if (g) { e1(p); e1(p); } }
void f_uik(int p) { e1(p); if (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_uit(int p) { e1(p); if (g) e1(p); if (p) e0(); }
void f_uiw(int p) { e1(p); if (g) e1(p); while (g) e1(p); }
void f_uj(int p) { e1(p); if (g) { e1(p); e1(p); } }
void f_ujn(int p) { e1(p); if (g) { e1(p); e1(p); } e0(); }
void f_uju(int p) { e1(p); if (g) { e1(p); e1(p); } e1(p); }
void f_uji(int p) { e1(p); if (g) { e1(p); e1(p); } if (g) e1(p); }
void f_ujj(int p) { e1(p); if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } }
void f_ujk(int p) { e1(p); if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); }
void f_ujt(int p) { e1(p); if (g) { e1(p); e1(p); } if (p) e0(); }
void f_ujw(int p) { e1(p); if (g) { e1(p); e1(p); } while (g) e1(p); }
void f_uk(int p) { e1(p); if (g) e1(p); else e2(p, 1); }
void f_ukn(int p) { e1(p); if (g) e1(p); else e2(p, 1); e0(); }
void f_uku(int p) { e1(p); if (g) e1(p); else e2(p, 1); e1(p); }
void f_uki(int p) { e1(p); if (g) e1(p); else e2(p, 1); if (g) e1(p); }
void f_ukj(int p) { e1(p); if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } }
void f_ukk(int p) { e1(p); if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); }
void f_ukt(int p) { e1(p); if (g) e1(p); else e2(p, 1); if (p) e0(); }
void f_ukw(int p) { e1(p); if (g) e1(p); else e2(p, 1); while (g) e1(p); }
void f_ut(int p) { e1(p); if (p) e0(); }
void f_utn(int p) { e1(p); if (p) e0(); e0(); }
void f_utu(int p) { e1(p); if (p) e0(); e1(p); }
void f_uti(int p) { e1(p); if (p) e0(); if (g) e1(p); }
void f_utj(int p) { e1(p); if (p) e0(); if (g) { e1(p); e1(p); } }
void f_utk(int p) { e1(p); if (p) e0(); if (g) e1(p); else e2(p, 1); }
void f_utt(int p) { e1(p); if (p) e0(); if (p) e0(); }
void f_utw(int p) { e1(p); if (p) e0(); while (g) e1(p); }
void f_uw(int p) { e1(p); while (g) e1(p); }
void f_uwn(int p) { e1(p); while (g) e1(p); e0(); }
void f_uwu(int p) { e1(p); while (g) e1(p); e1(p); }
void f_uwi(int p) { e1(p); while (g) e1(p); if (g) e1(p); }
void f_uwj(int p) { e1(p); while (g) e1(p); if (g) { e1(p); e1(p); } }
void f_uwk(int p) { e1(p); while (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_uwt(int p) { e1(p); while (g) e1(p); if (p) e0(); }
void f_uww(int p) { e1(p); while (g) e1(p); while (g) e1(p); }
void f_i(int p) { if (g) e1(p); }
void f_in(int p) { if (g) e1(p); e0(); }
void f_inn(int p) { if (g) e1(p); e0(); e0(); }
void f_inu(int p) { if (g) e1(p); e0(); e1(p); }
void f_ini(int p) { if (g) e1(p); e0(); if (g) e1(p); }
void f_inj(int p) { if (g) e1(p); e0(); if (g) { e1(p); e1(p); } }
void f_ink(int p) { if (g) e1(p); e0(); if (g) e1(p); else e2(p, 1); }
void f_int(int p) { if (g) e1(p); e0(); if (p) e0(); }
void f_inw(int p) { if (g) e1(p); e0(); while (g) e1(p); }
void f_iu(int p) { if (g) e1(p); e1(p); }
void f_iun(int p) { if (g) e1(p); e1(p); e0(); }
void f_iuu(int p) { if (g) e1(p); e1(p); e1(p); }
void f_iui(int p) { if (g) e1(p); e1(p); if (g) e1(p); }
void f_iuj(int p) { if (g) e1(p); e1(p); if (g) { e1(p); e1(p); } }
void f_iuk(int p) { if (g) e1(p); e1(p); if (g) e1(p); else e2(p, 1); }
void f_iut(int p) { if (g) e1(p); e1(p); if (p) e0(); }
void f_iuw(int p) { if (g) e1(p); e1(p); while (g) e1(p); }
void f_ii(int p) { if (g) e1(p); if (g) e1(p); }
void f_iin(int p) { if (g) e1(p); if (g) e1(p); e0(); }
void f_iiu(int p) { if (g) e1(p); if (g) e1(p); e1(p); }
void f_iii(int p) { if (g) e1(p); if (g) e1(p); if (g) e1(p); }
void f_iij(int p) { if (g) e1(p); if (g) e1(p); if (g) { e1(p); e1(p); } }
void f_iik(int p) { if (g) e1(p); if (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_iit(int p) { if (g) e1(p); if (g) e1(p); if (p) e0(); }
void f_iiw(int p) { if (g) e1(p); if (g) e1(p); while (g) e1(p); }
void f_ij(int p) { if (g) e1(p); if (g) { e1(p); e1(p); } }
void f_ijn(int p) { if (g) e1(p); if (g) { e1(p); e1(p); } e0(); }
void f_iju(int p) { if (g) e1(p); if (g) { e1(p); e1(p); } e1(p); }
void f_iji(int p) { if (g) e1(p); if (g) { e1(p); e1(p); } if (g) e1(p); }
void f_ijj(int p) { if (g) e1(p); if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } }
void f_ijk(int p) { if (g) e1(p); if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); }
void f_ijt(int p) { if (g) e1(p); if (g) { e1(p); e1(p); } if (p) e0(); }
void f_ijw(int p) { if (g) e1(p); if (g) { e1(p); e1(p); } while (g) e1(p); }
void f_ik(int p) { if (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_ikn(int p) { if (g) e1(p); if (g) e1(p); else e2(p, 1); e0(); }
void f_iku(int p) { if (g) e1(p); if (g) e1(p); else e2(p, 1); e1(p); }
void f_iki(int p) { if (g) e1(p); if (g) e1(p); else e2(p, 1); if (g) e1(p); }
void f_ikj(int p) { if (g) e1(p); if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } }
void f_ikk(int p) { if (g) e1(p); if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); }
void f_ikt(int p) { if (g) e1(p); if (g) e1(p); else e2(p, 1); if (p) e0(); }
void f_ikw(int p) { if (g) e1(p); if (g) e1(p); else e2(p, 1); while (g) e1(p); }
void f_it(int p) { if (g) e1(p); if (p) e0(); }
void f_itn(int p) { if (g) e1(p); if (p) e0(); e0(); }
void f_itu(int p) { if (g) e1(p); if (p) e0(); e1(p); }
void f_iti(int p) { if (g) e1(p); if (p) e0(); if (g) e1(p); }
void f_itj(int p) { if (g) e1(p); if (p) e0(); if (g) { e1(p); e1(p); } }
void f_itk(int p) { if (g) e1(p); if (p) e0(); if (g) e1(p); else e2(p, 1); }
void f_itt(int p) { if (g) e1(p); if (p) e0(); if (p) e0(); }
void f_itw(int p) { if (g) e1(p); if (p) e0(); while (g) e1(p); }
void f_iw(int p) { if (g) e1(p); while (g) e1(p); }
void f_iwn(int p) { if (g) e1(p); while (g) e1(p); e0(); }
void f_iwu(int p) { if (g) e1(p); while (g) e1(p); e1(p); }
void f_iwi(int p) { if (g) e1(p); while (g) e1(p); if (g) e1(p); }
void f_iwj(int p) { if (g) e1(p); while (g) e1(p); if (g) { e1(p); e1(p); } }
void f_iwk(int p) { if (g) e1(p); while (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_iwt(int p) { if (g) e1(p); while (g) e1(p); if (p) e0(); }
void f_iww(int p) { if (g) e1(p); while (g) e1(p); while (g) e1(p); }
void f_j(int p) { if (g) { e1(p); e1(p); } }
void f_jn(int p) { if (g) { e1(p); e1(p); } e0(); }
void f_jnn(int p) { if (g) { e1(p); e1(p); } e0(); e0(); }
void f_jnu(int p) { if (g) { e1(p); e1(p); } e0(); e1(p); }
void f_jni(int p) { if (g) { e1(p); e1(p); } e0(); if (g) e1(p); }
void f_jnj(int p) { if (g) { e1(p); e1(p); } e0(); if (g) { e1(p); e1(p); } }
void f_jnk(int p) { if (g) { e1(p); e1(p); } e0(); if (g) e1(p); else e2(p, 1); }
void f_jnt(int p) { if (g) { e1(p); e1(p); } e0(); if (p) e0(); }
void f_jnw(int p) { if (g) { e1(p); e1(p); } e0(); while (g) e1(p); }
void f_ju(int p) { if (g) { e1(p); e1(p); } e1(p); }
void f_jun(int p) { if (g) { e1(p); e1(p); } e1(p); e0(); }
void f_juu(int p) { if (g) { e1(p); e1(p); } e1(p); e1(p); }
void f_jui(int p) { if (g) { e1(p); e1(p); } e1(p); if (g) e1(p); }
void f_juj(int p) { if (g) { e1(p); e1(p); } e1(p); if (g) { e1(p); e1(p); } }
void f_juk(int p) { if (g) { e1(p); e1(p); } e1(p); if (g) e1(p); else e2(p, 1); }
void f_jut(int p) { if (g) { e1(p); e1(p); } e1(p); if (p) e0(); }
void f_juw(int p) { if (g) { e1(p); e1(p); } e1(p); while (g) e1(p); }
void f_ji(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); }
void f_jin(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); e0(); }
void f_jiu(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); e1(p); }
void f_jii(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); if (g) e1(p); }
void f_jij(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); if (g) { e1(p); e1(p); } }
void f_jik(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_jit(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); if (p) e0(); }
void f_jiw(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); while (g) e1(p); }
void f_jj(int p) { if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } }
void f_jjn(int p) { if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } e0(); }
void f_jju(int p) { if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } e1(p); }
void f_jji(int p) { if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } if (g) e1(p); }
void f_jjj(int p) { if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } }
void f_jjk(int p) { if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); }
void f_jjt(int p) { if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } if (p) e0(); }
void f_jjw(int p) { if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } while (g) e1(p); }
void f_jk(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); }
void f_jkn(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); e0(); }
void f_jku(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); e1(p); }
void f_jki(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); if (g) e1(p); }
void f_jkj(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } }
void f_jkk(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); }
void f_jkt(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); if (p) e0(); }
void f_jkw(int p) { if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); while (g) e1(p); }
void f_jt(int p) { if (g) { e1(p); e1(p); } if (p) e0(); }
void f_jtn(int p) { if (g) { e1(p); e1(p); } if (p) e0(); e0(); }
void f_jtu(int p) { if (g) { e1(p); e1(p); } if (p) e0(); e1(p); }
void f_jti(int p) { if (g) { e1(p); e1(p); } if (p) e0(); if (g) e1(p); }
void f_jtj(int p) { if (g) { e1(p); e1(p); } if (p) e0(); if (g) { e1(p); e1(p); } }
void f_jtk(int p) { if (g) { e1(p); e1(p); } if (p) e0(); if (g) e1(p); else e2(p, 1); }
void f_jtt(int p) { if (g) { e1(p); e1(p); } if (p) e0(); if (p) e0(); }
void f_jtw(int p) { if (g) { e1(p); e1(p); } if (p) e0(); while (g) e1(p); }
void f_jw(int p) { if (g) { e1(p); e1(p); } while (g) e1(p); }
void f_jwn(int p) { if (g) { e1(p); e1(p); } while (g) e1(p); e0(); }
void f_jwu(int p) { if (g) { e1(p); e1(p); } while (g) e1(p); e1(p); }
void f_jwi(int p) { if (g) { e1(p); e1(p); } while (g) e1(p); if (g) e1(p); }
void f_jwj(int p) { if (g) { e1(p); e1(p); } while (g) e1(p); if (g) { e1(p); e1(p); } }
void f_jwk(int p) { if (g) { e1(p); e1(p); } while (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_jwt(int p) { if (g) { e1(p); e1(p); } while (g) e1(p); if (p) e0(); }
void f_jww(int p) { if (g) { e1(p); e1(p); } while (g) e1(p); while (g) e1(p); }
void f_k(int p) { if (g) e1(p); else e2(p, 1); }
void f_kn(int p) { if (g) e1(p); else e2(p, 1); e0(); }
void f_knn(int p) { if (g) e1(p); else e2(p, 1); e0(); e0(); }
void f_knu(int p) { if (g) e1(p); else e2(p, 1); e0(); e1(p); }
void f_kni(int p) { if (g) e1(p); else e2(p, 1); e0(); if (g) e1(p); }
void f_knj(int p) { if (g) e1(p); else e2(p, 1); e0(); if (g) { e1(p); e1(p); } }
void f_knk(int p) { if (g) e1(p); else e2(p, 1); e0(); if (g) e1(p); else e2(p, 1); }
void f_knt(int p) { if (g) e1(p); else e2(p, 1); e0(); if (p) e0(); }
void f_knw(int p) { if (g) e1(p); else e2(p, 1); e0(); while (g) e1(p); }
void f_ku(int p) { if (g) e1(p); else e2(p, 1); e1(p); }
void f_kun(int p) { if (g) e1(p); else e2(p, 1); e1(p); e0(); }
void f_kuu(int p) { if (g) e1(p); else e2(p, 1); e1(p); e1(p); }
void f_kui(int p) { if (g) e1(p); else e2(p, 1); e1(p); if (g) e1(p); }
void f_kuj(int p) { if (g) e1(p); else e2(p, 1); e1(p); if (g) { e1(p); e1(p); } }
void f_kuk(int p) { if (g) e1(p); else e2(p, 1); e1(p); if (g) e1(p); else e2(p, 1); }
void f_kut(int p) { if (g) e1(p); else e2(p, 1); e1(p); if (p) e0(); }
void f_kuw(int p) { if (g) e1(p); else e2(p, 1); e1(p); while (g) e1(p); }
void f_ki(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); }
void f_kin(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); e0(); }
void f_kiu(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); e1(p); }
void f_kii(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); if (g) e1(p); }
void f_kij(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); if (g) { e1(p); e1(p); } }
void f_kik(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_kit(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); if (p) e0(); }
void f_kiw(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); while (g) e1(p); }
void f_kj(int p) { if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } }
void f_kjn(int p) { if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } e0(); }
void f_kju(int p) { if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } e1(p); }
void f_kji(int p) { if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } if (g) e1(p); }
void f_kjj(int p) { if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } }
void f_kjk(int p) { if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); }
void f_kjt(int p) { if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } if (p) e0(); }
void f_kjw(int p) { if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } while (g) e1(p); }
void f_kk(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); }
void f_kkn(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); e0(); }
void f_kku(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); e1(p); }
void f_kki(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); if (g) e1(p); }
void f_kkj(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } }
void f_kkk(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); }
void f_kkt(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); if (p) e0(); }
void f_kkw(int p) { if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); while (g) e1(p); }
void f_kt(int p) { if (g) e1(p); else e2(p, 1); if (p) e0(); }
void f_ktn(int p) { if (g) e1(p); else e2(p, 1); if (p) e0(); e0(); }
void f_ktu(int p) { if (g) e1(p); else e2(p, 1); if (p) e0(); e1(p); }
void f_kti(int p) { if (g) e1(p); else e2(p, 1); if (p) e0(); if (g) e1(p); }
void f_ktj(int p) { if (g) e1(p); else e2(p, 1); if (p) e0(); if (g) { e1(p); e1(p); } }
void f_ktk(int p) { if (g) e1(p); else e2(p, 1); if (p) e0(); if (g) e1(p); else e2(p, 1); }
void f_ktt(int p) { if (g) e1(p); else e2(p, 1); if (p) e0(); if (p) e0(); }
void f_ktw(int p) { if (g) e1(p); else e2(p, 1); if (p) e0(); while (g) e1(p); }
void f_kw(int p) { if (g) e1(p); else e2(p, 1); while (g) e1(p); }
void f_kwn(int p) { if (g) e1(p); else e2(p, 1); while (g) e1(p); e0(); }
void f_kwu(int p) { if (g) e1(p); else e2(p, 1); while (g) e1(p); e1(p); }
void f_kwi(int p) { if (g) e1(p); else e2(p, 1); while (g) e1(p); if (g) e1(p); }
void f_kwj(int p) { if (g) e1(p); else e2(p, 1); while (g) e1(p); if (g) { e1(p); e1(p); } }
void f_kwk(int p) { if (g) e1(p); else e2(p, 1); while (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_kwt(int p) { if (g) e1(p); else e2(p, 1); while (g) e1(p); if (p) e0(); }
void f_kww(int p) { if (g) e1(p); else e2(p, 1); while (g) e1(p); while (g) e1(p); }
void f_t(int p) { if (p) e0(); }
void f_tn(int p) { if (p) e0(); e0(); }
void f_tnn(int p) { if (p) e0(); e0(); e0(); }
void f_tnu(int p) { if (p) e0(); e0(); e1(p); }
void f_tni(int p) { if (p) e0(); e0(); if (g) e1(p); }
void f_tnj(int p) { if (p) e0(); e0(); if (g) { e1(p); e1(p); } }
void f_tnk(int p) { if (p) e0(); e0(); if (g) e1(p); else e2(p, 1); }
void f_tnt(int p) { if (p) e0(); e0(); if (p) e0(); }
void f_tnw(int p) { if (p) e0(); e0(); while (g) e1(p); }
void f_tu(int p) { if (p) e0(); e1(p); }
void f_tun(int p) { if (p) e0(); e1(p); e0(); }
void f_tuu(int p) { if (p) e0(); e1(p); e1(p); }
void f_tui(int p) { if (p) e0(); e1(p); if (g) e1(p); }
void f_tuj(int p) { if (p) e0(); e1(p); if (g) { e1(p); e1(p); } }
void f_tuk(int p) { if (p) e0(); e1(p); if (g) e1(p); else e2(p, 1); }
void f_tut(int p) { if (p) e0(); e1(p); if (p) e0(); }
void f_tuw(int p) { if (p) e0(); e1(p); while (g) e1(p); }
void f_ti(int p) { if (p) e0(); if (g) e1(p); }
void f_tin(int p) { if (p) e0(); if (g) e1(p); e0(); }
void f_tiu(int p) { if (p) e0(); if (g) e1(p); e1(p); }
void f_tii(int p) { if (p) e0(); if (g) e1(p); if (g) e1(p); }
void f_tij(int p) { if (p) e0(); if (g) e1(p); if (g) { e1(p); e1(p); } }
void f_tik(int p) { if (p) e0(); if (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_tit(int p) { if (p) e0(); if (g) e1(p); if (p) e0(); }
void f_tiw(int p) { if (p) e0(); if (g) e1(p); while (g) e1(p); }
void f_tj(int p) { if (p) e0(); if (g) { e1(p); e1(p); } }
void f_tjn(int p) { if (p) e0(); if (g) { e1(p); e1(p); } e0(); }
void f_tju(int p) { if (p) e0(); if (g) { e1(p); e1(p); } e1(p); }
void f_tji(int p) { if (p) e0(); if (g) { e1(p); e1(p); } if (g) e1(p); }
void f_tjj(int p) { if (p) e0(); if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } }
void f_tjk(int p) { if (p) e0(); if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); }
void f_tjt(int p) { if (p) e0(); if (g) { e1(p); e1(p); } if (p) e0(); }
void f_tjw(int p) { if (p) e0(); if (g) { e1(p); e1(p); } while (g) e1(p); }
void f_tk(int p) { if (p) e0(); if (g) e1(p); else e2(p, 1); }
void f_tkn(int p) { if (p) e0(); if (g) e1(p); else e2(p, 1); e0(); }
void f_tku(int p) { if (p) e0(); if (g) e1(p); else e2(p, 1); e1(p); }
void f_tki(int p) { if (p) e0(); if (g) e1(p); else e2(p, 1); if (g) e1(p); }
void f_tkj(int p) { if (p) e0(); if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } }
void f_tkk(int p) { if (p) e0(); if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); }
void f_tkt(int p) { if (p) e0(); if (g) e1(p); else e2(p, 1); if (p) e0(); }
void f_tkw(int p) { if (p) e0(); if (g) e1(p); else e2(p, 1); while (g) e1(p); }
void f_tt(int p) { if (p) e0(); if (p) e0(); }
void f_ttn(int p) { if (p) e0(); if (p) e0(); e0(); }
void f_ttu(int p) { if (p) e0(); if (p) e0(); e1(p); }
void f_tti(int p) { if (p) e0(); if (p) e0(); if (g) e1(p); }
void f_ttj(int p) { if (p) e0(); if (p) e0(); if (g) { e1(p); e1(p); } }
void f_ttk(int p) { if (p) e0(); if (p) e0(); if (g) e1(p); else e2(p, 1); }
void f_ttt(int p) { if (p) e0(); if (p) e0(); if (p) e0(); }
void f_ttw(int p) { if (p) e0(); if (p) e0(); while (g) e1(p); }
void f_tw(int p) { if (p) e0(); while (g) e1(p); }
void f_twn(int p) { if (p) e0(); while (g) e1(p); e0(); }
void f_twu(int p) { if (p) e0(); while (g) e1(p); e1(p); }
void f_twi(int p) { if (p) e0(); while (g) e1(p); if (g) e1(p); }
void f_twj(int p) { if (p) e0(); while (g) e1(p); if (g) { e1(p); e1(p); } }
void f_twk(int p) { if (p) e0(); while (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_twt(int p) { if (p) e0(); while (g) e1(p); if (p) e0(); }
void f_tww(int p) { if (p) e0(); while (g) e1(p); while (g) e1(p); }
void f_w(int p) { while (g) e1(p); }
void f_wn(int p) { while (g) e1(p); e0(); }
void f_wnn(int p) { while (g) e1(p); e0(); e0(); }
void f_wnu(int p) { while (g) e1(p); e0(); e1(p); }
void f_wni(int p) { while (g) e1(p); e0(); if (g) e1(p); }
void f_wnj(int p) { while (g) e1(p); e0(); if (g) { e1(p); e1(p); } }
void f_wnk(int p) { while (g) e1(p); e0(); if (g) e1(p); else e2(p, 1); }
void f_wnt(int p) { while (g) e1(p); e0(); if (p) e0(); }
void f_wnw(int p) { while (g) e1(p); e0(); while (g) e1(p); }
void f_wu(int p) { while (g) e1(p); e1(p); }
void f_wun(int p) { while (g) e1(p); e1(p); e0(); }
void f_wuu(int p) { while (g) e1(p); e1(p); e1(p); }
void f_wui(int p) { while (g) e1(p); e1(p); if (g) e1(p); }
void f_wuj(int p) { while (g) e1(p); e1(p); if (g) { e1(p); e1(p); } }
void f_wuk(int p) { while (g) e1(p); e1(p); if (g) e1(p); else e2(p, 1); }
void f_wut(int p) { while (g) e1(p); e1(p); if (p) e0(); }
void f_wuw(int p) { while (g) e1(p); e1(p); while (g) e1(p); }
void f_wi(int p) { while (g) e1(p); if (g) e1(p); }
void f_win(int p) { while (g) e1(p); if (g) e1(p); e0(); }
void f_wiu(int p) { while (g) e1(p); if (g) e1(p); e1(p); }
void f_wii(int p) { while (g) e1(p); if (g) e1(p); if (g) e1(p); }
void f_wij(int p) { while (g) e1(p); if (g) e1(p); if (g) { e1(p); e1(p); } }
void f_wik(int p) { while (g) e1(p); if (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_wit(int p) { while (g) e1(p); if (g) e1(p); if (p) e0(); }
void f_wiw(int p) { while (g) e1(p); if (g) e1(p); while (g) e1(p); }
void f_wj(int p) { while (g) e1(p); if (g) { e1(p); e1(p); } }
void f_wjn(int p) { while (g) e1(p); if (g) { e1(p); e1(p); } e0(); }
void f_wju(int p) { while (g) e1(p); if (g) { e1(p); e1(p); } e1(p); }
void f_wji(int p) { while (g) e1(p); if (g) { e1(p); e1(p); } if (g) e1(p); }
void f_wjj(int p) { while (g) e1(p); if (g) { e1(p); e1(p); } if (g) { e1(p); e1(p); } }
void f_wjk(int p) { while (g) e1(p); if (g) { e1(p); e1(p); } if (g) e1(p); else e2(p, 1); }
void f_wjt(int p) { while (g) e1(p); if (g) { e1(p); e1(p); } if (p) e0(); }
void f_wjw(int p) { while (g) e1(p); if (g) { e1(p); e1(p); } while (g) e1(p); }
void f_wk(int p) { while (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_wkn(int p) { while (g) e1(p); if (g) e1(p); else e2(p, 1); e0(); }
void f_wku(int p) { while (g) e1(p); if (g) e1(p); else e2(p, 1); e1(p); }
void f_wki(int p) { while (g) e1(p); if (g) e1(p); else e2(p, 1); if (g) e1(p); }
void f_wkj(int p) { while (g) e1(p); if (g) e1(p); else e2(p, 1); if (g) { e1(p); e1(p); } }
void f_wkk(int p) { while (g) e1(p); if (g) e1(p); else e2(p, 1); if (g) e1(p); else e2(p, 1); }
void f_wkt(int p) { while (g) e1(p); if (g) e1(p); else e2(p, 1); if (p) e0(); }
void f_wkw(int p) { while (g) e1(p); if (g) e1(p); else e2(p, 1); while (g) e1(p); }
void f_wt(int p) { while (g) e1(p); if (p) e0(); }
void f_wtn(int p) { while (g) e1(p); if (p) e0(); e0(); }
void f_wtu(int p) { while (g) e1(p); if (p) e0(); e1(p); }
void f_wti(int p) { while (g) e1(p); if (p) e0(); if (g) e1(p); }
void f_wtj(int p) { while (g) e1(p); if (p) e0(); if (g) { e1(p); e1(p); } }
void f_wtk(int p) { while (g) e1(p); if (p) e0(); if (g) e1(p); else e2(p, 1); }
void f_wtt(int p) { while (g) e1(p); if (p) e0(); if (p) e0(); }
void f_wtw(int p) { while (g) e1(p); if (p) e0(); while (g) e1(p); }
void f_ww(int p) { while (g) e1(p); while (g) e1(p); }
void f_wwn(int p) { while (g) e1(p); while (g) e1(p); e0(); }
void f_wwu(int p) { while (g) e1(p); while (g) e1(p); e1(p); }
void f_wwi(int p) { while (g) e1(p); while (g) e1(p); if (g) e1(p); }
void f_wwj(int p) { while (g) e1(p); while (g) e1(p); if (g) { e1(p); e1(p); } }
void f_wwk(int p) { while (g) e1(p); while (g) e1(p); if (g) e1(p); else e2(p, 1); }
void f_wwt(int p) { while (g) e1(p); while (g) e1(p); if (p) e0(); }
void f_www(int p) { while (g) e1(p); while (g) e1(p); while (g) e1(p); }
