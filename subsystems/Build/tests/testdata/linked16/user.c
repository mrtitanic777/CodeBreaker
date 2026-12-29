#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
int FAR PASCAL Twice(int); LPSTR FAR PASCAL Kept(LPSTR); int FAR __cdecl Calls(void); double FAR PASCAL Half(double);
int PASCAL WinMain(HINSTANCE h, HINSTANCE p, LPSTR line, int show)
{
    char t[120], n[30]; int a = Twice(21) + Twice(1);
    _gcvt(Half(5.0), 6, n);
    wsprintf(t, "%d %s %d %s <%s>", a, Kept(" on"), Calls(), (LPSTR)n, line);
    MessageBox(NULL, t, "us", MB_OK);
    return a;
}
