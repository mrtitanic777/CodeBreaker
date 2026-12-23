// app/Windows/window_canvas_win.hpp -- what the CodeBreaker window is drawn on (Windows only).
//
// The painter (window_render_win.cpp) draws every page through Canvas, in DIPs (1/96 inch), and never asks what is behind it. Two sets
// of Graphics are: Direct2D and DirectWrite (window_canvas_d2d.cpp; Windows 7 and later), and GDI+ (window_canvas_gdiplus.cpp), which
// every Windows from XP on has. The d2d1.h structures (points, rectangles, colours) are plain data and are the vocabulary of both.
#pragma once

#include <d2d1.h>
#include <dwrite.h>
#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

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

// The dashes of a line, in multiples of its width; none: a whole line.
struct Dashes {
    float on = 0, off = 0;
    explicit operator bool() const { return on > 0; }
};

// Figures of straight lines and Bezier curves.
struct Path {
    struct Step {
        D2D1_POINT_2F to, control1, control2;
        bool curve;
    };
    struct Figure {
        D2D1_POINT_2F start;
        std::vector<Step> steps;
        bool closed = false;
    };
    std::vector<Figure> figures;

    Path& from(float x, float y) { figures.push_back({D2D1::Point2F(x, y), {}, false}); return *this; }
    Path& line(float x, float y) { figures.back().steps.push_back({D2D1::Point2F(x, y), {}, {}, false}); return *this; }
    Path& curve(D2D1_POINT_2F control1, D2D1_POINT_2F control2, D2D1_POINT_2F to) { figures.back().steps.push_back({to, control1, control2, true}); return *this; }
    Path& close() { figures.back().closed = true; return *this; }
};

// How a text is set: font 0 body, 1 display, 2 icons, 3 monospace.
struct TextStyle {
    int font = 0;
    float size = 14;
    int weight = DWRITE_FONT_WEIGHT_NORMAL;
    DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING;
    DWRITE_PARAGRAPH_ALIGNMENT vertical = DWRITE_PARAGRAPH_ALIGNMENT_CENTER;
    bool wrap = false;   // (a line that does not wrap ends in an ellipsis where it is cut)
};

// Characters of a line of code in a colour of their own.
struct TextRun {
    std::uint32_t start = 0, length = 0;   // UTF-16 units
    D2D1_COLOR_F color{};
    bool bold = false;
};

class Canvas {
public:
    virtual ~Canvas() = default;

    virtual void resize(UINT width, UINT height) = 0;   // pixels
    // One frame, at `scale` pixels to a DIP. end() is false when the canvas is lost: make a new one.
    virtual void begin(float scale) = 0;
    virtual bool end() = 0;

    virtual void clear() = 0;   // to transparent
    virtual void set_color(D2D1_COLOR_F color) = 0;   // of everything drawn after it
    virtual void fill_rectangle(const D2D1_RECT_F& r, float radius = 0) = 0;
    virtual void draw_rectangle(const D2D1_RECT_F& r, float radius, float width, Dashes dashes = {}) = 0;
    virtual void fill_ellipse(D2D1_POINT_2F center, float rx, float ry) = 0;
    virtual void draw_ellipse(D2D1_POINT_2F center, float rx, float ry, float width) = 0;
    virtual void draw_line(D2D1_POINT_2F a, D2D1_POINT_2F b, float width) = 0;
    // Part of a circle, in degrees clockwise from the top, less than a whole turn.
    virtual void draw_arc(D2D1_POINT_2F center, float radius, float from, float to, float width) = 0;
    virtual void draw_path(const Path& path, float width) = 0;
    virtual void fill_path(const Path& path) = 0;

    virtual void draw_text(const std::wstring& text, const TextStyle& style, const D2D1_RECT_F& r) = 0;   // cut at the rectangle
    // One line of monospace text from its top left corner; what no run covers is in the colour set.
    virtual void draw_code(const std::wstring& line, float size, D2D1_POINT_2F at, const std::vector<TextRun>& runs) = 0;

    virtual void push_clip(const D2D1_RECT_F& r, float radius = 0) = 0;
    virtual void push_alpha(float alpha) = 0;   // what is drawn until its pop() shows this much
    virtual void pop() = 0;                     // the clip or alpha pushed last

    // A picture's canvas: the frame into a PNG file.
    virtual bool save_png(const std::wstring& file) = 0;
};

class Graphics {
public:
    virtual ~Graphics() = default;
    virtual std::unique_ptr<Canvas> window_canvas(HWND window, UINT width, UINT height) = 0;   // nullptr when it cannot be made
    virtual std::unique_ptr<Canvas> picture_canvas(UINT width, UINT height) = 0;
    // The width of `text` on one line, in DIPs, its trailing spaces too.
    virtual float measure(const std::wstring& text, int font, float size, int weight) = 0;
    // Whether a font of Windows' own icons is here (Windows 10 and later); without one the painter draws them (window_icons_win.cpp).
    virtual bool has_icon_font() const = 0;
    // Whether a window's canvas can leave a place clear for the backdrop behind it.
    virtual bool see_through() const = 0;
};

std::unique_ptr<Graphics> make_direct2d_graphics();   // nullptr where Windows does not have it
std::unique_ptr<Graphics> make_gdiplus_graphics();
// The best this computer has: Direct2D, else GDI+ (CB_OLD_WINDOWS=1: GDI+). nullptr: neither.
std::unique_ptr<Graphics> make_graphics();

// One of the icons the window uses (its code in Segoe Fluent Icons), drawn with lines: `size` DIPs high in the middle of `r`, in the
// colour set. False for one it does not know.
bool draw_icon(Canvas& canvas, wchar_t code, const D2D1_RECT_F& r, float size);

}  // namespace cb::app::window
