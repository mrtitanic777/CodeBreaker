// cb-unity: alone
// app/Windows/window_canvas_gdiplus.cpp -- the window's canvas with GDI+, which every Windows has from XP on (window_canvas_win.hpp). A frame
// is drawn into a bitmap in memory and copied to the window at its end.
#include "app/Windows/window_canvas_win.hpp"

#include <objidl.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <map>
#include <tuple>

namespace Gdiplus {   // (its headers call min and max, which NOMINMAX takes away)
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>

namespace cb::app::window {

namespace {

namespace gp = Gdiplus;

struct FontKey {
    int font, size100;
    bool bold;
    bool operator<(const FontKey& o) const { return std::tie(font, size100, bold) < std::tie(o.font, o.size100, o.bold); }
};

// The fonts, and what sets texts: shared by the canvases and the measurements.
class Fonts {
public:
    Fonts() {
        for (int i : {0, 1}) families_[i] = pick({L"Segoe UI", L"Tahoma", L"Microsoft Sans Serif", L"Arial"});
        families_[3] = pick({L"Consolas", L"Lucida Console", L"Courier New"});
        semibold_ = pick({L"Segoe UI Semibold"});
    }

    const gp::Font* get(int font, float size, bool bold) {
        std::unique_ptr<gp::Font>& f = fonts_[FontKey{font, static_cast<int>(std::lround(size * 100)), bold}];
        if (!f) {
            const bool own_weight = bold && font < 2 && semibold_ && families_[0] && same_family_as_body();   // (Segoe UI has its semibold as a family)
            const gp::FontFamily* family = own_weight ? semibold_.get() : families_[font].get();
            if (family == nullptr) family = gp::FontFamily::GenericSansSerif();
            f = std::make_unique<gp::Font>(family, size, bold && !own_weight ? gp::FontStyleBold : gp::FontStyleRegular, gp::UnitPixel);
        }
        return f.get();
    }

    // The way every text is set: GDI+'s typographic one, which adds no space of its own around a text.
    static std::unique_ptr<gp::StringFormat> format(bool wrap) {
        auto f = std::make_unique<gp::StringFormat>(gp::StringFormat::GenericTypographic());
        INT flags = f->GetFormatFlags() & ~(gp::StringFormatFlagsLineLimit | gp::StringFormatFlagsNoClip);
        flags |= gp::StringFormatFlagsMeasureTrailingSpaces;
        if (!wrap) flags |= gp::StringFormatFlagsNoWrap | gp::StringFormatFlagsNoClip;
        f->SetFormatFlags(flags);
        f->SetTrimming(wrap ? gp::StringTrimmingNone : gp::StringTrimmingEllipsisCharacter);
        return f;
    }

    float measure(const std::wstring& text, int font, float size, bool bold) {
        gp::RectF box;
        const auto f = format(false);
        f->SetTrimming(gp::StringTrimmingNone);
        scratch_.SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);
        scratch_.MeasureString(text.c_str(), static_cast<INT>(text.size()), get(font, size, bold), gp::PointF(0, 0), f.get(), &box);
        return box.Width;
    }

private:
    static std::unique_ptr<gp::FontFamily> pick(std::initializer_list<const wchar_t*> names) {
        for (const wchar_t* n : names) {
            auto family = std::make_unique<gp::FontFamily>(n);
            if (family->IsAvailable()) return family;
        }
        return nullptr;
    }
    bool same_family_as_body() const {
        wchar_t name[LF_FACESIZE] = {};
        return families_[0]->GetFamilyName(name) == gp::Ok && std::wstring(name) == L"Segoe UI";
    }

    std::unique_ptr<gp::FontFamily> families_[4], semibold_;
    std::map<FontKey, std::unique_ptr<gp::Font>> fonts_;
    gp::Bitmap scratch_bitmap_{1, 1, PixelFormat32bppPARGB};
    gp::Graphics scratch_{&scratch_bitmap_};
};

class GdiPlusCanvas final : public Canvas {
public:
    // For `window`, or for a picture when there is none.
    GdiPlusCanvas(Fonts& fonts, HWND window, UINT width, UINT height) : fonts_(fonts), window_(window) { resize(width, height); }
    ~GdiPlusCanvas() override { release(); }

