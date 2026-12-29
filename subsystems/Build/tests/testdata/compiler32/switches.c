/* switches: /O1 /Gz; /O2 /Gz */
extern void __stdcall one_std(int); int g;
int switch_two(int a) { switch (a) { case 1: return 10; case 2: return 20; } return 0; }
int switch_three(int a) { switch (a) { case 0: return 10; case 1: return 25; case 2: return 31; } return 0; }
int switch_dense(int a) { switch (a) { case 0: return 10; case 1: return 25; case 2: return 31; case 3: return 47; case 4: return 5; case 5: return 77; case 6: return 81; } return 0; }
int switch_from_ten(int a) { switch (a) { case 10: return 10; case 11: return 25; case 12: return 31; case 13: return 47; case 14: return 5; } return 0; }
int switch_sparse(int a) { switch (a) { case 1: return 10; case 100: return 25; case 1000: return 31; case 10000: return 47; case 500: return 5; } return 0; }
void switch_calls(int a) { switch (a) { case 0: one_std(5); break; case 1: one_std(7); break; case 2: one_std(9); break; default: one_std(0); } }
void switch_through(int a) { switch (a) { case 0: one_std(5); case 1: one_std(7); case 2: one_std(9); } }
int switch_shared(int a) { switch (a) { case 1: case 3: case 5: case 7: return 1; case 2: case 4: case 6: return 2; } return 0; }
int switch_letters(char c) { switch (c) { case 'a': return 1; case 'e': return 2; case 'i': return 3; case 'o': return 4; case 'u': return 5; } return 0; }
void switch_messages(unsigned m) { switch (m) { case 1: g = 1; break; case 2: g = 5; break; case 0x10: g = 9; break; case 0x111: g = 4; break; case 0x112: g = 2; break; case 0x200: g = 7; break; } }
int switch_holes(int a) { switch (a) { case 1: return 11; case 2: return 25; case 4: return 31; case 5: return 47; case 8: return 5; case 9: return 77; } return 0; }
