// app/window/canvas.hpp -- what the CodeBreaker window is drawn on.
//
// The painter (painter.cpp) draws every page through Canvas, in DIPs (1/96 inch), and never asks what is behind it. Each system has its own
// Graphics: Direct2D and DirectWrite or GDI+ on Windows (app/Windows/window_canvas_*.cpp), Cairo and Pango on Linux (app/Posix/window_canvas_cairo.cpp).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cb::app::window {

struct PointF {
    float x = 0, y = 0;
    PointF() = default;
    PointF(float x_, float y_) : x(x_), y(y_) {}
};
struct EdgesF {
    float left = 0, top = 0, right = 0, bottom = 0;
    EdgesF() = default;
    EdgesF(float left_, float top_, float right_, float bottom_) : left(left_), top(top_), right(right_), bottom(bottom_) {}
};
struct ColorF {   // each 0 to 1
    float r = 0, g = 0, b = 0, a = 1;
    ColorF() = default;
    ColorF(float r_, float g_, float b_, float a_ = 1) : r(r_), g(g_), b(b_), a(a_) {}
};

inline constexpr int kNormalWeight = 400, kSemiBoldWeight = 600;
enum class TextAlign : std::uint8_t { Leading, Trailing, Center };
enum class VerticalAlign : std::uint8_t { Top, Bottom, Center };

// The dashes of a line, in multiples of its width; none: a whole line.
struct Dashes {
    float on = 0, off = 0;
    explicit operator bool() const { return on > 0; }
};

// Figures of straight lines and Bezier curves.
struct Path {
    struct Step {
        PointF to, control1, control2;
        bool curve;
    };
    struct Figure {
        PointF start;
        std::vector<Step> steps;
        bool closed = false;
    };
    std::vector<Figure> figures;

    Path& from(float x, float y) { figures.push_back({PointF(x, y), {}, false}); return *this; }
    Path& line(float x, float y) { figures.back().steps.push_back({PointF(x, y), {}, {}, false}); return *this; }
    Path& curve(PointF control1, PointF control2, PointF to) { figures.back().steps.push_back({to, control1, control2, true}); return *this; }
    Path& close() { figures.back().closed = true; return *this; }
};

// How a text is set: font 0 body, 1 display, 2 icons, 3 monospace.
struct TextStyle {
    int font = 0;
    float size = 14;
    int weight = kNormalWeight;
    TextAlign align = TextAlign::Leading;
    VerticalAlign vertical = VerticalAlign::Center;
    bool wrap = false;   // (a line that does not wrap ends in an ellipsis where it is cut)
};

// Characters of a line of code in a colour of their own.
struct TextRun {
    std::uint32_t start = 0, length = 0;   // of the text's characters
    ColorF color{};
    bool bold = false;
};

class Canvas {
public:
    virtual ~Canvas() = default;

    virtual void resize(unsigned width, unsigned height) = 0;   // pixels
    // One frame, at `scale` pixels to a DIP. end() is false when the canvas is lost: make a new one.
    virtual void begin(float scale) = 0;
    virtual bool end() = 0;

    virtual void clear() = 0;   // to transparent
    virtual void set_color(ColorF color) = 0;   // of everything drawn after it
    virtual void fill_rectangle(const EdgesF& r, float radius = 0) = 0;
    virtual void draw_rectangle(const EdgesF& r, float radius, float width, Dashes dashes = {}) = 0;
    virtual void fill_ellipse(PointF center, float rx, float ry) = 0;
    virtual void draw_ellipse(PointF center, float rx, float ry, float width) = 0;
    virtual void draw_line(PointF a, PointF b, float width) = 0;
    // Part of a circle, in degrees clockwise from the top, less than a whole turn.
    virtual void draw_arc(PointF center, float radius, float from, float to, float width) = 0;
    virtual void draw_path(const Path& path, float width) = 0;
    virtual void fill_path(const Path& path) = 0;

    virtual void draw_text(const std::wstring& text, const TextStyle& style, const EdgesF& r) = 0;   // cut at the rectangle
    // One line of monospace text from its top left corner; what no run covers is in the colour set.
    virtual void draw_code(const std::wstring& line, float size, PointF at, const std::vector<TextRun>& runs) = 0;

    virtual void push_clip(const EdgesF& r, float radius = 0) = 0;
    virtual void push_alpha(float alpha) = 0;   // what is drawn until its pop() shows this much
    virtual void pop() = 0;                     // the clip or alpha pushed last

    // A picture's canvas: the frame into a PNG file.
    virtual bool save_png(const std::string& file) = 0;
};

class Graphics {
public:
    virtual ~Graphics() = default;
    virtual std::unique_ptr<Canvas> picture_canvas(unsigned width, unsigned height) = 0;   // nullptr when it cannot be made
    // The width of `text` on one line, in DIPs, its trailing spaces too.
    virtual float measure(const std::wstring& text, int font, float size, int weight) = 0;
    // Whether a font of Windows' own icons is here (Windows 10 and later); without one the painter draws them (icons.cpp).
    virtual bool has_icon_font() const = 0;
    // Whether a window's canvas can leave a place clear for the backdrop behind it.
    virtual bool see_through() const = 0;
};

// The best this computer has; nullptr: nothing to draw with.
std::unique_ptr<Graphics> make_graphics();

// One of the icons the window uses (its code in Segoe Fluent Icons), drawn with lines: `size` DIPs high in the middle of `r`, in the
// colour set. False for one it does not know.
bool draw_icon(Canvas& canvas, wchar_t code, const EdgesF& r, float size);

}  // namespace cb::app::window
