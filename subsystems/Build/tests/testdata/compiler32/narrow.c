/* switches: /O1 /Gz; /O2 /Gz */
short s; unsigned short w; signed char c; unsigned char b; int g;
int word_of(short a) { return a; }
int word_unsigned(unsigned short a) { return a; }
int byte_of(signed char a) { return a; }
int byte_unsigned(unsigned char a) { return a; }
int global_word(void) { return s; }
int global_byte(void) { return b; }
void word_set(int a) { s = (short)a; }
void byte_set(int a) { b = (unsigned char)a; }
short word_sum(short a, short b) { return (short)(a + b); }
unsigned char byte_sum(unsigned char a, unsigned char b) { return (unsigned char)(a + b); }
int low_byte(int a) { return a & 255; }
int low_word(int a) { return a & 0xFFFF; }
int high_word(unsigned a) { return a >> 16; }
int second_byte(unsigned a) { return (a >> 8) & 255; }
int word_is_five(unsigned short a) { return a == 5; }
void byte_next(void) { b++; }
void word_or(void) { w |= 0x80; }
unsigned make_long(unsigned short low, unsigned short high) { return low | (unsigned)high << 16; }
int byte_test(void) { if (b & 4) return 1; return 2; }
int sum_of_kinds(void) { return s + w + c + b; }
