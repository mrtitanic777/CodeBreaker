// app/Windows/window_icons_win.cpp -- the window's icons drawn with lines, for a Windows without an icon font of its own (before
// Windows 10). Each is known by its code in Segoe Fluent Icons and is drawn here on a grid of 20 by 20.
#include "app/Windows/window_canvas_win.hpp"

#include <algorithm>

namespace cb::app::window {

namespace {

struct Pen {
    Canvas& canvas;
    float x, y, unit, width;

    D2D1_POINT_2F at(float px, float py) const { return D2D1::Point2F(x + px * unit, y + py * unit); }
    // The points joined by straight lines: {x0, y0, x1, y1, ...}.
    Path shape(std::initializer_list<float> points, bool closed) const {
        Path path;
        for (const float* p = points.begin(); p + 1 < points.end(); p += 2) {
            const D2D1_POINT_2F to = at(p[0], p[1]);
            if (path.figures.empty()) path.from(to.x, to.y);
            else path.line(to.x, to.y);
        }
        if (closed) path.close();
        return path;
    }
    void line(std::initializer_list<float> points) const { canvas.draw_path(shape(points, false), width); }
    void outline(std::initializer_list<float> points) const { canvas.draw_path(shape(points, true), width); }
    void solid(std::initializer_list<float> points) const { canvas.fill_path(shape(points, true)); }
    void circle(float cx, float cy, float r) const { canvas.draw_ellipse(at(cx, cy), r * unit, r * unit, width); }
    void dot(float cx, float cy, float r) const { canvas.fill_ellipse(at(cx, cy), r * unit, r * unit); }
    void arc(float cx, float cy, float r, float from, float to) const { canvas.draw_arc(at(cx, cy), r * unit, from, to, width); }
    D2D1_RECT_F box(float x0, float y0, float x1, float y1) const {
        const D2D1_POINT_2F a = at(x0, y0), b = at(x1, y1);
        return D2D1::RectF(a.x, a.y, b.x, b.y);
    }
};

}  // namespace

bool draw_icon(Canvas& canvas, wchar_t code, const D2D1_RECT_F& r, float size) {
    const float unit = size / 20.0f;
    const Pen p{canvas, (r.left + r.right - size) / 2, (r.top + r.bottom - size) / 2, unit, std::max(1.0f, size / 15.0f)};
    switch (code) {
        case L'\xE70D': p.line({3, 7, 10, 14, 17, 7}); return true;     // chevrons: down, up, right
        case L'\xE70E': p.line({3, 13, 10, 6, 17, 13}); return true;
        case L'\xE76C': p.line({7, 3, 14, 10, 7, 17}); return true;
        case L'\x25B8': p.solid({6, 4, 15, 10, 6, 16}); return true;    // small triangles
        case L'\x25B4': p.solid({5, 13, 10, 7, 15, 13}); return true;
        case L'\x25BE': p.solid({5, 7, 10, 13, 15, 7}); return true;
        case L'\x25C2': p.solid({14, 4, 5, 10, 14, 16}); return true;
        case L'\xE710': p.line({10, 2, 10, 18}); p.line({2, 10, 18, 10}); return true;   // plus
        case L'\xE711':                                                                  // cancel, and the title bar's close
        case L'\xE8BB': p.line({3, 3, 17, 17}); p.line({17, 3, 3, 17}); return true;
        case L'\xE921': p.line({2, 10.5f, 18, 10.5f}); return true;                      // the title bar's minimize, maximize, restore
        case L'\xE922': p.outline({3, 3, 17, 3, 17, 17, 3, 17}); return true;
        case L'\xE923': p.outline({2, 6, 14, 6, 14, 18, 2, 18}); p.line({6, 6, 6, 2, 18, 2, 18, 14, 14, 14}); return true;
        case L'\xE713':                                                                  // settings: a cogwheel
            p.circle(10, 10, 2.8f);
            p.circle(10, 10, 6.2f);
            p.line({10, 3.8f, 10, 1.2f}); p.line({10, 16.2f, 10, 18.8f}); p.line({3.8f, 10, 1.2f, 10}); p.line({16.2f, 10, 18.8f, 10});
            p.line({5.6f, 5.6f, 3.8f, 3.8f}); p.line({14.4f, 5.6f, 16.2f, 3.8f}); p.line({5.6f, 14.4f, 3.8f, 16.2f}); p.line({14.4f, 14.4f, 16.2f, 16.2f});
            return true;
        case L'\xE71A': p.outline({4, 4, 16, 4, 16, 16, 4, 16}); return true;            // stop
        case L'\xE768': p.outline({5, 3, 16.5f, 10, 5, 17}); return true;                // play
        case L'\xE71C': p.line({2, 5.5f, 18, 5.5f}); p.line({5, 10, 15, 10}); p.line({8, 14.5f, 12, 14.5f}); return true;   // filter
        case L'\xE721': p.circle(12, 8, 5.4f); p.line({8.1f, 11.9f, 2.5f, 17.5f}); return true;                             // search
        case L'\xE72B': p.line({18, 10, 2.5f, 10}); p.line({9, 3.5f, 2.5f, 10, 9, 16.5f}); return true;                     // back
        case L'\xE72C': p.arc(10, 10, 7, 60, 360); p.line({16.4f, 2.4f, 16.4f, 6.8f, 12, 6.8f}); return true;               // again
        case L'\xE73E': p.line({2.5f, 10.5f, 7.5f, 15.5f, 17.5f, 5}); return true;                                          // check mark
        case L'\xE756':                                                                                                    // console
            canvas.draw_rectangle(p.box(1.5f, 3.5f, 18.5f, 16.5f), 1.5f * unit, p.width);
            p.line({4.5f, 7, 7.5f, 9.8f, 4.5f, 12.6f});
            p.line({9.5f, 13, 14, 13});
            return true;
        case L'\xE7BA': p.outline({10, 2, 18.8f, 17.5f, 1.2f, 17.5f}); p.line({10, 7.5f, 10, 12.5f}); p.dot(10, 14.9f, 0.95f); return true;   // warning
        case L'\xEA39': p.circle(10, 10, 8); p.line({7, 7, 13, 13}); p.line({13, 7, 7, 13}); return true;                                     // error
        case L'\xE7FC':                                                                                                                      // game controller
            canvas.draw_rectangle(p.box(1, 5, 19, 15), 4.8f * unit, p.width);
            p.line({6, 7.8f, 6, 12.2f});
            p.line({3.8f, 10, 8.2f, 10});
            p.dot(12.8f, 11.4f, 1.1f);
            p.dot(15.4f, 8.6f, 1.1f);
            return true;
        case L'\xE8B7': p.outline({1.5f, 4, 8, 4, 10, 6.5f, 18.5f, 6.5f, 18.5f, 16.5f, 1.5f, 16.5f}); return true;                             // folder
        case L'\xE838': p.line({1.8f, 16, 1.8f, 4, 7.5f, 4, 9.5f, 6.5f, 15.5f, 6.5f, 15.5f, 9}); p.outline({1.8f, 16, 5, 9, 18.8f, 9, 15.6f, 16}); return true;   // open folder
        case L'\xE8A5':                                                                                                                      // documents
        case L'\xE7C3':
        case L'\xE8E5':
            p.outline({3.5f, 1.5f, 12, 1.5f, 16.5f, 6, 16.5f, 18.5f, 3.5f, 18.5f});
            p.line({12, 1.5f, 12, 6, 16.5f, 6});
            if (code == L'\xE8A5') { p.line({6.5f, 10, 13.5f, 10}); p.line({6.5f, 14, 13.5f, 14}); }
            if (code == L'\xE8E5') { p.line({10, 16, 10, 9.5f}); p.line({7.2f, 12.2f, 10, 9.5f, 12.8f, 12.2f}); }
            return true;
        case L'\xE8C8': p.outline({2.5f, 6, 12.5f, 6, 12.5f, 18.5f, 2.5f, 18.5f}); p.line({7, 6, 7, 1.5f, 17.5f, 1.5f, 17.5f, 14, 12.5f, 14}); return true;       // copy
        case L'\xE898': p.line({10, 14, 10, 2}); p.line({5, 7, 10, 2, 15, 7}); p.line({3, 17.5f, 17, 17.5f}); return true;                    // take in
        case L'\xE8B5': p.line({1, 10, 14, 10}); p.line({9, 5, 14, 10, 9, 15}); p.line({18, 4, 18, 16}); return true;   // convert: an arrow to a line
        case L'\xE90F': {                                                                                                                    // tools: a spanner
            p.arc(13.6f, 6.4f, 4.4f, 78, 372);
            p.line({14.5f, 2.1f, 14.5f, 5.5f, 17.9f, 5.5f});
            const Path handle = p.shape({10, 8.6f, 2.6f, 16, 4, 17.4f, 11.4f, 10}, false);
            canvas.draw_path(handle, p.width);
            return true;
        }
        case L'\xE943':                                                                                                                      // code: braces
            p.line({7.5f, 3, 5, 3.6f, 5, 8.6f, 2.8f, 10, 5, 11.4f, 5, 16.4f, 7.5f, 17});
            p.line({12.5f, 3, 15, 3.6f, 15, 8.6f, 17.2f, 10, 15, 11.4f, 15, 16.4f, 12.5f, 17});
            return true;
        case L'\xE945': p.outline({11.5f, 1.5f, 4.5f, 11, 9.3f, 11, 7.8f, 18.5f, 15.5f, 8.2f, 10.4f, 8.2f}); return true;                     // attached: a bolt
        case L'\xE9D9': p.line({1, 10, 5.5f, 10, 8, 3.5f, 12, 16.5f, 14.5f, 10, 19, 10}); return true;                                       // checked: a pulse
        case L'\xECA5':                                                                                                                      // board: tiles
            for (const float x : {2.0f, 11.5f})
                for (const float y : {2.0f, 11.5f}) canvas.draw_rectangle(p.box(x, y, x + 6.5f, y + 6.5f), 0, p.width);
            return true;
        default: return false;
    }
}

}  // namespace cb::app::window
