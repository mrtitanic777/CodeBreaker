/* A window that is never shown, and the messages it gets. */
#define STRICT
#include <windows.h>
#include <commctrl.h>

static int asked;

static LRESULT CALLBACK handler(HWND window, UINT message, WPARAM w, LPARAM l)
{
    switch (message) {
    case WM_USER + 1:
        asked += LOWORD(w) + HIWORD(l);
        return MAKELONG(asked, 5);
    case WM_DESTROY:
        PostQuitMessage(asked);
        return 0;
    }
    return DefWindowProc(window, message, w, l);
}

void start(void)
{
    static WNDCLASS kind;
    HWND window;
    MSG message;
    char line[60];
    DWORD done;
    LRESULT answer;

    kind.lpfnWndProc = handler;
    kind.hInstance = GetModuleHandle(NULL);
    kind.lpszClassName = TEXT("CodeBreakerAlone");
    if (!RegisterClass(&kind)) ExitProcess(1);
    window = CreateWindow(kind.lpszClassName, "", WS_OVERLAPPED, 0, 0, 10, 10, NULL, NULL, kind.hInstance, NULL);
    if (window == NULL) ExitProcess(2);
    answer = SendMessage(window, WM_USER + 1, MAKELONG(30, 9), MAKELONG(9, 12));
    wsprintf(line, "%d %d %d\n", (int)LOWORD(answer), (int)HIWORD(answer), LVM_FIRST);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, lstrlen(line), &done, NULL);
    DestroyWindow(window);
    while (GetMessage(&message, NULL, 0, 0)) DispatchMessage(&message);
    ExitProcess(message.wParam);
}
