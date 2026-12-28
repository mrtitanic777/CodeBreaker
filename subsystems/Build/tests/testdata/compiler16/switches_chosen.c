/* switches: /AM /G2s /Oxs; /AM /G2sw /Ox */
extern int h(int); extern int g; extern unsigned u; extern char c; extern unsigned char b; extern long l;
void s_a(int x) { switch (x) { case 1: g = 10; break; } }
void d_a(int x) { switch (x) { case 1: h(10); break; default: h(9); } }
int r_a(int x) { switch (x) { case 1: return 11; } return 7; }
void s_b(int x) { switch (x) { case 0: g = 10; break; } }
void d_b(int x) { switch (x) { case 0: h(10); break; default: h(9); } }
int r_b(int x) { switch (x) { case 0: return 11; } return 7; }
void s_c(int x) { switch (x) { case -1: g = 10; break; } }
void d_c(int x) { switch (x) { case -1: h(10); break; default: h(9); } }
int r_c(int x) { switch (x) { case -1: return 11; } return 7; }
void s_d(int x) { switch (x) { case 5: g = 10; break; } }
void d_d(int x) { switch (x) { case 5: h(10); break; default: h(9); } }
int r_d(int x) { switch (x) { case 5: return 11; } return 7; }
void s_e(int x) { switch (x) { case 1: g = 10; break; case 2: g = 11; break; } }
void d_e(int x) { switch (x) { case 1: h(10); break; case 2: h(11); break; default: h(9); } }
int r_e(int x) { switch (x) { case 1: return 11; case 2: return 14; } return 7; }
void s_f(int x) { switch (x) { case 0: g = 10; break; case 1: g = 11; break; } }
void d_f(int x) { switch (x) { case 0: h(10); break; case 1: h(11); break; default: h(9); } }
int r_f(int x) { switch (x) { case 0: return 11; case 1: return 14; } return 7; }
void s_g(int x) { switch (x) { case 0: g = 10; break; case 2: g = 11; break; } }
void d_g(int x) { switch (x) { case 0: h(10); break; case 2: h(11); break; default: h(9); } }
int r_g(int x) { switch (x) { case 0: return 11; case 2: return 14; } return 7; }
void s_h(int x) { switch (x) { case 5: g = 10; break; case 9: g = 11; break; } }
void d_h(int x) { switch (x) { case 5: h(10); break; case 9: h(11); break; default: h(9); } }
int r_h(int x) { switch (x) { case 5: return 11; case 9: return 14; } return 7; }
void s_i(int x) { switch (x) { case 2: g = 10; break; case 1: g = 11; break; } }
void d_i(int x) { switch (x) { case 2: h(10); break; case 1: h(11); break; default: h(9); } }
int r_i(int x) { switch (x) { case 2: return 11; case 1: return 14; } return 7; }
void s_j(int x) { switch (x) { case 1: g = 10; break; case 2: g = 11; break; case 3: g = 12; break; } }
void d_j(int x) { switch (x) { case 1: h(10); break; case 2: h(11); break; case 3: h(12); break; default: h(9); } }
int r_j(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; } return 7; }
void s_k(int x) { switch (x) { case 0: g = 10; break; case 1: g = 11; break; case 2: g = 12; break; } }
void d_k(int x) { switch (x) { case 0: h(10); break; case 1: h(11); break; case 2: h(12); break; default: h(9); } }
int r_k(int x) { switch (x) { case 0: return 11; case 1: return 14; case 2: return 17; } return 7; }
void s_l(int x) { switch (x) { case 5: g = 10; break; case 9: g = 11; break; case 20: g = 12; break; } }
void d_l(int x) { switch (x) { case 5: h(10); break; case 9: h(11); break; case 20: h(12); break; default: h(9); } }
int r_l(int x) { switch (x) { case 5: return 11; case 9: return 14; case 20: return 17; } return 7; }
void s_m(int x) { switch (x) { case 3: g = 10; break; case 1: g = 11; break; case 2: g = 12; break; } }
void d_m(int x) { switch (x) { case 3: h(10); break; case 1: h(11); break; case 2: h(12); break; default: h(9); } }
int r_m(int x) { switch (x) { case 3: return 11; case 1: return 14; case 2: return 17; } return 7; }
void s_n(int x) { switch (x) { case -1: g = 10; break; case 0: g = 11; break; case 1: g = 12; break; } }
void d_n(int x) { switch (x) { case -1: h(10); break; case 0: h(11); break; case 1: h(12); break; default: h(9); } }
int r_n(int x) { switch (x) { case -1: return 11; case 0: return 14; case 1: return 17; } return 7; }
void s_o(int x) { switch (x) { case 1: g = 10; break; case 2: g = 11; break; case 3: g = 12; break; case 4: g = 13; break; } }
void d_o(int x) { switch (x) { case 1: h(10); break; case 2: h(11); break; case 3: h(12); break; case 4: h(13); break; default: h(9); } }
int r_o(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; case 4: return 20; } return 7; }
void s_p(int x) { switch (x) { case 0: g = 10; break; case 1: g = 11; break; case 2: g = 12; break; case 3: g = 13; break; } }
void d_p(int x) { switch (x) { case 0: h(10); break; case 1: h(11); break; case 2: h(12); break; case 3: h(13); break; default: h(9); } }
int r_p(int x) { switch (x) { case 0: return 11; case 1: return 14; case 2: return 17; case 3: return 20; } return 7; }
void s_q(int x) { switch (x) { case 1: g = 10; break; case 3: g = 11; break; case 5: g = 12; break; case 7: g = 13; break; } }
void d_q(int x) { switch (x) { case 1: h(10); break; case 3: h(11); break; case 5: h(12); break; case 7: h(13); break; default: h(9); } }
int r_q(int x) { switch (x) { case 1: return 11; case 3: return 14; case 5: return 17; case 7: return 20; } return 7; }
void s_r(int x) { switch (x) { case 10: g = 10; break; case 20: g = 11; break; case 30: g = 12; break; case 40: g = 13; break; } }
void d_r(int x) { switch (x) { case 10: h(10); break; case 20: h(11); break; case 30: h(12); break; case 40: h(13); break; default: h(9); } }
int r_r(int x) { switch (x) { case 10: return 11; case 20: return 14; case 30: return 17; case 40: return 20; } return 7; }
void s_s(int x) { switch (x) { case 1: g = 10; break; case 2: g = 11; break; case 3: g = 12; break; case 4: g = 13; break; case 5: g = 14; break; } }
void d_s(int x) { switch (x) { case 1: h(10); break; case 2: h(11); break; case 3: h(12); break; case 4: h(13); break; case 5: h(14); break; default: h(9); } }
int r_s(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; case 4: return 20; case 5: return 23; } return 7; }
void s_t(int x) { switch (x) { case 0: g = 10; break; case 1: g = 11; break; case 2: g = 12; break; case 3: g = 13; break; case 4: g = 14; break; } }
void d_t(int x) { switch (x) { case 0: h(10); break; case 1: h(11); break; case 2: h(12); break; case 3: h(13); break; case 4: h(14); break; default: h(9); } }
int r_t(int x) { switch (x) { case 0: return 11; case 1: return 14; case 2: return 17; case 3: return 20; case 4: return 23; } return 7; }
void s_u(int x) { switch (x) { case 1: g = 10; break; case 2: g = 11; break; case 3: g = 12; break; case 4: g = 13; break; case 5: g = 14; break; case 6: g = 15; break; } }
void d_u(int x) { switch (x) { case 1: h(10); break; case 2: h(11); break; case 3: h(12); break; case 4: h(13); break; case 5: h(14); break; case 6: h(15); break; default: h(9); } }
int r_u(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; case 4: return 20; case 5: return 23; case 6: return 26; } return 7; }
void s_v(int x) { switch (x) { case 1: g = 10; break; case 3: g = 11; break; case 5: g = 12; break; case 7: g = 13; break; case 9: g = 14; break; case 11: g = 15; break; } }
void d_v(int x) { switch (x) { case 1: h(10); break; case 3: h(11); break; case 5: h(12); break; case 7: h(13); break; case 9: h(14); break; case 11: h(15); break; default: h(9); } }
int r_v(int x) { switch (x) { case 1: return 11; case 3: return 14; case 5: return 17; case 7: return 20; case 9: return 23; case 11: return 26; } return 7; }
void s_w(int x) { switch (x) { case 1: g = 10; break; case 5: g = 11; break; case 9: g = 12; break; case 13: g = 13; break; case 17: g = 14; break; case 21: g = 15; break; } }
void d_w(int x) { switch (x) { case 1: h(10); break; case 5: h(11); break; case 9: h(12); break; case 13: h(13); break; case 17: h(14); break; case 21: h(15); break; default: h(9); } }
int r_w(int x) { switch (x) { case 1: return 11; case 5: return 14; case 9: return 17; case 13: return 20; case 17: return 23; case 21: return 26; } return 7; }
void s_x(int x) { switch (x) { case 1: g = 10; break; case 2: g = 11; break; case 3: g = 12; break; case 4: g = 13; break; case 5: g = 14; break; case 60: g = 15; break; } }
void d_x(int x) { switch (x) { case 1: h(10); break; case 2: h(11); break; case 3: h(12); break; case 4: h(13); break; case 5: h(14); break; case 60: h(15); break; default: h(9); } }
int r_x(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; case 4: return 20; case 5: return 23; case 60: return 26; } return 7; }
void s_y(int x) { switch (x) { case 1: g = 10; break; case 2: g = 11; break; case 3: g = 12; break; case 4: g = 13; break; case 5: g = 14; break; case 6: g = 15; break; case 7: g = 16; break; case 8: g = 17; break; } }
void d_y(int x) { switch (x) { case 1: h(10); break; case 2: h(11); break; case 3: h(12); break; case 4: h(13); break; case 5: h(14); break; case 6: h(15); break; case 7: h(16); break; case 8: h(17); break; default: h(9); } }
int r_y(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; case 4: return 20; case 5: return 23; case 6: return 26; case 7: return 29; case 8: return 32; } return 7; }
void s_z(int x) { switch (x) { case 1: g = 10; break; case 2: g = 11; break; case 3: g = 12; break; case 4: g = 13; break; case 5: g = 14; break; case 6: g = 15; break; case 7: g = 16; break; case 100: g = 17; break; } }
void d_z(int x) { switch (x) { case 1: h(10); break; case 2: h(11); break; case 3: h(12); break; case 4: h(13); break; case 5: h(14); break; case 6: h(15); break; case 7: h(16); break; case 100: h(17); break; default: h(9); } }
int r_z(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; case 4: return 20; case 5: return 23; case 6: return 26; case 7: return 29; case 100: return 32; } return 7; }
void s_A(int x) { switch (x) { case 1: g = 10; break; case 2: g = 11; break; case 3: g = 12; break; case 50: g = 13; break; case 51: g = 14; break; case 52: g = 15; break; } }
void d_A(int x) { switch (x) { case 1: h(10); break; case 2: h(11); break; case 3: h(12); break; case 50: h(13); break; case 51: h(14); break; case 52: h(15); break; default: h(9); } }
int r_A(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; case 50: return 20; case 51: return 23; case 52: return 26; } return 7; }
void s_B(int x) { switch (x) { case 1: g = 10; break; case 2: g = 11; break; case 3: g = 12; break; case 4: g = 13; break; case 5: g = 14; break; case 6: g = 15; break; case 50: g = 16; break; case 51: g = 17; break; case 52: g = 18; break; case 53: g = 19; break; case 54: g = 20; break; case 55: g = 21; break; } }
void d_B(int x) { switch (x) { case 1: h(10); break; case 2: h(11); break; case 3: h(12); break; case 4: h(13); break; case 5: h(14); break; case 6: h(15); break; case 50: h(16); break; case 51: h(17); break; case 52: h(18); break; case 53: h(19); break; case 54: h(20); break; case 55: h(21); break; default: h(9); } }
int r_B(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; case 4: return 20; case 5: return 23; case 6: return 26; case 50: return 29; case 51: return 32; case 52: return 35; case 53: return 38; case 54: return 41; case 55: return 44; } return 7; }
void s_C(int x) { switch (x) { case 256: g = 10; break; case 512: g = 11; break; case 513: g = 12; break; case 514: g = 13; break; } }
void d_C(int x) { switch (x) { case 256: h(10); break; case 512: h(11); break; case 513: h(12); break; case 514: h(13); break; default: h(9); } }
int r_C(int x) { switch (x) { case 256: return 11; case 512: return 14; case 513: return 17; case 514: return 20; } return 7; }
void s_D(int x) { switch (x) { case 273: g = 10; break; case 274: g = 11; break; case 513: g = 12; break; case 256: g = 13; break; case 15: g = 14; break; case 2: g = 15; break; case 5: g = 16; break; case 514: g = 17; break; } }
void d_D(int x) { switch (x) { case 273: h(10); break; case 274: h(11); break; case 513: h(12); break; case 256: h(13); break; case 15: h(14); break; case 2: h(15); break; case 5: h(16); break; case 514: h(17); break; default: h(9); } }
int r_D(int x) { switch (x) { case 273: return 11; case 274: return 14; case 513: return 17; case 256: return 20; case 15: return 23; case 2: return 26; case 5: return 29; case 514: return 32; } return 7; }
void s_E(int x) { switch (x) { case -3: g = 10; break; case -2: g = 11; break; case -1: g = 12; break; case 0: g = 13; break; case 1: g = 14; break; case 2: g = 15; break; } }
void d_E(int x) { switch (x) { case -3: h(10); break; case -2: h(11); break; case -1: h(12); break; case 0: h(13); break; case 1: h(14); break; case 2: h(15); break; default: h(9); } }
int r_E(int x) { switch (x) { case -3: return 11; case -2: return 14; case -1: return 17; case 0: return 20; case 1: return 23; case 2: return 26; } return 7; }
void s_F(int x) { switch (x) { case 32767: g = 10; break; case -32768: g = 11; break; } }
void d_F(int x) { switch (x) { case 32767: h(10); break; case -32768: h(11); break; default: h(9); } }
int r_F(int x) { switch (x) { case 32767: return 11; case -32768: return 14; } return 7; }
void s_G(int x) { switch (x) { case 1: g = 10; break; case 2: g = 11; break; case 4: g = 12; break; case 5: g = 13; break; case 7: g = 14; break; case 8: g = 15; break; case 10: g = 16; break; case 11: g = 17; break; case 13: g = 18; break; case 14: g = 19; break; case 16: g = 20; break; case 17: g = 21; break; } }
void d_G(int x) { switch (x) { case 1: h(10); break; case 2: h(11); break; case 4: h(12); break; case 5: h(13); break; case 7: h(14); break; case 8: h(15); break; case 10: h(16); break; case 11: h(17); break; case 13: h(18); break; case 14: h(19); break; case 16: h(20); break; case 17: h(21); break; default: h(9); } }
int r_G(int x) { switch (x) { case 1: return 11; case 2: return 14; case 4: return 17; case 5: return 20; case 7: return 23; case 8: return 26; case 10: return 29; case 11: return 32; case 13: return 35; case 14: return 38; case 16: return 41; case 17: return 44; } return 7; }
void s_H(int x) { switch (x) { case 1: g = 10; break; case 4: g = 11; break; case 7: g = 12; break; case 10: g = 13; break; case 13: g = 14; break; case 16: g = 15; break; case 19: g = 16; break; case 22: g = 17; break; } }
void d_H(int x) { switch (x) { case 1: h(10); break; case 4: h(11); break; case 7: h(12); break; case 10: h(13); break; case 13: h(14); break; case 16: h(15); break; case 19: h(16); break; case 22: h(17); break; default: h(9); } }
int r_H(int x) { switch (x) { case 1: return 11; case 4: return 14; case 7: return 17; case 10: return 20; case 13: return 23; case 16: return 26; case 19: return 29; case 22: return 32; } return 7; }
void s_I(int x) { switch (x) { case 100: g = 10; break; case 101: g = 11; break; case 102: g = 12; break; case 103: g = 13; break; case 104: g = 14; break; case 105: g = 15; break; } }
void d_I(int x) { switch (x) { case 100: h(10); break; case 101: h(11); break; case 102: h(12); break; case 103: h(13); break; case 104: h(14); break; case 105: h(15); break; default: h(9); } }
int r_I(int x) { switch (x) { case 100: return 11; case 101: return 14; case 102: return 17; case 103: return 20; case 104: return 23; case 105: return 26; } return 7; }
