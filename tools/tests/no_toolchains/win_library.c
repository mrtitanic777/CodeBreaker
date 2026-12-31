/* A program with a window, which is never shown, that uses the C library, a thread and __try. */
#include <windows.h>
#include <excpt.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char text[80];
static __declspec(thread) int own = 40;

static unsigned __stdcall waits(void *window) {
    Sleep(10);
    own += 2;
    return PostMessage((HWND)window, WM_USER, own, 0);
}

static LRESULT CALLBACK handler(HWND window, UINT message, WPARAM w, LPARAM l) {
    switch (message) {
    case WM_USER:
        __try {
            *(int *)l = 1;
        } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION) {
            sprintf(text + strlen(text), "told %d, %d, %.2f", (int)w, own, atof("2.75"));
        }
        DestroyWindow(window);
        return 0;
    case WM_DESTROY: PostQuitMessage(5); return 0;
    }
    return DefWindowProc(window, message, w, l);
}

int WINAPI WinMain(HINSTANCE program, HINSTANCE before, LPSTR line, int show) {
    static WNDCLASS kind;
    HWND window;
    MSG message;
    kind.lpfnWndProc = handler;
    kind.hInstance = program;
    kind.lpszClassName = "CodeBreakerLibrary";
    if (!RegisterClass(&kind)) return 1;
    window = CreateWindow(kind.lpszClassName, "", WS_OVERLAPPED, 0, 0, 10, 10, NULL, NULL, program, NULL);
    if (window == NULL) return 2;
    sprintf(text, "[%s] %d: ", line, before == NULL);
    CloseHandle((HANDLE)_beginthreadex(NULL, 0, waits, window, 0, NULL));
    while (GetMessage(&message, NULL, 0, 0)) DispatchMessage(&message);
    puts(text);
    return message.wParam;
}
