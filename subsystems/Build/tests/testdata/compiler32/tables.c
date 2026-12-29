/* switches: /O1 /Gz; /O2 /Gz */
int __stdcall one(int); extern int g; extern unsigned char gb;
void d4(int a) { switch (a) {
case 0: one(1); break;
case 1: one(4); break;
case 2: one(7); break;
case 3: one(10); break;
} }
int d4r(int a) { switch (a) {
case 0: return 3;
case 1: return 10;
case 2: return 17;
case 3: return 24;
default: return 99; } }
void d5(int a) { switch (a) {
case 1: one(1); break;
case 2: one(4); break;
case 3: one(7); break;
case 4: one(10); break;
case 5: one(13); break;
} }
int d5r(int a) { switch (a) {
case 1: return 3;
case 2: return 10;
case 3: return 17;
case 4: return 24;
case 5: return 31;
default: return 99; } }
void d8(int a) { switch (a) {
case 0: one(1); break;
case 1: one(4); break;
case 2: one(7); break;
case 3: one(10); break;
case 4: one(13); break;
case 5: one(16); break;
case 6: one(19); break;
case 7: one(22); break;
} }
int d8r(int a) { switch (a) {
case 0: return 3;
case 1: return 10;
case 2: return 17;
case 3: return 24;
case 4: return 31;
case 5: return 38;
case 6: return 45;
case 7: return 52;
default: return 99; } }
void e8(int a) { switch (a) {
case 3: one(1); break;
case 4: one(4); break;
case 5: one(7); break;
case 6: one(10); break;
case 7: one(13); break;
case 8: one(16); break;
case 9: one(19); break;
case 10: one(22); break;
} }
int e8r(int a) { switch (a) {
case 3: return 3;
case 4: return 10;
case 5: return 17;
case 6: return 24;
case 7: return 31;
case 8: return 38;
case 9: return 45;
case 10: return 52;
default: return 99; } }
void f8(int a) { switch (a) {
case 0: one(1); break;
case 2: one(4); break;
case 4: one(7); break;
case 6: one(10); break;
case 8: one(13); break;
case 10: one(16); break;
case 12: one(19); break;
case 14: one(22); break;
} }
int f8r(int a) { switch (a) {
case 0: return 3;
case 2: return 10;
case 4: return 17;
case 6: return 24;
case 8: return 31;
case 10: return 38;
case 12: return 45;
case 14: return 52;
default: return 99; } }
void g8(int a) { switch (a) {
case 0: one(1); break;
case 3: one(4); break;
case 6: one(7); break;
case 9: one(10); break;
case 12: one(13); break;
case 15: one(16); break;
case 18: one(19); break;
case 21: one(22); break;
} }
int g8r(int a) { switch (a) {
case 0: return 3;
case 3: return 10;
case 6: return 17;
case 9: return 24;
case 12: return 31;
case 15: return 38;
case 18: return 45;
case 21: return 52;
default: return 99; } }
void h8(int a) { switch (a) {
case 0: one(1); break;
case 4: one(4); break;
case 8: one(7); break;
case 12: one(10); break;
case 16: one(13); break;
case 20: one(16); break;
case 24: one(19); break;
case 28: one(22); break;
} }
int h8r(int a) { switch (a) {
case 0: return 3;
case 4: return 10;
case 8: return 17;
case 12: return 24;
case 16: return 31;
case 20: return 38;
case 24: return 45;
case 28: return 52;
default: return 99; } }
void i8(int a) { switch (a) {
case 0: one(1); break;
case 5: one(4); break;
case 10: one(7); break;
case 15: one(10); break;
case 20: one(13); break;
case 25: one(16); break;
case 30: one(19); break;
case 35: one(22); break;
} }
int i8r(int a) { switch (a) {
case 0: return 3;
case 5: return 10;
case 10: return 17;
case 15: return 24;
case 20: return 31;
case 25: return 38;
case 30: return 45;
case 35: return 52;
default: return 99; } }
void j9(int a) { switch (a) {
case 0: one(1); break;
case 1: one(4); break;
case 2: one(7); break;
case 3: one(10); break;
case 4: one(13); break;
case 5: one(16); break;
case 6: one(19); break;
case 7: one(22); break;
case 40: one(25); break;
} }
int j9r(int a) { switch (a) {
case 0: return 3;
case 1: return 10;
case 2: return 17;
case 3: return 24;
case 4: return 31;
case 5: return 38;
case 6: return 45;
case 7: return 52;
case 40: return 59;
default: return 99; } }
void k9(int a) { switch (a) {
case 1: one(1); break;
case 2: one(4); break;
case 3: one(7); break;
case 4: one(10); break;
case 5: one(13); break;
case 6: one(16); break;
case 7: one(19); break;
case 8: one(22); break;
case 300: one(25); break;
} }
int k9r(int a) { switch (a) {
case 1: return 3;
case 2: return 10;
case 3: return 17;
case 4: return 24;
case 5: return 31;
case 6: return 38;
case 7: return 45;
case 8: return 52;
case 300: return 59;
default: return 99; } }
void n8(int a) { switch (a) {
case -4: one(1); break;
case -3: one(4); break;
case -2: one(7); break;
case -1: one(10); break;
case 0: one(13); break;
case 1: one(16); break;
case 2: one(19); break;
case 3: one(22); break;
} }
int n8r(int a) { switch (a) {
case -4: return 3;
case -3: return 10;
case -2: return 17;
case -1: return 24;
case 0: return 31;
case 1: return 38;
case 2: return 45;
case 3: return 52;
default: return 99; } }
void m8(int a) { switch (a) {
case 1: one(1); break;
case 10: one(4); break;
case 100: one(7); break;
case 1000: one(10); break;
case 2000: one(13); break;
case 3000: one(16); break;
case 4000: one(19); break;
case 5000: one(22); break;
} }
int m8r(int a) { switch (a) {
case 1: return 3;
case 10: return 10;
case 100: return 17;
case 1000: return 24;
case 2000: return 31;
case 3000: return 38;
case 4000: return 45;
case 5000: return 52;
default: return 99; } }
void o12(int a) { switch (a) {
case 0: one(1); break;
case 1: one(4); break;
case 2: one(7); break;
case 3: one(10); break;
case 4: one(13); break;
case 5: one(16); break;
case 50: one(19); break;
case 51: one(22); break;
case 52: one(25); break;
case 53: one(28); break;
case 54: one(31); break;
case 55: one(34); break;
} }
int o12r(int a) { switch (a) {
case 0: return 3;
case 1: return 10;
case 2: return 17;
case 3: return 24;
case 4: return 31;
case 5: return 38;
case 50: return 45;
case 51: return 52;
case 52: return 59;
case 53: return 66;
case 54: return 73;
case 55: return 80;
default: return 99; } }
void p16(int a) { switch (a) {
case 0: one(1); break;
case 1: one(4); break;
case 2: one(7); break;
case 3: one(10); break;
case 4: one(13); break;
case 5: one(16); break;
case 6: one(19); break;
case 7: one(22); break;
case 100: one(25); break;
case 101: one(28); break;
case 102: one(31); break;
case 103: one(34); break;
case 104: one(37); break;
case 105: one(40); break;
case 106: one(43); break;
case 107: one(46); break;
} }
int p16r(int a) { switch (a) {
case 0: return 3;
case 1: return 10;
case 2: return 17;
case 3: return 24;
case 4: return 31;
case 5: return 38;
case 6: return 45;
case 7: return 52;
case 100: return 59;
case 101: return 66;
case 102: return 73;
case 103: return 80;
case 104: return 87;
case 105: return 94;
case 106: return 101;
case 107: return 108;
default: return 99; } }
void q8(int a) { switch (a) {
case 100000: one(1); break;
case 100001: one(4); break;
case 100002: one(7); break;
case 100003: one(10); break;
case 100004: one(13); break;
case 100005: one(16); break;
case 100006: one(19); break;
case 100007: one(22); break;
} }
int q8r(int a) { switch (a) {
case 100000: return 3;
case 100001: return 10;
case 100002: return 17;
case 100003: return 24;
case 100004: return 31;
case 100005: return 38;
case 100006: return 45;
case 100007: return 52;
default: return 99; } }
void r7(int a) { switch (a) {
case 0: one(1); break;
case 1: one(4); break;
case 2: one(7); break;
case 3: one(10); break;
case 4: one(13); break;
case 5: one(16); break;
case 6: one(19); break;
} }
int r7r(int a) { switch (a) {
case 0: return 3;
case 1: return 10;
case 2: return 17;
case 3: return 24;
case 4: return 31;
case 5: return 38;
case 6: return 45;
default: return 99; } }
void s20(int a) { switch (a) {
case 0: one(1); break;
case 7: one(4); break;
case 14: one(7); break;
case 21: one(10); break;
case 28: one(13); break;
case 35: one(16); break;
case 42: one(19); break;
case 49: one(22); break;
case 56: one(25); break;
case 63: one(28); break;
case 70: one(31); break;
case 77: one(34); break;
case 84: one(37); break;
case 91: one(40); break;
case 98: one(43); break;
case 105: one(46); break;
case 112: one(49); break;
case 119: one(52); break;
case 126: one(55); break;
case 133: one(58); break;
} }
int s20r(int a) { switch (a) {
case 0: return 3;
case 7: return 10;
case 14: return 17;
case 21: return 24;
case 28: return 31;
case 35: return 38;
case 42: return 45;
case 49: return 52;
case 56: return 59;
case 63: return 66;
case 70: return 73;
case 77: return 80;
case 84: return 87;
case 91: return 94;
case 98: return 101;
case 105: return 108;
case 112: return 115;
case 119: return 122;
case 126: return 129;
case 133: return 136;
default: return 99; } }
void two(int a) { switch (a) {
case 0:
case 1:
case 2:
case 3:
case 4:
case 5:
case 6:
case 7: one(7); break;
case 8:
case 9:
case 10:
case 11:
case 12:
case 13:
case 14:
case 15: one(15); break;
} }
void byte(int a) { switch (a) {
case 0:
case 3:
case 6:
case 9: one(3); break;
case 12:
case 15:
case 18:
case 21: one(7); break;
case 24:
case 27:
case 30:
case 33: one(11); break;
 default: one(77); } g++; }
