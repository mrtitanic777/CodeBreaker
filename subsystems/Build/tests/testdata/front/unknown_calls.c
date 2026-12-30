// Calls through pointers of which the C does not say who takes the arguments off the stack, as the C of a rebuilt module has them: some of the functions
// called do (CS), some leave it to the caller (CC). With REF the pointers have their right types: what Visual C++ gave so is in unknown_calls.results.
typedef int code();
#ifdef REF
#define CC(n) ((int (__cdecl *) P##n)of_c[n])
#define CS(n) ((int (__stdcall *) P##n)of_std[n])
#define P0 (void)
#define P1 (int)
#define P2 (int, int)
#define P3 (int, int, int)
#define P4 (int, int, int, int)
void *__cdecl _alloca(unsigned int);
#pragma intrinsic(_alloca)
#else
#define CC(n) (*of_c[n])
#define CS(n) (*of_std[n])
#endif
#define M(x) h = (h ^ (x)) * 16777619u + 7

int g[8] = {0};
int __cdecl c0(void) { unsigned h = 1; g[h & 7] += h >> 5; return (int)(h >> 3); }
int __cdecl c1(int p0) { unsigned h = 2; M(p0); *(volatile int *)&p0 = 0xCCCC; g[h & 7] += h >> 5; return (int)(h >> 3); }
int __cdecl c2(int p0, int p1) { unsigned h = 3; M(p0); M(p1); *(volatile int *)&p0 = 0xCCCC; *(volatile int *)&p1 = 0xCCCC; g[h & 7] += h >> 5; return (int)(h >> 3); }
int __cdecl c3(int p0, int p1, int p2) { unsigned h = 4; M(p0); M(p1); M(p2); *(volatile int *)&p0 = 0xCCCC; *(volatile int *)&p1 = 0xCCCC; *(volatile int *)&p2 = 0xCCCC; g[h & 7] += h >> 5; return (int)(h >> 3); }
int __cdecl c4(int p0, int p1, int p2, int p3) { unsigned h = 5; M(p0); M(p1); M(p2); M(p3); *(volatile int *)&p0 = 0xCCCC; *(volatile int *)&p1 = 0xCCCC; *(volatile int *)&p2 = 0xCCCC; *(volatile int *)&p3 = 0xCCCC; g[h & 7] += h >> 5; return (int)(h >> 3); }
int __stdcall s0(void) { unsigned h = 78; g[h & 7] += h >> 5; return (int)(h >> 3); }
int __stdcall s1(int p0) { unsigned h = 79; M(p0); *(volatile int *)&p0 = 0xCCCC; g[h & 7] += h >> 5; return (int)(h >> 3); }
int __stdcall s2(int p0, int p1) { unsigned h = 80; M(p0); M(p1); *(volatile int *)&p0 = 0xCCCC; *(volatile int *)&p1 = 0xCCCC; g[h & 7] += h >> 5; return (int)(h >> 3); }
int __stdcall s3(int p0, int p1, int p2) { unsigned h = 81; M(p0); M(p1); M(p2); *(volatile int *)&p0 = 0xCCCC; *(volatile int *)&p1 = 0xCCCC; *(volatile int *)&p2 = 0xCCCC; g[h & 7] += h >> 5; return (int)(h >> 3); }
int __stdcall s4(int p0, int p1, int p2, int p3) { unsigned h = 82; M(p0); M(p1); M(p2); M(p3); *(volatile int *)&p0 = 0xCCCC; *(volatile int *)&p1 = 0xCCCC; *(volatile int *)&p2 = 0xCCCC; *(volatile int *)&p3 = 0xCCCC; g[h & 7] += h >> 5; return (int)(h >> 3); }
code *of_c[5] = {(code *)c0, (code *)c1, (code *)c2, (code *)c3, (code *)c4}, *of_std[5] = {(code *)s0, (code *)s1, (code *)s2, (code *)s3, (code *)s4};
int __cdecl known(int a, int b) { return a * 3 - b; }
int __stdcall known2(int a) { return a ^ 0x55; }

// A function that takes its argument off, once, in a loop, and as an argument of others.
int __cdecl once(int a, int b) { int r = CS(1)(a); return r + b; }
int __cdecl often(int a, int b) { int i, r = b; for (i = 0; i < 40; i++) r += CS(1)(r); return r ^ a; }
int __cdecl within(int a, int b) { int i, r = a; for (i = 0; i < 9; i++) r = CC(3)(CS(2)(r, b), CC(1)(i), CS(3)(a, CS(1)(r), CC(2)(b, i))); return r; }

