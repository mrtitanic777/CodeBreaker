#include <windows.h>
#include <string.h>
char text[80];
long FAR PASCAL __export Proc(HWND w, UINT m, WPARAM a, LPARAM b)
{
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProc(w, m, a, b);
}
int PASCAL WinMain(HINSTANCE h, HINSTANCE p, LPSTR line, int show)
{
    WNDCLASS c; HGLOBAL g; LPSTR q;
    memset(&c, 0, sizeof c); c.lpfnWndProc = Proc; c.hInstance = h; c.lpszClassName = "Test";
    c.hCursor = LoadCursor(NULL, IDC_ARROW);
    if (!RegisterClass(&c)) return 1;
    g = GlobalAlloc(GMEM_MOVEABLE, 200L); q = GlobalLock(g); lstrcpy(q, "global"); lstrcat(q, " text");
    wsprintf(text, "%s %d %ld", q, 12, 345678L); GlobalUnlock(g); GlobalFree(g);
    MessageBox(NULL, text, "Test", MB_OK);
    return 0;
}
