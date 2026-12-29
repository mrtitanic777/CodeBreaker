#include <windows.h>
#include <string.h>
static int calls; char kept[40] = "kept";
int FAR PASCAL __export Twice(int a) { calls++; return a * 2; }
LPSTR FAR PASCAL __export Kept(LPSTR more) { _fstrcat(kept, more); return kept; }
int FAR __cdecl __export Calls(void) { return calls; }
double FAR PASCAL __export Half(double d) { return d / 2; }
int FAR PASCAL LibMain(HINSTANCE h, WORD ds, WORD heap, LPSTR line) { calls = 100; return 1; }