int __stdcall f0(int a,int b){
  int v0=a,v1=b,v2=2,v3=3;
  int j;
  v1^=CC(0)();
  v3=CS(1)((v1&b));
  v2+=CC(0)();
  for(j=0;j<29;j++) v3+=CC(0)();
  return v0+v1+v2+v3;
}
int __stdcall f1(int a,int b){
  int v0=a,v1=b,v2=2;
  int j; char *m;
  m=(char*)_alloca((a&63)+79); m[0]=1; m[5]=(char)a;
  v0^=CS(0)();
  if(((1053)-b)>v0){
    CS(2)((CS(1)((783))&(v2^v1)),v0);
  } else {
    v0=CS(4)(known((749),(-111)),(v1*v0),CC(0)(),(a^known2(b)));
    v2^=g[7];
  }
  CC(4)(v2,CS(2)((-613),(a+v0)),a,(v2&(1247)));
  v1=(v1<a?a:CC(2)(known(a,b),(v1+(880))));
  for(j=0;j<28;j++) v2+=CS(0)();
  return v0+v1+v2+m[0]+m[5];
}
int __stdcall f2(int a,int b){
  int v0=a,v1=b,v2=2,v3=3,v4=4;
  int j,i0; char buf[195];
  for(j=0;j<32;j++)buf[j]=(char)(j*7);
  v4+=CC(4)(CS(4)((v4&(978)),buf[v4&31],b,(buf[v2&31]&b)),(CS(3)((1164),(1299),b)^(buf[v1&31]^a)),((7)<a?(a&b):v3),CS(2)(v2,buf[v3&31]));
  for(i0=0;i0<7;i0++){
    v0=CC(0)();
  }
  CS(4)((b<b?CC(3)(a,v4,buf[v4&31]):v2),buf[v3&31],CS(2)(known2(v3),CC(2)(buf[v2&31],v2)),(v2+buf[v1&31]));
  if((v4<b?a:CC(1)(v4))>(967)){
    v0^=CS(1)(CS(4)((a^v1),((-4)^(1139)),CS(1)(a),v4));
  }
  for(j=0;j<25;j++) v1+=CS(2)((b*b),known2(v0));
  return v0+v1+v2+v3+v4+buf[3]+buf[31];
}
int __cdecl f3(int a,int b){
  int v0=a,v1=b,v2=2,v3=3,v4=4;
  int j; char *m;
  m=(char*)_alloca((a&63)+85); m[0]=1; m[5]=(char)a;
  v3^=CS(4)(known2(b),CS(3)(known2((-684)),v2,a),(v4<a?v3:known((-155),v2)),CC(2)(known2((-170)),(a-b)));
  if(v4==0)return b;
  for(j=0;j<11;j++) v1+=CS(1)((v1-(747)));
  return v0+v1+v2+v3+v4+m[0]+m[5];
}
int __cdecl f4(int a,int b){
  int v0=a,v1=b,v2=2,v3=3,v4=4,v5=5;
  int j;
  CS(4)(CC(4)(known2(b),(v4&v3),a,CS(1)(v0)),v3,CC(1)(CS(3)(a,b,v5)),known((1290),v4));
  v2=CC(1)((868));
  CC(0)();
  for(j=0;j<29;j++) v2+=CC(2)((v5*b),b);
  return v0+v1+v2+v3+v4+v5;
}
int __stdcall f5(int a,int b){
  int v0=a;
  int j,i0,i1; char buf[184];
  for(j=0;j<32;j++)buf[j]=(char)(j*7);
  if(buf[v0&31]>(1200)){
    v0=CC(2)(CC(4)(a,b,(a&(877)),(b*a)),known2(((1035)*v0)));
  }
  buf[a&31]=(char)known(known2(v0),(958));
  for(i0=0;i0<4;i0++){
    for(i1=0;i1<11;i1++){
      v0+=CC(3)((v0<(-123)?(b*b):CS(2)(a,a)),known2(v0),CC(4)((-192),(-666),buf[v0&31],v0));
      CS(0)();
    }
    v0+=CS(4)((CS(1)(v0)+CS(1)(v0)),(613),CC(3)((v0*a),v0,known2(v0)),v0);
  }
  for(j=0;j<29;j++) v0+=CS(4)(CS(2)(v0,a),CS(2)(a,v0),(204),(v0^(-572)));
  return v0+buf[3]+buf[31];
}
int __cdecl f6(int a,int b){
  int v0=a;
  int j;
  v0=((v0+b)+v0);
  CC(1)(known2(CS(2)(b,a)));
  v0+=CC(2)(v0,((b^v0)^v0));
  v0+=CS(3)(b,known(CC(0)(),b),(v0&CS(1)(a)));
  v0+=CC(4)(CS(0)(),(v0^(b+b)),(-182),(v0+known2(v0)));
  for(j=0;j<26;j++) v0+=CC(3)((46),((-328)*v0),v0);
  return v0;
}
int __stdcall f7(int a,int b){
  int v0=a,v1=b,v2=2,v3=3,v4=4;
  int j; char *m; char buf[234];
  for(j=0;j<32;j++)buf[j]=(char)(j*7);
  m=(char*)_alloca((a&63)+53); m[0]=1; m[5]=(char)a;
  CS(0)();
  v2=CC(1)(CC(2)((a*(-663)),buf[v2&31]));
  v1+=CC(1)((CC(4)(buf[v4&31],v3,v2,(-117))^(buf[v3&31]*(-442))));
  for(j=0;j<24;j++) v0+=CS(4)(v1,buf[v1&31],buf[v1&31],CC(3)(v1,b,(1050)));
  return v0+v1+v2+v3+v4+m[0]+m[5]+buf[3]+buf[31];
}
int __cdecl f8(int a,int b){
  int v0=a,v1=b,v2=2,v3=3;
  int j; char *m; char buf[6767];
  for(j=0;j<32;j++)buf[j]=(char)(j*7);
  m=(char*)_alloca((a&63)+70); m[0]=1; m[5]=(char)a;
  v0=CS(0)();
  CC(0)();
  g[3]=(v2-CS(3)(v2,(b^buf[v1&31]),CS(4)(v1,a,(-502),a)));
  v3+=CS(3)((known(v0,v0)-known(b,v0)),CC(2)((a-a),known(v3,v1)),CC(2)((702),(v1&b)));
  buf[v1&31]=(char)(known2((-265))&known(b,(951)));
  for(j=0;j<32;j++) v2+=CC(0)();
  return v0+v1+v2+v3+m[0]+m[5]+buf[3]+buf[31];
}
int __stdcall f9(int a,int b){
  int v0=a;
  int j; char *m; char buf[286];
  for(j=0;j<32;j++)buf[j]=(char)(j*7);
  m=(char*)_alloca((a&63)+62); m[0]=1; m[5]=(char)a;
  CC(1)(((a-v0)&v0));
  CC(4)((v0-buf[v0&31]),(b+buf[v0&31]),(30),CS(0)());
  for(j=0;j<22;j++) v0+=CS(1)(v0);
  return v0+m[0]+m[5]+buf[3]+buf[31];
}
int __cdecl f10(int a,int b){
  int v0=a,v1=b,v2=2,v3=3,v4=4,v5=5,v6=6;
  int j; char buf[5842];
  for(j=0;j<32;j++)buf[j]=(char)(j*7);
  g[6]=b;
  buf[((buf[v0&31]+(585))^CC(1)((577)))&31]=(char)((a+b)*(a+(-597)));
  for(j=0;j<3;j++) v3+=CC(3)((buf[v0&31]^v0),known(b,(68)),CC(3)(v3,v5,b));
  return v0+v1+v2+v3+v4+v5+v6+buf[3]+buf[31];
}
int __stdcall f11(int a,int b){
  int v0=a,v1=b,v2=2,v3=3,v4=4,v5=5,v6=6;
  int j;
  v4^=CC(0)();
  v1=CC(3)(CS(3)(b,CS(3)(a,(-358),v5),CS(2)(b,b)),((744)<(837)?a:(v2-v5)),a);
  if(v5==4)return (v2&v5);
  for(j=0;j<4;j++) v4+=CC(2)(CC(1)(b),(v2-v3));
  return v0+v1+v2+v3+v4+v5+v6;
}

unsigned results[30] = {0};
static int given[6][2] = {{0, 0}, {1, 2}, {-1, 5}, {100, -7}, {0x7fffffff, 3}, {12345, -99999}};
#define EACH(at, f) for (i = 0; i < 6; i++) { for (j = 0; j < 8; j++) g[j] = j * 31 + i; r = f(given[i][0], given[i][1]); results[at] = results[at] * 31 + r; for (j = 0; j < 8; j++) results[at + 1] = results[at + 1] * 33 ^ g[j]; }
void __cdecl start(void) {
    int i, j, r;
    EACH(0, once)
    EACH(2, often)
    EACH(4, within)
    EACH(6, f0)
    EACH(8, f1)
    EACH(10, f2)
    EACH(12, f3)
    EACH(14, f4)
    EACH(16, f5)
    EACH(18, f6)
    EACH(20, f7)
    EACH(22, f8)
    EACH(24, f9)
    EACH(26, f10)
    EACH(28, f11)
}