void uch(unsigned char a) { switch (a) {
case 0: one(0); break;
case 1: one(1); break;
case 2: one(2); break;
case 3: one(3); break;
case 4: one(4); break;
case 5: one(5); break;
case 6: one(6); break;
case 7: one(7); break;
} }
void uns(unsigned a) { switch (a) {
case 2: one(0); break;
case 3: one(1); break;
case 4: one(2); break;
case 5: one(3); break;
case 6: one(4); break;
case 7: one(5); break;
case 8: one(6); break;
case 9: one(7); break;
} }
void sch(char a) { switch (a) {
case 65: one(0); break;
case 66: one(1); break;
case 67: one(2); break;
case 68: one(3); break;
case 69: one(4); break;
case 70: one(5); break;
case 71: one(6); break;
case 72: one(7); break;
} }
void mask(int a) { switch (a & 7) {
case 0: one(0); break;
case 1: one(1); break;
case 2: one(2); break;
case 3: one(3); break;
case 4: one(4); break;
case 5: one(5); break;
case 6: one(6); break;
case 7: one(7); break;
} }
void glo(void) { switch (g) {
case 0: one(0); break;
case 1: one(1); break;
case 2: one(2); break;
case 3: one(3); break;
case 4: one(4); break;
case 5: one(5); break;
case 6: one(6); break;
case 7: one(7); break;
} }
void glb(void) { switch (gb) {
case 1: one(0); break;
case 2: one(1); break;
case 3: one(2); break;
case 4: one(3); break;
case 5: one(4); break;
case 6: one(5); break;
case 7: one(6); break;
case 8: one(7); break;
case 9: one(8); break;
} }
int uses(int a, int b) { switch (a - b) {
case 0: return a + 0;
case 1: return a + 1;
case 2: return a + 2;
case 3: return a + 3;
case 4: return a + 4;
case 5: return a + 5;
case 6: return a + 6;
case 7: return a + 7;
} return b; }
