// platform.h's window on Windows: a Win32 window, its messages turned into events, raw mouse input.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "platform/platform.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <string>

namespace platform::window
{
    namespace
    {
        struct Window
        {
            HWND hwnd = nullptr;
            Handler handler;
            bool hosted = false;
            bool fullscreen = false;
            std::atomic<bool> focused = false;
            std::atomic<bool> captured = false;
            WINDOWPLACEMENT windowed{};
        };
        Window g_window;

        HANDLE WakeEvent()
        {
            static const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            return event;
        }

        std::wstring Wide(const std::string& text)
        {
            const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
            std::wstring result(size > 0 ? size - 1 : 0, L'\0');
            if (size > 1)
                MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, result.data(), size);
            return result;
        }

        bool Deliver(const Event& e)
        {
            return g_window.handler && g_window.handler(e);
        }

        void Clip()
        {
            RECT rect;
            GetClientRect(g_window.hwnd, &rect);
            MapWindowPoints(g_window.hwnd, nullptr, reinterpret_cast<POINT*>(&rect), 2);
            ClipCursor(&rect);
        }

        LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
        {
            Window& w = g_window;
            if (hwnd != w.hwnd)
                return DefWindowProcW(hwnd, message, wParam, lParam);
            Event e{};
            switch (message)
            {
            case WM_SETFOCUS:
                w.focused = true;
                e.type = EventType::kFocus;
                Deliver(e);
                break;
            case WM_KILLFOCUS:
                w.focused = false;
                CaptureMouse(false);
                e.type = EventType::kBlur;
                Deliver(e);
                break;
            case WM_CHAR:
                e.type = EventType::kCharacter;
                e.character = char16_t(wParam);
                if (Deliver(e))
                    return 0;
                break;
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
            case WM_KEYUP:
            case WM_SYSKEYUP:
            {
                e.type = EventType::kKey;
                e.down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
                e.system = message == WM_SYSKEYDOWN || message == WM_SYSKEYUP;
                e.repeat = (lParam & (1 << 30)) != 0 && e.down;
                e.alt = (lParam & (1 << 29)) != 0;
                e.key = int(wParam);
                e.leftOfOne = ((lParam >> 16) & 0x1FF) == 0x29;
                if (e.key == VK_SHIFT)
                    e.key = int(MapVirtualKeyW(UINT(lParam >> 16) & 0xFF, MAPVK_VSC_TO_VK_EX));
                else if (e.key == VK_CONTROL)
                    e.key = (lParam & (1 << 24)) ? VK_RCONTROL : VK_LCONTROL;
                else if (e.key == VK_MENU)
                    e.key = key::kAlt;
                if (Deliver(e))
                    return 0;
                break;
            }
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
                e.type = EventType::kMouseButton;
                e.button = message == WM_RBUTTONDOWN || message == WM_RBUTTONUP ? 1 : 0;
                e.down = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN;
                if (Deliver(e))
                    return 0;
                break;
            case WM_MOUSEWHEEL:
                e.type = EventType::kWheel;
                e.notches = GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
                if (Deliver(e))
                    return 0;
                break;
            case WM_SETCURSOR:
                if (w.captured && LOWORD(lParam) == HTCLIENT)
                {
                    SetCursor(nullptr);
                    return TRUE;
                }
                break;
            case WM_INPUT:
            {
                RAWINPUT raw{};
                UINT size = sizeof(raw);
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &raw, &size,
                                    sizeof(RAWINPUTHEADER)) != UINT(-1) &&
                    raw.header.dwType == RIM_TYPEMOUSE && w.captured && !(raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
                {
                    e.type = EventType::kMouseMotion;
                    e.dx = raw.data.mouse.lLastX;
                    e.dy = raw.data.mouse.lLastY;
                    Deliver(e);
                }
                break; // DefWindowProc must still run for WM_INPUT
            }
            case WM_MOVE:
                if (w.captured)
                    Clip();
                break;
            case WM_SIZE:
                if (w.captured)
                    Clip();
                if (wParam != SIZE_MINIMIZED)
                {
                    e.type = EventType::kResized;
                    Deliver(e);
                }
                return 0;
            case WM_PAINT:
                e.type = EventType::kPaint;
                Deliver(e);
                ValidateRect(hwnd, nullptr);
                return 0;
            case WM_CLOSE:
                e.type = EventType::kClose;
                if (Deliver(e))
                    return 0;
                break;
            }
            return DefWindowProcW(hwnd, message, wParam, lParam);
        }
    }

    bool Open(const Options& options, Handler handler, std::string& error)
    {
        Window& w = g_window;
        w.handler = std::move(handler);
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = WindowProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)) /* IDC_ARROW */;
        // The program's icon (its resource 1) in the title bar and task bar.
        wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
        wc.hIconSm = static_cast<HICON>(LoadImageW(wc.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
        // Black from the start: nothing else shows before the first frame.
        wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        wc.lpszClassName = L"CodeBreakerX360";
        RegisterClassExW(&wc);
        const std::wstring title = Wide(options.title);
        const HWND parent = reinterpret_cast<HWND>(uintptr_t(options.parent));
        if (parent && IsWindow(parent))
        {
            RECT client;
            GetClientRect(parent, &client);
            w.hosted = true;
            w.hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_CHILD | WS_CLIPSIBLINGS, 0, 0, client.right,
                                     client.bottom, parent, nullptr, wc.hInstance, nullptr);
        }
        else
        {
            RECT rect{ 0, 0, LONG(options.width), LONG(options.height) };
            AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
            w.hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                                     CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr,
                                     wc.hInstance, nullptr);
        }
        if (!w.hwnd)
        {
            error = "CreateWindowExW failed, error " + std::to_string(GetLastError());
            return false;
        }
        w.focused = GetForegroundWindow() == w.hwnd;
        RAWINPUTDEVICE mouse{ 0x01, 0x02, 0, w.hwnd }; // generic desktop, mouse: motion while captured
        if (!RegisterRawInputDevices(&mouse, 1, sizeof(mouse)))
            error = "RegisterRawInputDevices failed, error " + std::to_string(GetLastError()) + " (no mouse motion)";
        WakeEvent();
        return true;
    }

    void Show()
    {
        ShowWindow(g_window.hwnd, g_window.hosted ? SW_SHOW : SW_SHOWDEFAULT);
        if (g_window.hosted)
            SetFocus(g_window.hwnd); // the keyboard (the host's window forwards it while active)
    }

    void Pump()
    {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    void Wait(int timeoutMs)
    {
        const HANDLE event = WakeEvent();
        MsgWaitForMultipleObjects(1, &event, FALSE, timeoutMs < 0 ? INFINITE : DWORD(timeoutMs), QS_ALLINPUT);
    }

    void Wake() { SetEvent(WakeEvent()); }

    bool Hosted() { return g_window.hosted; }

    bool Focused() { return g_window.focused; }

    void ClientSize(uint32_t& width, uint32_t& height)
    {
        RECT client{};
        GetClientRect(g_window.hwnd, &client);
        width = uint32_t(std::max<LONG>(client.right, 0));
        height = uint32_t(std::max<LONG>(client.bottom, 0));
    }

    void SetFullscreen(bool fullscreen)
    {
        Window& w = g_window;
        if (w.fullscreen == fullscreen || w.hosted)
            return;
        if (fullscreen)
        {
            w.windowed.length = sizeof(w.windowed);
            GetWindowPlacement(w.hwnd, &w.windowed);
            MONITORINFO monitor{ sizeof(monitor) };
            GetMonitorInfoW(MonitorFromWindow(w.hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
            SetWindowLongPtrW(w.hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
            SetWindowPos(w.hwnd, HWND_TOP, monitor.rcMonitor.left, monitor.rcMonitor.top,
                         monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top,
                         SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
        }
        else
        {
            SetWindowLongPtrW(w.hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
            SetWindowPlacement(w.hwnd, &w.windowed);
            SetWindowPos(w.hwnd, nullptr, 0, 0, 0, 0,
                         SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER);
        }
        w.fullscreen = fullscreen;
    }

    bool Fullscreen() { return g_window.fullscreen; }

    double DisplayRefreshRate()
    {
        MONITORINFOEXW monitor{};
        monitor.cbSize = sizeof(monitor);
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        const bool named = g_window.hwnd &&
            GetMonitorInfoW(MonitorFromWindow(g_window.hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
        // (0 and 1 stand for "the hardware's default")
        return EnumDisplaySettingsW(named ? monitor.szDevice : nullptr, ENUM_CURRENT_SETTINGS, &mode) &&
                mode.dmDisplayFrequency > 1 ? double(mode.dmDisplayFrequency) : 60.0;
    }

    void CaptureMouse(bool capture)
    {
        Window& w = g_window;
        if (w.captured == capture)
            return;
        w.captured = capture;
        if (capture)
        {
            Clip();
            SetCursor(nullptr);
        }
        else
            ClipCursor(nullptr);
    }

    bool MouseCaptured() { return g_window.captured; }

    void* NativeHandle() { return g_window.hwnd; }

    void PresentPixels(const uint32_t* pixels, uint32_t width, uint32_t height, uint32_t stride)
    {
        uint32_t windowW = 0, windowH = 0;
        ClientSize(windowW, windowH);
        if (!windowW || !windowH || !width || !height)
            return;
        const double scale = std::min(double(windowW) / width, double(windowH) / height);
        const int w = int(width * scale), h = int(height * scale);
        const int x = (int(windowW) - w) / 2, y = (int(windowH) - h) / 2;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = LONG(stride / 4);
        info.bmiHeader.biHeight = -LONG(height); // top-down rows
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        const HDC dc = GetDC(g_window.hwnd);
        const HBRUSH black = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        const RECT bars[4] = { { 0, 0, LONG(windowW), y }, { 0, y + h, LONG(windowW), LONG(windowH) },
                               { 0, y, x, y + h }, { x + w, y, LONG(windowW), y + h } };
        for (const RECT& bar : bars)
            if (bar.right > bar.left && bar.bottom > bar.top)
                FillRect(dc, &bar, black);
        SetStretchBltMode(dc, HALFTONE);
        StretchDIBits(dc, x, y, w, h, 0, 0, int(width), int(height), pixels, &info, DIB_RGB_COLORS, SRCCOPY);
        ReleaseDC(g_window.hwnd, dc);
    }
}
