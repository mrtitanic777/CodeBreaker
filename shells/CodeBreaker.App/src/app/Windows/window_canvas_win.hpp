// app/Windows/window_canvas_win.hpp -- the two things the CodeBreaker window (app/window/canvas.hpp) can be drawn with on Windows: Direct2D and
// DirectWrite (window_canvas_d2d.cpp; Windows 7 and later), and GDI+ (window_canvas_gdiplus.cpp), which every Windows from XP on has.
#pragma once

#include <d2d1.h>
#include <dwrite.h>
#include <windows.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "app/window/canvas.hpp"

namespace cb::app::window {

// A COM interface pointer that releases itself.
template <class T>
class ComPtr {
public:
    ComPtr() = default;
    ComPtr(const ComPtr& o) : p_(o.p_) { if (p_) p_->AddRef(); }
    ComPtr(ComPtr&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
    ComPtr& operator=(ComPtr o) noexcept { std::swap(p_, o.p_); return *this; }
    ~ComPtr() { reset(); }
    void reset() { if (p_) { p_->Release(); p_ = nullptr; } }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    T** put() { reset(); return &p_; }
    explicit operator bool() const { return p_ != nullptr; }

private:
    T* p_ = nullptr;
};

class WindowsGraphics : public Graphics {
public:
    virtual std::unique_ptr<Canvas> window_canvas(HWND window, UINT width, UINT height) = 0;   // nullptr when it cannot be made
};

std::unique_ptr<WindowsGraphics> make_direct2d_graphics();   // nullptr where Windows does not have it
std::unique_ptr<WindowsGraphics> make_gdiplus_graphics();
// The best this computer has: Direct2D, else GDI+ (CB_OLD_WINDOWS=1: GDI+). nullptr: neither. (make_graphics() is this one.)
std::unique_ptr<WindowsGraphics> make_windows_graphics();

}  // namespace cb::app::window
