/* switches: /AM /G2s /Oxs; /AM /G2sw /Ox; /AM /G2s /Ox */
extern int h(int); extern int g; extern unsigned u; extern char c; extern unsigned char b;
int r1(int x) { switch (x) { case 1: case 2: case 3: return 11; } return 7; }
void v1(int x) { switch (x) { case 1: case 2: case 3: g = 11; break; } h(g); }
int r2(int x) { switch (x) { case 0: case 1: case 2: case 3: return 11; } return 7; }
void v2(int x) { switch (x) { case 0: case 1: case 2: case 3: g = 11; break; } h(g); }
int r3(int x) { switch (x) { case 1: case 2: case 3: return 11; case 5: return 14; } return 7; }
void v3(int x) { switch (x) { case 1: case 2: case 3: g = 11; break; case 5: g = 14; break; } h(g); }
int r4(int x) { switch (x) { case 48: case 49: case 50: case 51: case 52: case 53: case 54: case 55: case 56: case 57: return 11; case 65: case 66: case 67: case 68: case 69: case 70: return 14; case 97: case 98: case 99: case 100: case 101: case 102: return 17; } return 7; }
void v4(int x) { switch (x) { case 48: case 49: case 50: case 51: case 52: case 53: case 54: case 55: case 56: case 57: g = 11; break; case 65: case 66: case 67: case 68: case 69: case 70: g = 14; break; case 97: case 98: case 99: case 100: case 101: case 102: g = 17; break; } h(g); }
int r5(int x) { switch (x) { case 1: case 2: return 11; case 3: case 4: return 14; } return 7; }
void v5(int x) { switch (x) { case 1: case 2: g = 11; break; case 3: case 4: g = 14; break; } h(g); }
int r6(int x) { switch (x) { case 1: case 2: return 11; case 4: case 5: return 14; case 7: case 8: return 17; case 10: case 11: return 20; } return 7; }
void v6(int x) { switch (x) { case 1: case 2: g = 11; break; case 4: case 5: g = 14; break; case 7: case 8: g = 17; break; case 10: case 11: g = 20; break; } h(g); }
int r7(int x) { switch (x) { case 1: case 2: return 11; case 4: case 5: return 14; case 7: case 8: return 17; case 10: case 11: return 20; case 13: case 14: return 23; } return 7; }
void v7(int x) { switch (x) { case 1: case 2: g = 11; break; case 4: case 5: g = 14; break; case 7: case 8: g = 17; break; case 10: case 11: g = 20; break; case 13: case 14: g = 23; break; } h(g); }
int r8(int x) { switch (x) { case 1: case 3: return 11; case 2: case 4: return 14; } return 7; }
void v8(int x) { switch (x) { case 1: case 3: g = 11; break; case 2: case 4: g = 14; break; } h(g); }
int r9(int x) { switch (x) { case 1: case 2: return 11; case 30: case 40: return 14; case 41: case 50: return 17; case 60: return 20; } return 7; }
void v9(int x) { switch (x) { case 1: case 2: g = 11; break; case 30: case 40: g = 14; break; case 41: case 50: g = 17; break; case 60: g = 20; break; } h(g); }
int r10(int x) { switch (x) { case 1: case 2: case 3: return 11; case 10: case 11: case 12: return 14; case 20: case 21: case 22: return 17; case 30: case 31: case 32: return 20; } return 7; }
void v10(int x) { switch (x) { case 1: case 2: case 3: g = 11; break; case 10: case 11: case 12: g = 14; break; case 20: case 21: case 22: g = 17; break; case 30: case 31: case 32: g = 20; break; } h(g); }
int r11(int x) { switch (x) { case 10: return 11; case 20: return 14; case 30: return 17; case 40: return 20; case 50: return 23; case 60: return 26; case 70: return 29; case 80: return 32; } return 7; }
void v11(int x) { switch (x) { case 10: g = 11; break; case 20: g = 14; break; case 30: g = 17; break; case 40: g = 20; break; case 50: g = 23; break; case 60: g = 26; break; case 70: g = 29; break; case 80: g = 32; break; } h(g); }
int r12(int x) { switch (x) { case 5: return 11; case 10: return 14; case 15: return 17; case 20: return 20; case 25: return 23; case 30: return 26; case 35: return 29; case 40: return 32; case 45: return 35; case 50: return 38; case 55: return 41; case 60: return 44; } return 7; }
void v12(int x) { switch (x) { case 5: g = 11; break; case 10: g = 14; break; case 15: g = 17; break; case 20: g = 20; break; case 25: g = 23; break; case 30: g = 26; break; case 35: g = 29; break; case 40: g = 32; break; case 45: g = 35; break; case 50: g = 38; break; case 55: g = 41; break; case 60: g = 44; break; } h(g); }
int r13(int x) { switch (x) { case 8: return 11; case 16: return 14; case 24: return 17; case 32: return 20; case 40: return 23; case 48: return 26; case 56: return 29; case 64: return 32; } return 7; }
void v13(int x) { switch (x) { case 8: g = 11; break; case 16: g = 14; break; case 24: g = 17; break; case 32: g = 20; break; case 40: g = 23; break; case 48: g = 26; break; case 56: g = 29; break; case 64: g = 32; break; } h(g); }
int r14(int x) { switch (x) { case 16: return 11; case 32: return 14; case 48: return 17; case 64: return 20; case 80: return 23; case 96: return 26; case 112: return 29; case 128: return 32; case 144: return 35; case 160: return 38; case 3: return 41; } return 7; }
void v14(int x) { switch (x) { case 16: g = 11; break; case 32: g = 14; break; case 48: g = 17; break; case 64: g = 20; break; case 80: g = 23; break; case 96: g = 26; break; case 112: g = 29; break; case 128: g = 32; break; case 144: g = 35; break; case 160: g = 38; break; case 3: g = 41; break; } h(g); }
int r15(int x) { switch (x) { case 4: return 11; case 8: return 14; case 12: return 17; case 16: return 20; case 20: return 23; case 24: return 26; case 28: return 29; case 32: return 32; case 36: return 35; case 40: return 38; case 101: return 41; case 103: return 44; } return 7; }
void v15(int x) { switch (x) { case 4: g = 11; break; case 8: g = 14; break; case 12: g = 17; break; case 16: g = 20; break; case 20: g = 23; break; case 24: g = 26; break; case 28: g = 29; break; case 32: g = 32; break; case 36: g = 35; break; case 40: g = 38; break; case 101: g = 41; break; case 103: g = 44; break; } h(g); }
int r16(int x) { switch (x) { case 256: return 11; case 512: return 14; case 768: return 17; case 1024: return 20; case 1280: return 23; case 1536: return 26; case 1792: return 29; case 2048: return 32; } return 7; }
void v16(int x) { switch (x) { case 256: g = 11; break; case 512: g = 14; break; case 768: g = 17; break; case 1024: g = 20; break; case 1280: g = 23; break; case 1536: g = 26; break; case 1792: g = 29; break; case 2048: g = 32; break; } h(g); }
int r17(int x) { switch (x) { case 3: return 11; case 6: return 14; case 9: return 17; case 12: return 20; case 15: return 23; case 18: return 26; } return 7; }
void v17(int x) { switch (x) { case 3: g = 11; break; case 6: g = 14; break; case 9: g = 17; break; case 12: g = 20; break; case 15: g = 23; break; case 18: g = 26; break; } h(g); }
int r18(int x) { switch (x) { case 0: return 11; case 2: return 14; case 4: return 17; case 6: return 20; case 8: return 23; case 10: return 26; case 12: return 29; case 14: return 32; } return 7; }
void v18(int x) { switch (x) { case 0: g = 11; break; case 2: g = 14; break; case 4: g = 17; break; case 6: g = 20; break; case 8: g = 23; break; case 10: g = 26; break; case 12: g = 29; break; case 14: g = 32; break; } h(g); }
int r19(unsigned x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; } return 7; }
void v19(unsigned x) { switch (x) { case 1: g = 11; break; case 2: g = 14; break; case 3: g = 17; break; } h(g); }
int r20(unsigned x) { switch (x) { case 5: return 11; case 90: return 14; case 200: return 17; } return 7; }
void v20(unsigned x) { switch (x) { case 5: g = 11; break; case 90: g = 14; break; case 200: g = 17; break; } h(g); }
int r21(unsigned x) { switch (x) { case 5: return 11; case 90: return 14; case 300: return 17; } return 7; }
void v21(unsigned x) { switch (x) { case 5: g = 11; break; case 90: g = 14; break; case 300: g = 17; break; } h(g); }
int r22(unsigned x) { switch (x) { case 1: return 11; case 40000: return 14; case 65535: return 17; } return 7; }
void v22(unsigned x) { switch (x) { case 1: g = 11; break; case 40000: g = 14; break; case 65535: g = 17; break; } h(g); }
int r23(int x) { switch (x) { case 5: return 11; case 90: return 14; case 200: return 17; } return 7; }
void v23(int x) { switch (x) { case 5: g = 11; break; case 90: g = 14; break; case 200: g = 17; break; } h(g); }
int r24(unsigned char x) { switch (x) { case 5: return 11; case 90: return 14; case 200: return 17; } return 7; }
void v24(unsigned char x) { switch (x) { case 5: g = 11; break; case 90: g = 14; break; case 200: g = 17; break; } h(g); }
int r25(char x) { switch (x) { case 65: return 11; case 66: return 14; case 90: return 17; } return 7; }
void v25(char x) { switch (x) { case 65: g = 11; break; case 66: g = 14; break; case 90: g = 17; break; } h(g); }
int r26(char x) { switch (x) { case 65: return 11; case 66: return 14; case 67: return 17; case 68: return 20; case 69: return 23; case 70: return 26; } return 7; }
void v26(char x) { switch (x) { case 65: g = 11; break; case 66: g = 14; break; case 67: g = 17; break; case 68: g = 20; break; case 69: g = 23; break; case 70: g = 26; break; } h(g); }
int r27(unsigned char x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; } return 7; }
void v27(unsigned char x) { switch (x) { case 1: g = 11; break; case 2: g = 14; break; case 3: g = 17; break; } h(g); }
int r28(int x) { switch (x) { case -1: return 11; case 0: return 14; } return 7; }
void v28(int x) { switch (x) { case -1: g = 11; break; case 0: g = 14; break; } h(g); }
int r29(int x) { switch (x) { case -2: return 11; case -1: return 14; case 3: return 17; } return 7; }
void v29(int x) { switch (x) { case -2: g = 11; break; case -1: g = 14; break; case 3: g = 17; break; } h(g); }
int r30(int x) { switch (x) { case -20: return 11; case -10: return 14; case 3: return 17; case 40: return 20; } return 7; }
void v30(int x) { switch (x) { case -20: g = 11; break; case -10: g = 14; break; case 3: g = 17; break; case 40: g = 20; break; } h(g); }
int r31(int x) { switch (x) { case -5: return 11; case -4: return 14; case -3: return 17; case -2: return 20; case -1: return 23; case 0: return 26; case 1: return 29; case 7: return 32; } return 7; }
void v31(int x) { switch (x) { case -5: g = 11; break; case -4: g = 14; break; case -3: g = 17; break; case -2: g = 20; break; case -1: g = 23; break; case 0: g = 26; break; case 1: g = 29; break; case 7: g = 32; break; } h(g); }
int r32(int x) { switch (x) { case 1: return 11; case 2: return 14; case 4: return 17; case 5: return 20; } return 7; }
void v32(int x) { switch (x) { case 1: g = 11; break; case 2: g = 14; break; case 4: g = 17; break; case 5: g = 20; break; } h(g); }
int r33(int x) { switch (x) { case 1: return 11; case 2: return 14; case 4: return 17; case 5: return 20; case 6: return 23; } return 7; }
void v33(int x) { switch (x) { case 1: g = 11; break; case 2: g = 14; break; case 4: g = 17; break; case 5: g = 20; break; case 6: g = 23; break; } h(g); }
int r34(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; case 5: return 20; case 6: return 23; case 7: return 26; } return 7; }
void v34(int x) { switch (x) { case 1: g = 11; break; case 2: g = 14; break; case 3: g = 17; break; case 5: g = 20; break; case 6: g = 23; break; case 7: g = 26; break; } h(g); }
int r35(int x) { switch (x) { case 1: return 11; case 4: return 14; case 9: return 17; case 16: return 20; case 25: return 23; case 36: return 26; case 49: return 29; } return 7; }
void v35(int x) { switch (x) { case 1: g = 11; break; case 4: g = 14; break; case 9: g = 17; break; case 16: g = 20; break; case 25: g = 23; break; case 36: g = 26; break; case 49: g = 29; break; } h(g); }
int r36(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; case 4: return 20; case 5: return 23; case 6: return 26; case 100: return 29; case 101: return 32; case 102: return 35; case 103: return 38; case 104: return 41; case 105: return 44; case 106: return 47; case 107: return 50; } return 7; }
void v36(int x) { switch (x) { case 1: g = 11; break; case 2: g = 14; break; case 3: g = 17; break; case 4: g = 20; break; case 5: g = 23; break; case 6: g = 26; break; case 100: g = 29; break; case 101: g = 32; break; case 102: g = 35; break; case 103: g = 38; break; case 104: g = 41; break; case 105: g = 44; break; case 106: g = 47; break; case 107: g = 50; break; } h(g); }
int r37(int x) { switch (x) { case 1: return 11; case 2: return 14; case 3: return 17; case 4: return 20; case 5: return 23; case 6: return 26; case 7: return 29; case 8: return 32; case 200: return 35; case 300: return 38; case 400: return 41; } return 7; }
void v37(int x) { switch (x) { case 1: g = 11; break; case 2: g = 14; break; case 3: g = 17; break; case 4: g = 20; break; case 5: g = 23; break; case 6: g = 26; break; case 7: g = 29; break; case 8: g = 32; break; case 200: g = 35; break; case 300: g = 38; break; case 400: g = 41; break; } h(g); }
int r38(int x) { switch (x) { case 272: return 11; case 273: return 14; case 274: return 17; case 275: return 20; case 1: return 23; case 2: return 26; case 15: return 29; case 16: return 32; case 5: return 35; } return 7; }
void v38(int x) { switch (x) { case 272: g = 11; break; case 273: g = 14; break; case 274: g = 17; break; case 275: g = 20; break; case 1: g = 23; break; case 2: g = 26; break; case 15: g = 29; break; case 16: g = 32; break; case 5: g = 35; break; } h(g); }
int r39(int x) { switch (x) { case 1: return 11; case 2: case 3: return 14; case 4: return 17; case 5: case 6: return 20; } return 7; }
void v39(int x) { switch (x) { case 1: g = 11; break; case 2: case 3: g = 14; break; case 4: g = 17; break; case 5: case 6: g = 20; break; } h(g); }
int r40(int x) { switch (x) { case 1: return 11; case 2: case 3: return 14; case 4: return 17; case 5: return 20; case 6: return 23; } return 7; }
void v40(int x) { switch (x) { case 1: g = 11; break; case 2: case 3: g = 14; break; case 4: g = 17; break; case 5: g = 20; break; case 6: g = 23; break; } h(g); }
int w1(int x) { int r = 1; switch (x) { case 1: r = 2; case 2: r += 3; break; case 3: r = 9; } return r; }
int w2(int x) { while (x) { switch (x) { case 1: h(1); continue; case 9: h(2); break; case 4: return 3; } x = h(x); } return 5; }
int w3(int x, int y) { switch (x) { case 3: if (y) return 4; break; case 1: h(y); break; case 2: h(1); return 2; default: y = 7; } return y; }
int w4(int x) { switch (x) { default: return 1; case 3: return 2; case 1: return 3; } }
int w5(int x) { switch (h(x)) { case 3: h(2); break; default: h(5); break; case 1: h(3); } return g; }
void w6(int x) { switch (g) { case 0: h(x); break; case 1: h(2); break; case 2: h(3); break; case 3: break; } }
int w7(int x, int y) { switch (x) { case 1: switch (y) { case 1: return 1; case 2: return 2; } break; case 2: return 3; } return 4; }
void w8(int x) { switch (x) { case 1: case 2: case 3: default: h(1); } h(2); }
int w9(int x) { switch (x & 3) { case 0: return 5; case 1: return 6; case 2: return 7; case 3: return 8; } return 0; }
