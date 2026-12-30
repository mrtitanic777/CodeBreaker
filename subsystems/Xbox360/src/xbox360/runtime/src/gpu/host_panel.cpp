#include "gpu/host_panel.h"

#include "input.h"
#include "log.h"
#include "platform/platform.h"
#include "settings.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <format>
#include <mutex>
#include <string>

#pragma comment(lib, "gdi32.lib")

namespace gpu::host_panel
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        enum Row { kVsyncRow, kUpscalerRow, kBarRow, kFullscreenRow, kRows };

        constexpr uint16_t kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kA = 0x1000, kB = 0x2000;

        struct State
        {
            std::mutex mutex;
            bool open = false, vsync = true, upscaler = false, bar = false, fullscreen = false, hosted = false;
            bool fullscreenRequest = false;
            int row = 0;
            bool changed = true;
            // Frames since the bar's last figures, and the longest time between two of them.
            uint32_t frames = 0;
            Clock::duration longest{};
            Clock::time_point lastFrame{}, since{};
            double rate = 0, lowest = 0;
        };
        State& S()
        {
            static State state;
            return state;
        }

        // Caller holds the mutex. The key to save and its value.
        std::pair<const char*, bool> Change(State& s)
        {
            s.changed = true;
            switch (s.row)
            {
            case kVsyncRow:
                s.vsync = !s.vsync;
                return { "vsync", s.vsync };
            case kUpscalerRow:
                s.upscaler = !s.upscaler;
                return { "upscaler", s.upscaler };
            case kBarRow:
                s.bar = !s.bar;
                return { "fps_bar", s.bar };
            default:
                s.fullscreen = !s.fullscreen;
                s.fullscreenRequest = true;
                return { "fullscreen", s.fullscreen };
            }
        }

        void Save(const char* key, bool on)
        {
            if (!SaveSetting(key, on ? "true" : "false"))
                Log("Settings: {} could not be saved to console_settings.ini", key);
        }

        void SetOpen(bool open)
        {
            {
                std::lock_guard lock(S().mutex);
                if (S().open == open)
                    return;
                S().open = open;
                S().changed = true;
            }
            input::HoldForHostPanel(open);
            platform::window::Wake();
        }

        // The drawing surface: a memory bitmap GDI writes text into.
        struct Surface
        {
            HDC dc = CreateCompatibleDC(nullptr);
            HBITMAP bitmap = nullptr;
            uint32_t* bits = nullptr;
            HFONT font = nullptr, small = nullptr;
            Surface()
            {
                BITMAPINFO info{};
                info.bmiHeader = { sizeof(BITMAPINFOHEADER), LONG(kWidth), -LONG(kHeight), 1, 32, BI_RGB };
                void* memory = nullptr;
                bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &memory, nullptr, 0);
                bits = static_cast<uint32_t*>(memory);
                if (!bitmap)
                    return;
                SelectObject(dc, bitmap);
                const auto make = [](int height, int weight) {
                    return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                       CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
                };
                font = make(18, FW_SEMIBOLD);
                small = make(14, FW_NORMAL);
                SetBkMode(dc, TRANSPARENT);
            }
            void Fill(int x, int y, int width, int height, COLORREF colour)
            {
                const RECT r{ x, y, x + width, y + height };
                SetDCBrushColor(dc, colour);
                FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            }
            void Text(int x, int y, const std::wstring& text, COLORREF colour, HFONT with, bool right = false)
            {
                SelectObject(dc, with);
                SetTextColor(dc, colour);
                SetTextAlign(dc, right ? TA_RIGHT : TA_LEFT);
                TextOutW(dc, x, y, text.c_str(), int(text.size()));
            }
        };
    }

    void Start(bool vsync, bool upscaler, bool frameRateBar, bool fullscreen, bool hosted)
    {
        {
            State& s = S();
            std::lock_guard lock(s.mutex);
            s.vsync = vsync;
            s.upscaler = upscaler;
            s.bar = frameRateBar;
            s.fullscreen = fullscreen;
            s.hosted = hosted;
        }
        input::SetHostPanelHandlers(Toggle, Press);
    }

    void Toggle() { SetOpen(!Open()); }

    void ToggleFrameRateBar()
    {
        bool on;
        {
            State& s = S();
            std::lock_guard lock(s.mutex);
            on = s.bar = !s.bar;
            s.changed = true;
        }
        Save("fps_bar", on);
        platform::window::Wake();
    }

    void Press(uint16_t buttons)
    {
        std::pair<const char*, bool> save{ nullptr, false };
        {
            State& s = S();
            std::lock_guard lock(s.mutex);
            if (!s.open)
                return;
            const int rows = s.hosted ? int(kFullscreenRow) : int(kRows);
            if (buttons & (kUp | kDown))
            {
                s.row = (s.row + (buttons & kUp ? rows - 1 : 1)) % rows;
                s.changed = true;
            }
            else if (buttons & (kA | kLeft | kRight))
                save = Change(s);
        }
        if (save.first)
            Save(save.first, save.second);
        if (buttons & kB)
            SetOpen(false);
        platform::window::Wake();
    }

    void SetFullscreenShown(bool fullscreen)
    {
        std::lock_guard lock(S().mutex);
        S().fullscreen = fullscreen;
        S().changed = true;
    }

    bool Open()
    {
        std::lock_guard lock(S().mutex);
        return S().open;
    }
    bool Vsync()
    {
        std::lock_guard lock(S().mutex);
        return S().vsync;
    }
    bool Upscaler()
    {
        std::lock_guard lock(S().mutex);
        return S().upscaler;
    }
    bool FrameRateBar()
    {
        std::lock_guard lock(S().mutex);
        return S().bar;
    }
    bool TakeFullscreenRequest(bool& fullscreen)
    {
        std::lock_guard lock(S().mutex);
        fullscreen = S().fullscreen;
        return std::exchange(S().fullscreenRequest, false);
    }

    void CountFrame()
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        const auto now = Clock::now();
        if (s.lastFrame != Clock::time_point{})
            s.longest = std::max(s.longest, now - s.lastFrame);
        s.lastFrame = now;
        s.frames++;
    }

    bool Render(std::vector<uint32_t>& pixels)
    {
        State& s = S();
        std::lock_guard lock(s.mutex);
        const auto now = Clock::now();
        if (s.bar && now - s.since >= std::chrono::milliseconds(500))
        {
            const double seconds = std::chrono::duration<double>(now - s.since).count();
            const double longest = std::chrono::duration<double>(s.longest).count();
            s.rate = seconds < 5 ? s.frames / seconds : 0; // the first look, or a long stop
            s.lowest = longest > 0 ? std::min(1.0 / longest, s.rate) : s.rate;
            s.frames = 0;
            s.longest = {};
            s.since = now;
            s.changed = true;
        }
        if (!s.changed)
            return false;
        s.changed = false;

        static Surface surface;
        pixels.resize(size_t(kWidth) * kHeight);
        if (!surface.bits)
            return true; // black: there is no bitmap to draw in
        constexpr COLORREF kBack = RGB(24, 26, 28), kText = RGB(240, 240, 240), kDim = RGB(160, 166, 170),
                           kGreen = RGB(110, 190, 60), kYellow = RGB(230, 180, 40), kRed = RGB(220, 70, 60);
        surface.Fill(0, 0, int(kWidth), int(kHeight), kBack);

        // The bar: a full one is the title's 60 (or whatever refresh rate the console is set to).
        const double full = std::max(1.0f, Settings().refreshRate);
        const double part = std::clamp(s.rate / full, 0.0, 1.0);
        const COLORREF colour = part >= 0.9 ? kGreen : part >= 0.45 ? kYellow : kRed;
        surface.Text(10, 4, s.rate > 0 ? std::format(L"{:.0f} FPS", s.rate) : L"-- FPS", kText, surface.small);
        surface.Text(80, 4, s.rate > 0 ? std::format(L"low {:.0f}", s.lowest) : L"low --", kDim, surface.small);
        surface.Fill(150, 9, 260, 8, RGB(60, 64, 68));
        surface.Fill(150, 9, int(260 * part), 8, colour);

        const int top = int(kBarHeight);
        surface.Text(18, top + 10, L"PC settings", kText, surface.font);
        const auto row = [&](int index, const wchar_t* name, bool on) {
            const int y = top + 42 + index * 32;
            if (s.row == index)
                surface.Fill(10, y, int(kWidth) - 20, 28, RGB(60, 110, 40));
            surface.Text(18, y + 3, name, kText, surface.font);
            surface.Text(int(kWidth) - 18, y + 3, on ? L"On" : L"Off", on ? kText : kDim, surface.font, true);
        };
        row(kVsyncRow, L"Vsync", s.vsync);
        row(kUpscalerRow, L"Smooth edges when enlarged", s.upscaler);
        row(kBarRow, L"Frame rate bar (F3)", s.bar);
        if (!s.hosted)
            row(kFullscreenRow, L"Full screen (F11)", s.fullscreen);
        surface.Text(18, top + 180, L"A / Enter: change     B / Esc: close", kDim, surface.small);
        GdiFlush();
        std::memcpy(pixels.data(), surface.bits, pixels.size() * sizeof(uint32_t));
        return true;
    }
}
