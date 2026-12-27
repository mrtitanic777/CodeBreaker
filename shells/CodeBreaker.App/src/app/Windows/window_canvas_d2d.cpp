// cb-unity: alone
// app/Windows/window_canvas_d2d.cpp -- the window's canvas with Direct2D and DirectWrite, and a picture's through WIC (window_canvas_win.hpp).
#include "app/Windows/window_canvas_win.hpp"

#include <objbase.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <map>
#include <tuple>

#include "core/env.hpp"
#include "core/fs.hpp"

namespace cb::app::window {

namespace {

class D2dGraphics;

D2D1_POINT_2F d2d(PointF p) { return D2D1::Point2F(p.x, p.y); }
D2D1_RECT_F d2d(const EdgesF& r) { return D2D1::RectF(r.left, r.top, r.right, r.bottom); }
D2D1_COLOR_F d2d(const ColorF& c) { return D2D1::ColorF(c.r, c.g, c.b, c.a); }

struct FormatKey {
    int font, size10, weight, align, vertical;
    bool wrap;
    bool operator<(const FormatKey& o) const {
        return std::tie(font, size10, weight, align, vertical, wrap) < std::tie(o.font, o.size10, o.weight, o.align, o.vertical, o.wrap);
    }
};

D2D1_RENDER_TARGET_PROPERTIES target_properties(D2D1_RENDER_TARGET_TYPE type) {
    return D2D1::RenderTargetProperties(type, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
}

class D2dCanvas : public Canvas {
public:
    D2dCanvas(D2dGraphics& graphics, ComPtr<ID2D1RenderTarget> target) : graphics_(graphics), target_(std::move(target)) {
        target_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), brush_.put());
    }

    void resize(UINT, UINT) override {}
    void begin(float scale) override {
        target_->SetDpi(96.0f * scale, 96.0f * scale);
        target_->BeginDraw();
        target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    }
    bool end() override {
        run_brushes_.clear();
        layers_.clear();
        return SUCCEEDED(target_->EndDraw());
    }

    void clear() override { target_->Clear(D2D1::ColorF(0, 0, 0, 0)); }
    void set_color(ColorF color) override { brush_->SetColor(d2d(color)); }
    void fill_rectangle(const EdgesF& r, float radius) override {
        if (radius > 0) target_->FillRoundedRectangle(D2D1::RoundedRect(d2d(r), radius, radius), brush_.get());
        else target_->FillRectangle(d2d(r), brush_.get());
    }
    void draw_rectangle(const EdgesF& r, float radius, float width, Dashes dashes) override;
    void fill_ellipse(PointF center, float rx, float ry) override { target_->FillEllipse(D2D1::Ellipse(d2d(center), rx, ry), brush_.get()); }
    void draw_ellipse(PointF center, float rx, float ry, float width) override { target_->DrawEllipse(D2D1::Ellipse(d2d(center), rx, ry), brush_.get(), width); }
    void draw_line(PointF a, PointF b, float width) override { target_->DrawLine(d2d(a), d2d(b), brush_.get(), width); }
    void draw_arc(PointF center, float radius, float from, float to, float width) override;
    void draw_path(const Path& path, float width) override {
        if (const ComPtr<ID2D1PathGeometry> g = geometry(path, D2D1_FIGURE_BEGIN_HOLLOW)) target_->DrawGeometry(g.get(), brush_.get(), width);
    }
    void fill_path(const Path& path) override {
        if (const ComPtr<ID2D1PathGeometry> g = geometry(path, D2D1_FIGURE_BEGIN_FILLED)) target_->FillGeometry(g.get(), brush_.get());
    }
    void draw_text(const std::wstring& text, const TextStyle& style, const EdgesF& r) override;
    void draw_code(const std::wstring& line, float size, PointF at, const std::vector<TextRun>& runs) override;
    void push_clip(const EdgesF& r, float radius) override;
    void push_alpha(float alpha) override {
        target_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), alpha), nullptr);
        layers_.push_back(true);
    }
    void pop() override {
        if (layers_.back()) target_->PopLayer();
        else target_->PopAxisAlignedClip();
        layers_.pop_back();
    }
    bool save_png(const std::string&) override { return false; }