    bool ok() const { return bitmap_ != nullptr; }

    void resize(UINT width, UINT height) override {
        release();
        width_ = static_cast<int>(width);
        height_ = static_cast<int>(height);
        if (window_ == nullptr) {
            bitmap_ = std::make_unique<gp::Bitmap>(width_, height_, PixelFormat32bppPARGB);
            return;
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof info.bmiHeader;
        info.bmiHeader.biWidth = width_;
        info.bmiHeader.biHeight = -height_;   // (top row first)
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        memory_ = CreateCompatibleDC(nullptr);
        section_ = CreateDIBSection(memory_, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (section_ == nullptr) return;
        before_ = SelectObject(memory_, section_);
        bitmap_ = std::make_unique<gp::Bitmap>(width_, height_, width_ * 4, PixelFormat32bppRGB, static_cast<BYTE*>(bits));
    }

    void begin(float scale) override {
        g_ = std::make_unique<gp::Graphics>(bitmap_.get());
        g_->SetSmoothingMode(gp::SmoothingModeAntiAlias);
        g_->SetPixelOffsetMode(gp::PixelOffsetModeHalf);   // (whole numbers are the edges of pixels, as in Direct2D)
        g_->SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);
        g_->ScaleTransform(scale, scale);
        alpha_ = 1;
    }
    bool end() override {
        if (!g_) return false;
        g_->Flush(gp::FlushIntentionSync);
        g_.reset();
        saved_.clear();
        if (window_ == nullptr) return true;
        const HDC dc = GetDC(window_);
        const BOOL copied = BitBlt(dc, 0, 0, width_, height_, memory_, 0, 0, SRCCOPY);
        ReleaseDC(window_, dc);
        return copied != FALSE;
    }

    void clear() override { g_->Clear(gp::Color(0, 0, 0, 0)); }
    void set_color(D2D1_COLOR_F color) override { color_ = color; }

    void fill_rectangle(const D2D1_RECT_F& r, float radius) override {
        const gp::SolidBrush brush(ink());
        if (radius > 0) {
            gp::GraphicsPath path;
            rounded(path, r, radius);
            g_->FillPath(&brush, &path);
        } else {
            g_->FillRectangle(&brush, box(r));
        }
    }
    void draw_rectangle(const D2D1_RECT_F& r, float radius, float width, Dashes dashes) override {
        gp::Pen pen(ink(), width);
        if (dashes) {
            const gp::REAL pattern[2] = {dashes.on, dashes.off};
            pen.SetDashPattern(pattern, 2);
        }
        gp::GraphicsPath path;
        if (radius > 0) rounded(path, r, radius);
        else path.AddRectangle(box(r));
        g_->DrawPath(&pen, &path);
    }
    void fill_ellipse(D2D1_POINT_2F c, float rx, float ry) override {
        const gp::SolidBrush brush(ink());
        g_->FillEllipse(&brush, c.x - rx, c.y - ry, 2 * rx, 2 * ry);
    }
    void draw_ellipse(D2D1_POINT_2F c, float rx, float ry, float width) override {
        const gp::Pen pen(ink(), width);
        g_->DrawEllipse(&pen, c.x - rx, c.y - ry, 2 * rx, 2 * ry);
    }
    void draw_line(D2D1_POINT_2F a, D2D1_POINT_2F b, float width) override {
        const gp::Pen pen(ink(), width);
        g_->DrawLine(&pen, a.x, a.y, b.x, b.y);
    }
    void draw_arc(D2D1_POINT_2F c, float radius, float from, float to, float width) override {
        const gp::Pen pen(ink(), width);
        g_->DrawArc(&pen, c.x - radius, c.y - radius, 2 * radius, 2 * radius, from - 90, to - from);   // (GDI+ counts from the right)
    }
    void draw_path(const Path& path, float width) override {
        gp::GraphicsPath shape;
        add(shape, path);
        const gp::Pen pen(ink(), width);
        g_->DrawPath(&pen, &shape);
    }
    void fill_path(const Path& path) override {
        gp::GraphicsPath shape;
        add(shape, path);
        const gp::SolidBrush brush(ink());
        g_->FillPath(&brush, &shape);
    }

    void draw_text(const std::wstring& text, const TextStyle& style, const D2D1_RECT_F& r) override {
        if (r.right - r.left < 1 || r.bottom - r.top < 1) return;   // (GDI+ takes no width for no limit)
        const gp::SolidBrush brush(ink());
        std::unique_ptr<gp::StringFormat>& f = formats_[std::make_tuple(static_cast<int>(style.align), static_cast<int>(style.vertical), style.wrap)];
        if (!f) {
            f = Fonts::format(style.wrap);
            f->SetAlignment(style.align == DWRITE_TEXT_ALIGNMENT_CENTER ? gp::StringAlignmentCenter : style.align == DWRITE_TEXT_ALIGNMENT_TRAILING ? gp::StringAlignmentFar : gp::StringAlignmentNear);
            f->SetLineAlignment(style.vertical == DWRITE_PARAGRAPH_ALIGNMENT_CENTER ? gp::StringAlignmentCenter : style.vertical == DWRITE_PARAGRAPH_ALIGNMENT_FAR ? gp::StringAlignmentFar : gp::StringAlignmentNear);
        }
        g_->DrawString(text.c_str(), static_cast<INT>(text.size()), fonts_.get(style.font, style.size, style.weight >= DWRITE_FONT_WEIGHT_SEMI_BOLD), box(r), f.get(), &brush);
    }

    // Every character of a monospace font is as wide as the next, so each run starts where its characters are.
    void draw_code(const std::wstring& line, float size, D2D1_POINT_2F at, const std::vector<TextRun>& runs) override {
        if (advance_size_ != size) {
            advance_ = fonts_.measure(L"MMMMMMMMMM", 3, size, false) / 10;
            advance_size_ = size;
        }
        const auto format = Fonts::format(false);
        format->SetTrimming(gp::StringTrimmingNone);
        const auto piece = [&](std::size_t from, std::size_t to, const D2D1_COLOR_F& color, bool bold) {
            while (from < to && line[from] == L' ') ++from;
            if (from >= to) return;
            const gp::SolidBrush brush(ink(color));
            g_->DrawString(line.c_str() + from, static_cast<INT>(to - from), fonts_.get(3, size, bold), gp::PointF(at.x + static_cast<float>(from) * advance_, at.y), format.get(), &brush);
        };
        std::size_t done = 0;
        for (const TextRun& run : runs) {
            const std::size_t from = std::max<std::size_t>(run.start, done), to = std::min<std::size_t>(line.size(), std::size_t{run.start} + run.length);
            if (from >= to) continue;
            piece(done, from, color_, false);
            piece(from, to, run.color, run.bold);
            done = to;
        }
        piece(done, line.size(), color_, false);
    }

    void push_clip(const D2D1_RECT_F& r, float radius) override {
        saved_.push_back({g_->Save(), alpha_});
        if (radius > 0) {
            gp::GraphicsPath path;
            rounded(path, r, radius);
            g_->SetClip(&path, gp::CombineModeIntersect);
        } else {
            g_->SetClip(box(r), gp::CombineModeIntersect);
        }
    }
    // (Each thing drawn is that much clearer, not the group as one: things that cover each other show through while a page fades.)
    void push_alpha(float alpha) override {
        saved_.push_back({g_->Save(), alpha_});
        alpha_ *= alpha;
    }
    void pop() override {
        g_->Restore(saved_.back().first);
        alpha_ = saved_.back().second;
        saved_.pop_back();
    }

    bool save_png(const std::wstring& file) override {
        static constexpr CLSID kPng = {0x557CF406, 0x1A04, 0x11D3, {0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E}};
        return bitmap_->Save(file.c_str(), &kPng, nullptr) == gp::Ok;
    }

private:
    void release() {
        g_.reset();
        bitmap_.reset();
        if (memory_ != nullptr) {
            if (before_ != nullptr) SelectObject(memory_, before_);
            DeleteDC(memory_);
        }
        if (section_ != nullptr) DeleteObject(section_);
        memory_ = nullptr;
        section_ = nullptr;
        before_ = nullptr;
    }
    gp::Color ink() const { return ink(color_); }
    gp::Color ink(const D2D1_COLOR_F& c) const {
        const auto byte = [](float v) { return static_cast<BYTE>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
        return gp::Color(byte(c.a * alpha_), byte(c.r), byte(c.g), byte(c.b));
    }
    static gp::RectF box(const D2D1_RECT_F& r) { return gp::RectF(r.left, r.top, r.right - r.left, r.bottom - r.top); }
    static void rounded(gp::GraphicsPath& path, const D2D1_RECT_F& r, float radius) {
        const float d = 2 * std::min({radius, (r.right - r.left) / 2, (r.bottom - r.top) / 2});
        if (d <= 0) return;
        path.AddArc(r.left, r.top, d, d, 180, 90);
        path.AddArc(r.right - d, r.top, d, d, 270, 90);
        path.AddArc(r.right - d, r.bottom - d, d, d, 0, 90);
        path.AddArc(r.left, r.bottom - d, d, d, 90, 90);
        path.CloseFigure();
    }
    static void add(gp::GraphicsPath& out, const Path& path) {
        for (const Path::Figure& f : path.figures) {
            out.StartFigure();
            D2D1_POINT_2F at = f.start;
            for (const Path::Step& s : f.steps) {
                if (s.curve) out.AddBezier(at.x, at.y, s.control1.x, s.control1.y, s.control2.x, s.control2.y, s.to.x, s.to.y);
                else out.AddLine(at.x, at.y, s.to.x, s.to.y);
                at = s.to;
            }
            if (f.closed) out.CloseFigure();
        }
    }

    Fonts& fonts_;
    HWND window_;
    int width_ = 0, height_ = 0;
    HDC memory_ = nullptr;
    HBITMAP section_ = nullptr;
    HGDIOBJ before_ = nullptr;
    std::unique_ptr<gp::Bitmap> bitmap_;
    std::unique_ptr<gp::Graphics> g_;
    std::map<std::tuple<int, int, bool>, std::unique_ptr<gp::StringFormat>> formats_;
    std::vector<std::pair<gp::GraphicsState, float>> saved_;
    D2D1_COLOR_F color_{0, 0, 0, 1};
    float alpha_ = 1, advance_ = 0, advance_size_ = 0;
};

class GdiPlusGraphics final : public Graphics {
public:
    GdiPlusGraphics() {
        gp::GdiplusStartupInput input;
        if (gp::GdiplusStartup(&token_, &input, nullptr) == gp::Ok) fonts_ = std::make_unique<Fonts>();
    }
    ~GdiPlusGraphics() override {
        if (!fonts_) return;
        fonts_.reset();
        gp::GdiplusShutdown(token_);
    }
    bool ok() const { return fonts_ != nullptr; }

    std::unique_ptr<Canvas> window_canvas(HWND window, UINT width, UINT height) override { return made(window, width, height); }
    std::unique_ptr<Canvas> picture_canvas(UINT width, UINT height) override { return made(nullptr, width, height); }
    float measure(const std::wstring& text, int font, float size, int weight) override { return fonts_->measure(text, font, size, weight >= DWRITE_FONT_WEIGHT_SEMI_BOLD); }
    bool has_icon_font() const override { return false; }   // (GDI+ is for the Windows without one)
    bool see_through() const override { return false; }

private:
    std::unique_ptr<Canvas> made(HWND window, UINT width, UINT height) {
        auto canvas = std::make_unique<GdiPlusCanvas>(*fonts_, window, width, height);
        if (!canvas->ok()) return nullptr;
        return canvas;
    }
    ULONG_PTR token_ = 0;
    std::unique_ptr<Fonts> fonts_;
};

}  // namespace

std::unique_ptr<Graphics> make_gdiplus_graphics() {
    if (LoadLibraryW(L"gdiplus.dll") == nullptr) return nullptr;
    auto made = std::make_unique<GdiPlusGraphics>();
    if (!made->ok()) return nullptr;
    return made;
}

}  // namespace cb::app::window
