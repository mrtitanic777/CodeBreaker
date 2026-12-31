/* 16-bit Windows: a window that is never shown, and its messages; what came to it is said at the end. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static char said[200];

LRESULT CALLBACK about(HWND window, UINT message, WPARAM w, LPARAM l) {
    char text[40];
    switch (message) {
    case WM_CREATE:
        strcat(said, "created ");
        PostMessage(window, WM_COMMAND, 7, 0L);
        return 0;
    case WM_COMMAND:
        sprintf(text, "command %d %.2f ", (int)w, w / 4.0);
        strcat(said, text);
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        strcat(said, "gone");
        PostQuitMessage(3);
        return 0;
    }
    return DefWindowProc(window, message, w, l);
}

int PASCAL WinMain(HINSTANCE me, HINSTANCE before, LPSTR line, int show) {
    WNDCLASS kind;
    MSG message;
    memset(&kind, 0, sizeof kind);
    kind.lpfnWndProc = about;
    kind.hInstance = me;
    kind.hbrBackground = GetStockObject(WHITE_BRUSH);
    kind.lpszClassName = "sample";
    if (!RegisterClass(&kind) || !CreateWindow("sample", "Sample", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, NULL, NULL, me, NULL)) return 1;
    while (GetMessage(&message, NULL, 0, 0)) DispatchMessage(&message);
    MessageBox(NULL, said, "Sample", MB_OK);
    return message.wParam;
}