private:
    ComPtr<ID2D1PathGeometry> geometry(const Path& path, D2D1_FIGURE_BEGIN begin) const;
    // A brush for a run of a line (a text layout takes a brush per colour, and the one of set_color changes).
    ID2D1SolidColorBrush* run_brush(const ColorF& c);

    D2dGraphics& graphics_;
    ComPtr<ID2D1RenderTarget> target_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    std::vector<std::pair<ColorF, ComPtr<ID2D1SolidColorBrush>>> run_brushes_;
    std::vector<bool> layers_;   // what pop() ends: a layer, or a straight clip
};

class D2dWindowCanvas final : public D2dCanvas {
public:
    D2dWindowCanvas(D2dGraphics& graphics, ComPtr<ID2D1HwndRenderTarget> target) : D2dCanvas(graphics, up(target)), window_(std::move(target)) {}
    void resize(UINT width, UINT height) override { window_->Resize(D2D1::SizeU(width, height)); }

private:
    static ComPtr<ID2D1RenderTarget> up(const ComPtr<ID2D1HwndRenderTarget>& target) {
        ComPtr<ID2D1RenderTarget> out;
        *out.put() = target.get();
        target->AddRef();
        return out;
    }
    ComPtr<ID2D1HwndRenderTarget> window_;
};

class D2dPictureCanvas final : public D2dCanvas {
public:
    D2dPictureCanvas(D2dGraphics& graphics, ComPtr<ID2D1RenderTarget> target, ComPtr<IWICImagingFactory> wic, ComPtr<IWICBitmap> bitmap)
        : D2dCanvas(graphics, std::move(target)), wic_(std::move(wic)), bitmap_(std::move(bitmap)) {}

