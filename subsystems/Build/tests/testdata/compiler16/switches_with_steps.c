/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern int g;
void t0(int x) { switch (x) { case 3: case 7: case 8: case 11: g = 1; break; case 12: g = 2; break; case 16: g = 3; break; } }
void t1(unsigned x) { switch (x) { case 24: case 40: g = 1; break; case 56: g = 2; break; case 72: g = 3; break; case 86: g = 4; break; case 88: g = 5; break; case 104: g = 6; break; case 120: g = 7; break; case 136: case 152: case 158: case 168: g = 8; break; case 184: case 200: case 216: g = 9; break; } }
void t2(unsigned x) { switch (x) { case 10: g = 1; break; case 29: g = 2; break; case 69: g = 3; break; case 89: g = 4; break; case 93: g = 5; break; case 94: g = 6; break; } }
void t3(int x) { switch (x) { case 40: g = 1; break; case 130: g = 2; break; case 258: g = 3; break; case 309: g = 4; break; case 344: g = 5; break; case 386: g = 6; break; case 634: case 770: case 834: case 914: g = 7; break; case 992: g = 8; break; } }
void t4(int x) { switch (x) { case 56: case 106: g = 1; break; } }
void t5(unsigned x) { switch (x) { case -124: g = 1; break; case -52: g = 2; break; case 52: g = 3; break; case 212: g = 4; break; } }
void t6(int x) { switch (x) { case 0: g = 1; break; case 3: g = 2; break; case 7: g = 3; break; case 11: case 15: case 16: g = 4; break; } }
void t7(int x) { switch (x) { case 11: case 13: g = 1; break; case 15: g = 2; break; case 17: g = 3; break; case 19: case 21: case 23: g = 4; break; case 24: case 25: g = 5; break; } }
void t8(int x) { switch (x) { case 14: case 18: g = 1; break; case 34: case 90: g = 2; break; case 93: g = 3; break; } }
void t9(int x) { switch (x) { case 389: g = 1; break; case 409: g = 2; break; case 508: g = 3; break; case 748: g = 4; break; case 821: case 881: g = 5; break; case 973: g = 6; break; case 996: g = 7; break; } }
void t10(int x) { switch (x) { case 2: g = 1; break; case 3: g = 2; break; case 4: g = 3; break; case 5: g = 4; break; case 50: g = 5; break; case 54: g = 6; break; case 102: g = 7; break; } }
void t11(int x) { switch (x) { case -194: g = 1; break; case -163: g = 2; break; case -130: g = 3; break; case -74: g = 4; break; case -55: case -34: case 22: case 46: g = 5; break; case 289: g = 6; break; } }
void t12(int x) { switch (x) { case 3: g = 1; break; case 7: g = 2; break; case 11: g = 3; break; case 15: g = 4; break; case 19: g = 5; break; } }
void t13(int x) { switch (x) { case 15: g = 1; break; case 19: g = 2; break; case 25: g = 3; break; case 35: g = 4; break; case 45: g = 5; break; case 51: case 55: case 65: case 75: g = 6; break; case 85: g = 7; break; } }
void t14(int x) { switch (x) { case 13: g = 1; break; case 37: g = 2; break; case 48: g = 3; break; case 49: g = 4; break; case 53: g = 5; break; case 65: g = 6; break; case 73: case 77: g = 7; break; } }
void t15(int x) { switch (x) { case 76: case 142: case 430: g = 1; break; case 463: g = 2; break; case 476: g = 3; break; case 483: case 783: g = 4; break; case 934: g = 5; break; } }
void t16(unsigned x) { switch (x) { case 2: case 53: g = 1; break; case 54: g = 2; break; } }
void t17(int x) { switch (x) { case -300: g = 1; break; case -230: g = 2; break; case -139: g = 3; break; case -70: g = 4; break; case 2: g = 5; break; case 18: g = 6; break; case 26: g = 7; break; case 51: g = 8; break; case 68: g = 9; break; case 90: g = 10; break; case 95: g = 11; break; } }
void t18(int x) { switch (x) { case 11: case 18: case 19: case 22: g = 1; break; case 23: g = 2; break; case 26: g = 3; break; case 27: case 29: g = 4; break; } }
void t19(int x) { switch (x) { case 17: g = 1; break; case 18: case 19: g = 2; break; case 21: g = 3; break; case 22: g = 4; break; case 23: case 25: g = 5; break; case 27: g = 6; break; case 29: g = 7; break; case 31: case 33: case 35: case 37: g = 8; break; case 39: g = 9; break; } }
void t20(unsigned x) { switch (x) { case 41: g = 1; break; case 69: g = 2; break; case 77: g = 3; break; case 94: g = 4; break; case 119: g = 5; break; } }
void t21(int x) { switch (x) { case 56: g = 1; break; case 296: g = 2; break; case 392: g = 3; break; } }
void t22(unsigned x) { switch (x) { case 1: g = 1; break; case 52: g = 2; break; case 53: g = 3; break; } }
void t23(int x) { switch (x) { case -78: g = 1; break; case -14: g = 2; break; case 18: g = 3; break; case 26: case 186: g = 4; break; case 290: g = 5; break; } }
void t24(int x) { switch (x) { case 2: case 6: g = 1; break; case 8: g = 2; break; case 9: g = 3; break; case 10: g = 4; break; case 11: g = 5; break; case 14: g = 6; break; case 16: case 18: g = 7; break; } }
void t25(int x) { switch (x) { case 9: g = 1; break; case 14: g = 2; break; case 19: g = 3; break; case 24: g = 4; break; case 28: g = 5; break; case 29: g = 6; break; case 32: case 34: case 36: g = 7; break; } }
void t26(int x) { switch (x) { case 41: g = 1; break; case 45: g = 2; break; case 57: case 69: case 90: g = 3; break; } }
void t27(int x) { switch (x) { case 279: case 575: case 603: g = 1; break; } }
void t28(int x) { switch (x) { case 5: g = 1; break; case 105: g = 2; break; } }
void t29(int x) { switch (x) { case -287: g = 1; break; case -158: g = 2; break; case -142: g = 3; break; case -70: g = 4; break; case -16: g = 5; break; case 42: g = 6; break; case 181: g = 7; break; case 226: case 234: case 240: case 282: g = 8; break; } }
void t30(int x) { switch (x) { case 1: g = 1; break; case 7: g = 2; break; case 15: g = 3; break; } }
void t31(unsigned x) { switch (x) { case 0: case 3: case 6: g = 1; break; case 9: case 12: g = 2; break; case 15: g = 3; break; case 18: g = 4; break; case 21: g = 5; break; case 24: g = 6; break; case 27: g = 7; break; case 30: g = 8; break; case 33: case 36: g = 9; break; } }
void t32(unsigned x) { switch (x) { case 38: g = 1; break; case 42: g = 2; break; case 58: g = 3; break; case 66: g = 4; break; case 78: g = 5; break; } }
void t33(int x) { switch (x) { case 128: case 348: case 652: case 780: g = 1; break; case 880: g = 2; break; case 888: g = 3; break; } }
void t34(int x) { switch (x) { case 5: g = 1; break; case 56: case 105: g = 2; break; } }
void t35(int x) { switch (x) { case -299: g = 1; break; case -199: case -185: case -175: g = 2; break; case -136: g = 3; break; case -70: g = 4; break; case -61: case -32: case 40: g = 5; break; case 147: g = 6; break; case 272: case 298: g = 7; break; } }
void t36(unsigned x) { switch (x) { case 0: g = 1; break; case 4: g = 2; break; case 6: g = 3; break; case 12: g = 4; break; case 13: g = 5; break; } }
void t37(int x) { switch (x) { case 0: g = 1; break; case 16: g = 2; break; case 32: g = 3; break; case 48: case 64: g = 4; break; case 71: g = 5; break; case 80: g = 6; break; case 96: g = 7; break; case 112: g = 8; break; case 128: g = 9; break; case 131: g = 10; break; case 144: g = 11; break; case 160: g = 12; break; case 171: case 176: case 191: g = 13; break; case 192: g = 14; break; case 208: g = 15; break; } }
void t38(int x) { switch (x) { case 13: g = 1; break; case 17: g = 2; break; case 23: g = 3; break; case 28: g = 4; break; case 31: case 32: g = 5; break; case 41: g = 6; break; case 71: case 76: g = 7; break; case 77: g = 8; break; case 85: g = 9; break; case 96: g = 10; break; } }
void t39(int x) { switch (x) { case 60: g = 1; break; case 116: g = 2; break; case 180: g = 3; break; case 260: g = 4; break; case 460: case 484: case 564: case 860: g = 5; break; case 887: g = 6; break; case 937: case 940: g = 7; break; } }
void t40(unsigned x) { switch (x) { case 4: g = 1; break; case 7: case 52: g = 2; break; case 57: g = 3; break; case 102: g = 4; break; case 107: g = 5; break; } }
void t41(int x) { switch (x) { case -217: case -181: case -141: g = 1; break; case -113: g = 2; break; case -45: g = 3; break; case -25: g = 4; break; } }
void t42(int x) { switch (x) { case 4: g = 1; break; case 5: g = 2; break; case 8: g = 3; break; case 9: g = 4; break; case 10: case 12: case 17: case 20: g = 5; break; case 21: g = 6; break; case 22: g = 7; break; } }
void t43(int x) { switch (x) { case 14: g = 1; break; case 19: g = 2; break; case 24: g = 3; break; case 29: g = 4; break; case 34: g = 5; break; case 39: g = 6; break; case 44: g = 7; break; } }
void t44(unsigned x) { switch (x) { case 23: g = 1; break; case 51: g = 2; break; case 59: g = 3; break; case 80: g = 4; break; case 88: g = 5; break; } }
void t45(unsigned x) { switch (x) { case 386: g = 1; break; case 586: g = 2; break; case 602: g = 3; break; case 610: g = 4; break; case 714: g = 5; break; case 842: g = 6; break; case 866: g = 7; break; } }
void t46(unsigned x) { switch (x) { case 6: g = 1; break; case 56: g = 2; break; case 106: g = 3; break; } }
void t47(unsigned x) { switch (x) { case -85: g = 1; break; case -81: g = 2; break; case -42: g = 3; break; case 46: g = 4; break; case 102: g = 5; break; case 110: g = 6; break; case 121: g = 7; break; case 142: g = 8; break; case 285: g = 9; break; } }
void t48(int x) { switch (x) { case 10: g = 1; break; case 12: g = 2; break; case 16: case 20: case 22: g = 3; break; case 25: g = 4; break; case 28: g = 5; break; } }
void t49(int x) { switch (x) { case 18: g = 1; break; case 24: g = 2; break; case 29: g = 3; break; case 30: g = 4; break; case 36: g = 5; break; case 37: g = 6; break; case 42: g = 7; break; case 48: case 54: g = 8; break; case 60: g = 9; break; case 66: g = 10; break; case 72: g = 11; break; case 78: g = 12; break; case 84: g = 13; break; case 85: g = 14; break; case 90: g = 15; break; } }
void t50(int x) { switch (x) { case 21: g = 1; break; case 39: g = 2; break; case 61: g = 3; break; case 69: g = 4; break; case 94: g = 5; break; case 95: case 96: case 108: g = 6; break; } }
void t51(int x) { switch (x) { case 26: case 222: case 426: g = 1; break; case 558: g = 2; break; case 663: case 730: case 793: g = 3; break; case 966: g = 4; break; } }
void t52(int x) { switch (x) { case 3: g = 1; break; case 50: g = 2; break; case 53: case 103: g = 3; break; } }
void t53(int x) { switch (x) { case -50: g = 1; break; case 118: case 182: g = 2; break; } }
void t54(int x) { switch (x) { case 13: g = 1; break; case 14: g = 2; break; case 17: g = 3; break; case 25: g = 4; break; } }
void t55(int x) { switch (x) { case 0: g = 1; break; case 2: g = 2; break; case 4: g = 3; break; case 6: g = 4; break; case 8: case 9: case 10: case 12: g = 5; break; case 14: g = 6; break; case 16: g = 7; break; case 18: g = 8; break; case 20: g = 9; break; case 22: g = 10; break; } }
void t56(int x) { switch (x) { case 41: g = 1; break; case 81: g = 2; break; case 85: g = 3; break; case 93: g = 4; break; case 101: g = 5; break; case 105: g = 6; break; } }
void t57(int x) { switch (x) { case 726: g = 1; break; case 766: g = 2; break; case 833: g = 3; break; case 834: g = 4; break; } }
void t58(unsigned x) { switch (x) { case 0: g = 1; break; case 3: g = 2; break; case 6: g = 3; break; case 50: case 56: g = 4; break; case 57: g = 5; break; case 105: g = 6; break; case 106: g = 7; break; } }
void t59(int x) { switch (x) { case -195: g = 1; break; case -113: case -29: case -22: g = 2; break; case 31: g = 3; break; case 48: g = 4; break; case 147: g = 5; break; case 168: g = 6; break; case 194: g = 7; break; case 258: g = 8; break; } }
void t60(unsigned x) { switch (x) { case 8: g = 1; break; case 9: g = 2; break; case 16: g = 3; break; case 20: g = 4; break; } }
void t61(unsigned x) { switch (x) { case 18: g = 1; break; case 21: g = 2; break; case 26: g = 3; break; case 30: g = 4; break; case 34: g = 5; break; case 42: g = 6; break; case 50: g = 7; break; case 58: g = 8; break; case 65: case 66: g = 9; break; case 74: g = 10; break; case 82: g = 11; break; case 90: g = 12; break; case 98: g = 13; break; case 102: g = 14; break; } }
void t62(unsigned x) { switch (x) { case 21: g = 1; break; case 27: case 28: case 33: g = 2; break; case 59: case 63: g = 3; break; case 86: case 87: g = 4; break; } }
void t63(int x) { switch (x) { case 111: g = 1; break; case 187: case 219: case 220: g = 2; break; case 279: g = 3; break; case 607: g = 4; break; case 732: g = 5; break; } }
void t64(unsigned x) { switch (x) { case 2: g = 1; break; case 5: g = 2; break; case 7: g = 3; break; case 50: g = 4; break; case 52: g = 5; break; case 101: g = 6; break; } }
void t65(int x) { switch (x) { case -52: g = 1; break; case 156: g = 2; break; case 164: g = 3; break; } }
void t66(int x) { switch (x) { case 12: g = 1; break; case 14: g = 2; break; case 18: g = 3; break; case 22: g = 4; break; case 23: g = 5; break; case 30: g = 6; break; } }
void t67(int x) { switch (x) { case 0: case 3: case 4: g = 1; break; case 5: g = 2; break; case 6: case 9: case 12: g = 3; break; case 14: g = 4; break; case 15: g = 5; break; case 18: g = 6; break; case 19: g = 7; break; case 21: case 24: g = 8; break; case 26: g = 9; break; case 27: case 30: g = 10; break; case 33: g = 11; break; case 36: g = 12; break; } }
void t68(unsigned x) { switch (x) { case 32: case 36: g = 1; break; case 41: g = 2; break; case 47: g = 3; break; case 49: g = 4; break; case 53: g = 5; break; case 64: g = 6; break; case 72: g = 7; break; case 76: g = 8; break; case 82: case 83: g = 9; break; case 97: g = 10; break; } }
void t69(int x) { switch (x) { case 54: g = 1; break; case 112: g = 2; break; case 134: g = 3; break; case 144: g = 4; break; case 207: g = 5; break; case 374: g = 6; break; case 395: g = 7; break; case 622: g = 8; break; case 632: g = 9; break; case 774: g = 10; break; } }
void t70(int x) { switch (x) { case 3: g = 1; break; case 5: g = 2; break; case 6: g = 3; break; case 51: g = 4; break; case 55: g = 5; break; case 56: g = 6; break; case 57: g = 7; break; case 101: g = 8; break; case 103: case 106: g = 9; break; } }
void t71(unsigned x) { switch (x) { case -239: g = 1; break; case -187: g = 2; break; case -127: g = 3; break; case -98: g = 4; break; case 157: case 185: case 193: g = 5; break; case 253: case 254: g = 6; break; } }
void t72(int x) { switch (x) { case 19: g = 1; break; case 21: g = 2; break; case 23: g = 3; break; case 24: g = 4; break; case 28: g = 5; break; case 35: g = 6; break; case 37: g = 7; break; } }
void t73(unsigned x) { switch (x) { case 0: g = 1; break; case 12: g = 2; break; case 20: g = 3; break; case 24: g = 4; break; case 36: g = 5; break; } }
void t74(int x) { switch (x) { case 30: g = 1; break; case 34: g = 2; break; case 35: g = 3; break; case 41: g = 4; break; case 45: case 54: case 62: case 66: g = 5; break; case 82: case 86: case 98: g = 6; break; case 106: g = 7; break; } }
void t75(int x) { switch (x) { case 629: g = 1; break; case 781: g = 2; break; case 936: g = 3; break; } }
void t76(int x) { switch (x) { case 2: g = 1; break; case 4: g = 2; break; case 7: case 54: case 100: g = 3; break; case 104: g = 4; break; } }
void t77(unsigned x) { switch (x) { case -267: g = 1; break; case -256: g = 2; break; case -216: g = 3; break; case -205: case -153: case -119: g = 4; break; case -89: case -82: case -53: g = 5; break; case 3: g = 6; break; case 24: g = 7; break; case 177: g = 8; break; case 238: g = 9; break; } }
void t78(int x) { switch (x) { case 17: g = 1; break; case 21: g = 2; break; case 22: g = 3; break; case 25: g = 4; break; case 29: g = 5; break; case 33: g = 6; break; } }
void t79(int x) { switch (x) { case 19: g = 1; break; case 29: g = 2; break; case 39: g = 3; break; case 49: case 59: case 64: g = 4; break; case 68: g = 5; break; case 69: case 79: case 84: case 87: g = 6; break; case 89: g = 7; break; case 99: g = 8; break; case 109: g = 9; break; case 119: g = 10; break; case 129: g = 11; break; } }
void t80(int x) { switch (x) { case 17: g = 1; break; case 69: g = 2; break; case 97: g = 3; break; } }
void t81(int x) { switch (x) { case 93: case 144: case 203: case 784: g = 1; break; case 811: g = 2; break; case 888: g = 3; break; case 944: g = 4; break; } }
void t82(int x) { switch (x) { case 5: case 50: case 53: g = 1; break; case 55: case 56: case 105: g = 2; break; } }
void t83(int x) { switch (x) { case -202: g = 1; break; case -130: g = 2; break; case -116: case -93: case -41: g = 3; break; case 100: g = 4; break; case 108: case 263: g = 5; break; } }
void t84(int x) { switch (x) { case 19: g = 1; break; case 21: g = 2; break; case 26: g = 3; break; case 29: g = 4; break; case 31: case 32: case 33: g = 5; break; case 34: g = 6; break; } }
void t85(unsigned x) { switch (x) { case 0: g = 1; break; case 4: case 12: case 24: case 36: g = 2; break; case 41: case 48: case 60: case 68: g = 3; break; case 72: g = 4; break; case 84: g = 5; break; case 96: g = 6; break; case 100: g = 7; break; case 108: g = 8; break; case 120: g = 9; break; case 127: case 132: g = 10; break; } }
void t86(int x) { switch (x) { case 22: g = 1; break; case 38: case 78: case 82: g = 2; break; case 86: g = 3; break; case 102: g = 4; break; } }
void t87(unsigned x) { switch (x) { case 162: case 218: g = 1; break; case 241: g = 2; break; case 373: g = 3; break; case 420: g = 4; break; case 602: g = 5; break; case 716: case 906: g = 6; break; case 925: g = 7; break; } }
void t88(int x) { switch (x) { case 0: g = 1; break; case 3: g = 2; break; case 6: g = 3; break; case 52: case 53: case 54: g = 4; break; case 55: g = 5; break; case 100: g = 6; break; case 103: g = 7; break; case 104: g = 8; break; case 105: g = 9; break; case 106: g = 10; break; } }
void t89(unsigned x) { switch (x) { case -267: g = 1; break; case 62: g = 2; break; case 153: g = 3; break; case 176: g = 4; break; } }
void t90(int x) { switch (x) { case 22: g = 1; break; case 23: g = 2; break; case 30: g = 3; break; case 37: g = 4; break; case 39: g = 5; break; } }
void t91(int x) { switch (x) { case 5: case 6: case 10: g = 1; break; case 15: g = 2; break; case 20: g = 3; break; } }
void t92(int x) { switch (x) { case 30: case 32: case 62: case 81: g = 1; break; case 87: case 94: case 99: g = 2; break; } }
void t93(int x) { switch (x) { case 30: g = 1; break; case 206: g = 2; break; case 494: g = 3; break; case 622: g = 4; break; case 654: g = 5; break; } }
void t94(int x) { switch (x) { case 2: case 5: g = 1; break; case 50: g = 2; break; case 53: g = 3; break; case 55: case 57: case 102: g = 4; break; } }
void t95(int x) { switch (x) { case 6: g = 1; break; case 110: g = 2; break; case 127: g = 3; break; case 142: g = 4; break; case 187: g = 5; break; case 262: g = 6; break; } }
void t96(unsigned x) { switch (x) { case 1: g = 1; break; case 5: case 13: case 17: g = 2; break; } }
void t97(int x) { switch (x) { case 1: g = 1; break; case 17: g = 2; break; case 33: g = 3; break; case 49: g = 4; break; case 65: g = 5; break; case 81: g = 6; break; case 97: g = 7; break; case 113: g = 8; break; case 129: g = 9; break; case 145: g = 10; break; } }
void t98(unsigned x) { switch (x) { case 31: g = 1; break; case 34: g = 2; break; case 66: g = 3; break; case 69: g = 4; break; case 78: g = 5; break; case 94: g = 6; break; } }
void t99(int x) { switch (x) { case 140: g = 1; break; case 340: g = 2; break; case 396: g = 3; break; case 452: g = 4; break; case 604: g = 5; break; case 636: g = 6; break; case 708: g = 7; break; } }
void t100(int x) { switch (x) { case 7: case 54: case 57: case 104: g = 1; break; } }
void t101(unsigned x) { switch (x) { case -269: g = 1; break; case -209: case -40: g = 2; break; case -34: g = 3; break; case -18: case 0: g = 4; break; case 288: g = 5; break; } }
void t102(int x) { switch (x) { case 7: case 11: case 15: case 19: g = 1; break; } }
void t103(int x) { switch (x) { case 11: g = 1; break; case 18: case 25: g = 2; break; case 29: case 32: g = 3; break; case 39: case 46: g = 4; break; case 53: g = 5; break; case 60: case 67: g = 6; break; case 74: g = 7; break; } }
void t104(unsigned x) { switch (x) { case 30: g = 1; break; case 34: g = 2; break; case 57: g = 3; break; case 117: g = 4; break; case 121: g = 5; break; case 126: g = 6; break; } }
void t105(int x) { switch (x) { case 87: g = 1; break; case 154: g = 2; break; case 267: case 319: g = 3; break; case 458: g = 4; break; case 499: g = 5; break; case 592: g = 6; break; case 610: g = 7; break; case 810: case 963: case 978: g = 8; break; } }
void t106(int x) { switch (x) { case 0: g = 1; break; case 6: g = 2; break; case 50: g = 3; break; case 52: g = 4; break; case 100: g = 5; break; } }
void t107(unsigned x) { switch (x) { case -270: g = 1; break; case -262: g = 2; break; case -86: g = 3; break; case 223: g = 4; break; case 269: g = 5; break; } }
void t108(int x) { switch (x) { case 1: g = 1; break; case 5: g = 2; break; case 6: g = 3; break; case 7: g = 4; break; case 9: case 12: g = 5; break; case 13: g = 6; break; case 14: g = 7; break; case 15: g = 8; break; case 16: case 17: g = 9; break; case 19: g = 10; break; } }
void t109(int x) { switch (x) { case 0: g = 1; break; case 4: case 12: case 20: case 24: g = 2; break; case 28: g = 3; break; } }
void t110(unsigned x) { switch (x) { case 46: g = 1; break; case 54: case 61: g = 2; break; case 66: case 70: g = 3; break; case 85: case 106: g = 4; break; case 114: g = 5; break; } }
void t111(int x) { switch (x) { case 162: g = 1; break; case 338: g = 2; break; case 358: g = 3; break; case 462: case 858: case 910: g = 4; break; } }
void t112(unsigned x) { switch (x) { case 0: g = 1; break; case 3: g = 2; break; case 4: g = 3; break; case 6: g = 4; break; case 51: g = 5; break; case 52: g = 6; break; case 100: g = 7; break; case 103: g = 8; break; case 104: g = 9; break; case 106: g = 10; break; } }
void t113(int x) { switch (x) { case -200: g = 1; break; case -80: g = 2; break; case 39: g = 3; break; case 40: g = 4; break; case 80: g = 5; break; case 88: g = 6; break; case 195: g = 7; break; } }
void t114(int x) { switch (x) { case 3: g = 1; break; case 7: g = 2; break; case 11: g = 3; break; case 15: g = 4; break; case 19: g = 5; break; } }
void t115(unsigned x) { switch (x) { case 0: case 1: g = 1; break; case 3: g = 2; break; case 6: g = 3; break; case 9: g = 4; break; case 12: g = 5; break; case 13: case 15: g = 6; break; case 17: g = 7; break; case 18: g = 8; break; case 21: g = 9; break; } }
void t116(int x) { switch (x) { case 34: g = 1; break; case 39: g = 2; break; case 43: case 46: case 47: g = 3; break; case 50: case 51: g = 4; break; case 55: g = 5; break; case 66: g = 6; break; case 67: g = 7; break; case 75: g = 8; break; case 123: g = 9; break; } }
void t117(unsigned x) { switch (x) { case 19: g = 1; break; case 79: g = 2; break; case 111: case 239: case 284: case 355: g = 3; break; case 531: g = 4; break; case 547: g = 5; break; case 556: g = 6; break; case 615: g = 7; break; case 671: case 750: g = 8; break; case 950: g = 9; break; } }
void t118(int x) { switch (x) { case 7: g = 1; break; case 56: g = 2; break; case 107: g = 3; break; } }
void t119(int x) { switch (x) { case -278: g = 1; break; case -241: g = 2; break; case -145: g = 3; break; case -69: g = 4; break; case 68: case 81: g = 5; break; case 84: g = 6; break; case 164: g = 7; break; case 268: g = 8; break; case 287: case 291: g = 9; break; } }
