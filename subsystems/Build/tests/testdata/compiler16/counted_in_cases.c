/* switches: /AM /G2s /Oxs */
/* A loop that is counted down at the end of a case, where the code of the next case stands somewhere else. */
extern int g0, g1; extern int ga[8];
int _far use(int);
int calls(int n, int k) { int i;
  switch (n) {
  case 2: g0 = 5; return k;
  default: for (i = 0; i < 7; i++) use(k);
  case -3: g0++; break;
  case 6: g0 = 7; }
  return 0; }
int adds(int n, int k, int m) { int i;
  switch (n) {
  case 2: g0 = 5; return k;
  default: for (i = 0; i < m; i++) g1 += use(k);
  case -3: g0++; break;
  case 6: g0 = 7; }
  return 0; }
int twice(int n, int k) { int i, j;
  switch (n) {
  case 2: g0 = 5; return k;
  default: for (i = 0; i < 7; i++) for (j = 0; j < 3; j++) use(k);
  case -3: g0++; break;
  case 6: g0 = 7; }
  return 0; }