    bool save_png(const std::string& file) override {
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> encoder;
        ComPtr<IWICBitmapFrameEncode> frame;
        ComPtr<IPropertyBag2> bag;
        ComPtr<IWICFormatConverter> converter;
        UINT width = 0, height = 0;
        if (FAILED(bitmap_->GetSize(&width, &height))) return false;
        if (FAILED(wic_->CreateStream(stream.put())) || FAILED(stream->InitializeFromFilename(fs::from_text(file).c_str(), GENERIC_WRITE))) return false;
        if (FAILED(wic_->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) || FAILED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache))) return false;
        if (FAILED(encoder->CreateNewFrame(frame.put(), bag.put())) || FAILED(frame->Initialize(bag.get()))) return false;
        if (FAILED(frame->SetSize(width, height))) return false;
        WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
        if (FAILED(frame->SetPixelFormat(&format))) return false;
        if (FAILED(wic_->CreateFormatConverter(converter.put())) ||
            FAILED(converter->Initialize(bitmap_.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
            return false;
        return SUCCEEDED(frame->WriteSource(converter.get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
    }

private:
    ComPtr<IWICImagingFactory> wic_;
    ComPtr<IWICBitmap> bitmap_;
};

class D2dGraphics final : public WindowsGraphics {
public:
    D2dGraphics() {
        D2D1_FACTORY_OPTIONS options{};
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), &options, reinterpret_cast<void**>(factory_.put())))) factory_.reset();
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(write_.put())))) write_.reset();
        if (!write_) return;
        write_->GetSystemFontCollection(fonts_.put(), FALSE);
        families_[0] = pick({L"Segoe UI Variable Text", L"Segoe UI"});
        families_[1] = pick({L"Segoe UI Variable Display", L"Segoe UI"});
        families_[2] = pick({L"Segoe Fluent Icons", L"Segoe MDL2 Assets"});
        families_[3] = pick({L"Cascadia Mono", L"Consolas", L"Courier New"});
        has_icons_ = has(families_[2].c_str());
    }
    bool ok() const { return factory_ && write_; }
    ID2D1Factory* d2d() const { return factory_.get(); }
    IDWriteFactory* dwrite() const { return write_.get(); }

    std::unique_ptr<Canvas> window_canvas(HWND window, UINT width, UINT height) override {
        ComPtr<ID2D1HwndRenderTarget> target;
        if (FAILED(factory_->CreateHwndRenderTarget(target_properties(D2D1_RENDER_TARGET_TYPE_DEFAULT), D2D1::HwndRenderTargetProperties(window, D2D1::SizeU(width, height)), target.put())))
            return nullptr;
        return std::make_unique<D2dWindowCanvas>(*this, std::move(target));
    }

    std::unique_ptr<Canvas> picture_canvas(UINT width, UINT height) override {
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return nullptr;
        ComPtr<IWICImagingFactory> wic;
        ComPtr<IWICBitmap> bitmap;
        ComPtr<ID2D1RenderTarget> target;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))) ||
            FAILED(wic->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, bitmap.put())) ||
            FAILED(factory_->CreateWicBitmapRenderTarget(bitmap.get(), target_properties(D2D1_RENDER_TARGET_TYPE_SOFTWARE), target.put())))
            return nullptr;
        return std::make_unique<D2dPictureCanvas>(*this, std::move(target), std::move(wic), std::move(bitmap));
    }

    float measure(const std::wstring& text, int font, float size, int weight) override {
        const ComPtr<IDWriteTextLayout> layout = lay_out(text, {font, size, weight, TextAlign::Leading, VerticalAlign::Top, false});
        DWRITE_TEXT_METRICS m{};
        if (layout) layout->GetMetrics(&m);
        return m.widthIncludingTrailingWhitespace;
    }
    bool has_icon_font() const override { return has_icons_; }
    bool see_through() const override { return true; }

    ComPtr<IDWriteTextLayout> lay_out(const std::wstring& text, const TextStyle& style) {
        ComPtr<IDWriteTextLayout> layout;
        if (IDWriteTextFormat* f = format(style)) write_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), f, 8000.0f, 100.0f, layout.put());
        return layout;
    }

    IDWriteTextFormat* format(const TextStyle& s) {
        const FormatKey key{s.font, static_cast<int>(std::lround(s.size * 10)), s.weight, static_cast<int>(s.align), static_cast<int>(s.vertical), s.wrap};
        const auto it = formats_.find(key);
        if (it != formats_.end()) return it->second.get();
        ComPtr<IDWriteTextFormat> f;
        if (FAILED(write_->CreateTextFormat(families_[s.font].c_str(), nullptr, static_cast<DWRITE_FONT_WEIGHT>(s.weight), DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, s.size,
                                            L"en-us", f.put())))
            return nullptr;
        f->SetTextAlignment(s.align == TextAlign::Center ? DWRITE_TEXT_ALIGNMENT_CENTER : s.align == TextAlign::Trailing ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
        f->SetParagraphAlignment(s.vertical == VerticalAlign::Center ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : s.vertical == VerticalAlign::Bottom ? DWRITE_PARAGRAPH_ALIGNMENT_FAR : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        f->SetWordWrapping(s.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        if (!s.wrap) {
            ComPtr<IDWriteInlineObject> sign;
            if (SUCCEEDED(write_->CreateEllipsisTrimmingSign(f.get(), sign.put()))) {
                const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                f->SetTrimming(&trimming, sign.get());
            }
        }
        IDWriteTextFormat* raw = f.get();
        formats_[key] = std::move(f);
        return raw;
    }

private:
    bool has(const wchar_t* family) const {
        UINT32 index = 0;
        BOOL exists = FALSE;
        return fonts_ && SUCCEEDED(fonts_->FindFamilyName(family, &index, &exists)) && exists;
    }
    std::wstring pick(std::initializer_list<const wchar_t*> names) const {
        for (const wchar_t* n : names)
            if (has(n)) return n;
        return *(names.end() - 1);
    }

    ComPtr<ID2D1Factory> factory_;
    ComPtr<IDWriteFactory> write_;
    ComPtr<IDWriteFontCollection> fonts_;
    std::map<FormatKey, ComPtr<IDWriteTextFormat>> formats_;
    std::wstring families_[4];
    bool has_icons_ = false;
};

void D2dCanvas::draw_rectangle(const EdgesF& r, float radius, float width, Dashes dashes) {
    ComPtr<ID2D1StrokeStyle> style;
    if (dashes) {
        const float pattern[2] = {dashes.on, dashes.off};
        const D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER, 10.0f,
                                                                            D2D1_DASH_STYLE_CUSTOM, 0.0f);
        graphics_.d2d()->CreateStrokeStyle(sp, pattern, 2, style.put());
    }
    if (radius > 0) target_->DrawRoundedRectangle(D2D1::RoundedRect(d2d(r), radius, radius), brush_.get(), width, style.get());
    else target_->DrawRectangle(d2d(r), brush_.get(), width, style.get());
}

void D2dCanvas::draw_arc(PointF center, float radius, float from, float to, float width) {
    const auto point = [&](float degrees) {
        const float rad = (degrees - 90.0f) * 3.14159265f / 180.0f;
        return D2D1::Point2F(center.x + radius * std::cos(rad), center.y + radius * std::sin(rad));
    };
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(graphics_.d2d()->CreatePathGeometry(path.put())) || FAILED(path->Open(sink.put()))) return;
    sink->BeginFigure(point(from), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(point(to), D2D1::SizeF(radius, radius), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, to - from > 180.0f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    if (SUCCEEDED(sink->Close())) target_->DrawGeometry(path.get(), brush_.get(), width);
}

ComPtr<ID2D1PathGeometry> D2dCanvas::geometry(const Path& path, D2D1_FIGURE_BEGIN begin) const {
    ComPtr<ID2D1PathGeometry> out;
    ComPtr<ID2D1GeometrySink> sink;
    if (path.figures.empty() || FAILED(graphics_.d2d()->CreatePathGeometry(out.put())) || FAILED(out->Open(sink.put()))) return {};
    for (const Path::Figure& f : path.figures) {
        sink->BeginFigure(d2d(f.start), begin);
        for (const Path::Step& s : f.steps) {
            if (s.curve) sink->AddBezier(D2D1::BezierSegment(d2d(s.control1), d2d(s.control2), d2d(s.to)));
            else sink->AddLine(d2d(s.to));
        }
        sink->EndFigure(f.closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    }
    if (FAILED(sink->Close())) return {};
    return out;
}

void D2dCanvas::draw_text(const std::wstring& text, const TextStyle& style, const EdgesF& r) {
    if (IDWriteTextFormat* f = graphics_.format(style)) target_->DrawText(text.c_str(), static_cast<UINT32>(text.size()), f, d2d(r), brush_.get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

ID2D1SolidColorBrush* D2dCanvas::run_brush(const ColorF& c) {
    for (const auto& [color, brush] : run_brushes_)
        if (color.r == c.r && color.g == c.g && color.b == c.b && color.a == c.a) return brush.get();
    ComPtr<ID2D1SolidColorBrush> made;
    if (FAILED(target_->CreateSolidColorBrush(d2d(c), made.put()))) return brush_.get();
    run_brushes_.emplace_back(c, std::move(made));
    return run_brushes_.back().second.get();
}

void D2dCanvas::draw_code(const std::wstring& line, float size, PointF at, const std::vector<TextRun>& runs) {
    const ComPtr<IDWriteTextLayout> layout = graphics_.lay_out(line, {3, size, kNormalWeight, TextAlign::Leading, VerticalAlign::Top, false});
    if (!layout) return;
    for (const TextRun& run : runs) {
        const DWRITE_TEXT_RANGE range{run.start, run.length};
        layout->SetDrawingEffect(run_brush(run.color), range);
        if (run.bold) layout->SetFontWeight(DWRITE_FONT_WEIGHT_SEMI_BOLD, range);
    }
    target_->DrawTextLayout(d2d(at), layout.get(), brush_.get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
}

void D2dCanvas::push_clip(const EdgesF& r, float radius) {
    if (radius > 0) {
        ComPtr<ID2D1RoundedRectangleGeometry> shape;
        graphics_.d2d()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(d2d(r), radius, radius), shape.put());
        target_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), shape.get()), nullptr);
    } else {
        target_->PushAxisAlignedClip(d2d(r), D2D1_ANTIALIAS_MODE_ALIASED);
    }
    layers_.push_back(radius > 0);
}

}  // namespace

std::unique_ptr<WindowsGraphics> make_direct2d_graphics() {
    if (LoadLibraryW(L"d2d1.dll") == nullptr || LoadLibraryW(L"dwrite.dll") == nullptr) return nullptr;   // (the 32-bit program binds them only when they are called)
    auto made = std::make_unique<D2dGraphics>();
    if (!made->ok()) return nullptr;
    return made;
}

std::unique_ptr<WindowsGraphics> make_windows_graphics() {
    if (!env::flag("CB_OLD_WINDOWS"))
        if (std::unique_ptr<WindowsGraphics> best = make_direct2d_graphics()) return best;
    return make_gdiplus_graphics();
}

std::unique_ptr<Graphics> make_graphics() { return make_windows_graphics(); }

}  // namespace cb::app::window
