// XuiHtmlElement: 17559 dash.xex's XuiHtml library (statically linked; XuiHtmlRegister 0x92240A30 registers
// XuiHtmlElement on XuiElement (FUN_92240870), XuiHtmlPresenter (FUN_9223FBE0) and XuiHtmlControl on XuiControl
// (FUN_92240990)), ported from the console's code. Every rule below names the function it comes from; what is not
// read is a TODO.
//
// The pipeline (CXuiHtmlElement):
//   _SetText 0x92245590 -> FUN_92243C38: a changed Text is parsed by CHtmlReader (FUN_92241B10) into an element
//     tree under a root element (flags 0x44); the reader's output buffer keeps the text runs' characters.
//   first render -> FUN_922439D0: the root gets the default style (CHtmlStyle::CreateFont(default typeface, 14,
//     0x62), colour 0xFF000000, shadow colour 0xFFFFFFFF, flags | 0x500) and the tree's InitResources (vtable +4)
//     makes each element's style.
//   layout -> FUN_92243B90 (on a size change, OnSize 0x922453E0, or a new text): the root's UpdateLayoutInfo
//     (vtable +0x10: text runs measure themselves) and FUN_92241C10: CHtmlLayoutRect {0, 0, w, h} lays the tree out.
//   render -> CXuiHtmlPresenter::OnRender 0x922455F8 / FUN_92245298: the root's Render (vtable +0xC) with the clip
//     {0, 0, w, h} and the TeletypeCount (negative: all).
//
// Element fields (CHtmlElement, FUN_92239F00) are named by their offsets in the comments: +4 flags (1 block, 2 text
// run, 4 not laid out itself (its children are), 8 not laid out nor drawn, 0x10 a line break, 0x40 clipped /
// culled), +0x30 x, +0x34 y, +0x38 w, +0x3C h (relative to the block that laid it out), +0x40 / +0x44 the measured
// width / height, +0x50 the font's descent, +0x2C the element's CHtmlStyle.

#include "xui/html.h"

#include "xui/assets.h"
#include "xui/element.h"
#include "xui/font.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace xui
{
    namespace
    {
        using U16 = std::u16string;

        constexpr int kOk = 0;
        constexpr int kFail = -1;       // E_FAIL 0x80004005
        constexpr int kUnexpected = -2; // E_UNEXPECTED 0x8000FFFF

        U16 FromUtf8(const std::string& s)
        {
            U16 out;
            for (size_t i = 0; i < s.size();)
            {
                uint32_t c = uint8_t(s[i]);
                const int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
                c &= extra == 3 ? 0x07 : extra == 2 ? 0x0F : extra == 1 ? 0x1F : 0x7F;
                i++;
                for (int k = 0; k < extra && i < s.size(); k++, i++)
                    c = c << 6 | (uint8_t(s[i]) & 0x3F);
                if (c >= 0x10000)
                {
                    c -= 0x10000;
                    out += char16_t(0xD800 + (c >> 10));
                    out += char16_t(0xDC00 + (c & 0x3FF));
                }
                else
                    out += char16_t(c);
            }
            return out;
        }

        std::string ToUtf8(const U16& s)
        {
            std::string out;
            for (size_t i = 0; i < s.size(); i++)
            {
                uint32_t c = s[i];
                if (c >= 0xD800 && c < 0xDC00 && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000)
                    c = 0x10000 + ((c - 0xD800) << 10) + (s[++i] - 0xDC00);
                if (c < 0x80)
                    out += char(c);
                else if (c < 0x800)
                {
                    out += char(0xC0 | (c >> 6));
                    out += char(0x80 | (c & 0x3F));
                }
                else if (c < 0x10000)
                {
                    out += char(0xE0 | (c >> 12));
                    out += char(0x80 | ((c >> 6) & 0x3F));
                    out += char(0x80 | (c & 0x3F));
                }
                else
                {
                    out += char(0xF0 | (c >> 18));
                    out += char(0x80 | ((c >> 12) & 0x3F));
                    out += char(0x80 | ((c >> 6) & 0x3F));
                    out += char(0x80 | (c & 0x3F));
                }
            }
            return out;
        }

        char16_t Lower(char16_t c) { return c >= u'A' && c <= u'Z' ? char16_t(c + 32) : c; } // _wcsicmp / towlower
        bool IEquals(const U16& a, const char* b)
        {
            const size_t n = std::strlen(b);
            if (a.size() != n)
                return false;
            for (size_t i = 0; i < n; i++)
                if (Lower(a[i]) != Lower(char16_t(uint8_t(b[i]))))
                    return false;
            return true;
        }
        bool IsHtmlSpace(char16_t c) { return c == u' ' || c == u'\t' || c == u'\r' || c == u'\n'; }

        // _wtoi (FUN_9281CFD0): leading white space, a sign, decimal digits.
        int WToI(const U16& s, size_t* end = nullptr)
        {
            size_t i = 0;
            while (i < s.size() && (s[i] == u' ' || (s[i] >= 9 && s[i] <= 13)))
                i++;
            bool neg = false;
            if (i < s.size() && (s[i] == u'-' || s[i] == u'+'))
                neg = s[i++] == u'-';
            int64_t v = 0;
            const size_t digits = i;
            while (i < s.size() && s[i] >= u'0' && s[i] <= u'9')
                v = std::min<int64_t>(v * 10 + (s[i++] - u'0'), INT_MAX);
            if (end)
                *end = i == digits ? 0 : i; // wcstol: no digits -> the end is the start
            return int(neg ? -v : v);
        }

        // CHtmlAttribute::GetColorValue 0x922391C8: swscanf(value, L"#%x") (FUN_9281B530), ORed with 0xFF000000;
        // false unless a field was read. GetColorWithAlphaValue 0x92239238: the same without the alpha.
        bool ParseColor(const U16& s, uint32_t& out, bool withAlpha)
        {
            if (s.empty() || s[0] != u'#')
                return false;
            size_t i = 1;
            while (i < s.size() && (s[i] == u' ' || (s[i] >= 9 && s[i] <= 13)))
                i++;
            bool neg = false;
            if (i < s.size() && (s[i] == u'-' || s[i] == u'+'))
                neg = s[i++] == u'-';
            if (i + 1 < s.size() && s[i] == u'0' && (s[i + 1] == u'x' || s[i + 1] == u'X'))
                i += 2;
            uint32_t v = 0;
            size_t digits = 0;
            for (; i < s.size(); i++, digits++)
            {
                const char16_t c = s[i];
                const int d = c >= u'0' && c <= u'9' ? c - u'0' : c >= u'a' && c <= u'f' ? c - u'a' + 10 :
                              c >= u'A' && c <= u'F' ? c - u'A' + 10 : -1;
                if (d < 0)
                    break;
                v = v << 4 | uint32_t(d);
            }
            if (digits == 0)
                return false;
            if (neg)
                v = uint32_t(0) - v;
            out = withAlpha ? v : v | 0xFF000000u;
            return true;
        }

        // CHtmlDimension (type 0 none, 1 pixels, 2 percent; value), Parse 0x92239498: wcstol(s, &end, 10) (FUN_9281C0F0);
        // type 2 when the number is followed by '%', else 1; a negative value is 0. An empty string leaves it.
        struct Dim { int type = 0, value = 0; };
        void ParseDim(Dim& d, const U16& s)
        {
            if (s.empty())
                return;
            size_t end = 0;
            const int v = WToI(s, &end);
            d.value = v < 0 ? 0 : v;
            d.type = end < s.size() && s[end] == u'%' ? 2 : 1;
        }

        // ---- Fonts (XuiCreateFont 0x922275E0, XuiGetFontMetrics 0x92225E00) ----

        // An XUIFONT: a typeface ("" = XUI's default typeface, _XuiGetDefaultTypeface), a size in points (the same size
        // an XuiText's PointSize passes) and XUI's style bits (style & 0xE: 4 bold, 2 italic, 8).
        struct XFont
        {
            std::string typeface;
            float size = 0;
            uint32_t style = 0;
            float PixelsPerEm() const { return size * 96.0f / 72.0f; } // as the runtime's XuiText (element.cpp)
            bool Bold() const { return (style & 4) != 0; }
        };

        // XUIFontMetrics as CHtml reads it: [0] the line height, ceil (XuiGetFontMetrics: ceil(XUIFONT+0x34)), [2]
        // the descent, floored when <= 0 (GdipFontRenderer::GetFontMetrics 0x92229D18 [2] = GdipFont+0x20 =
        // XGdipGetFontMaxDescent 0x9222F058 x 0.125 = size x hhea descender / unitsPerEm, negative). Not modelled:
        // the fallback typeface's metrics GdipFont::Init 0x9222A6E0 takes the larger of.
        struct FontMetrics
        {
            float lineHeight = 0, descent = 0;
        };

        FontMetrics MetricsOf(Assets& assets, const XFont& font)
        {
            Font& f = assets.TypefaceFont(font.typeface);
            const float ppem = font.PixelsPerEm();
            FontMetrics m;
            m.lineHeight = std::ceil(f.LineHeight(ppem, font.Bold()));
            const float d = ppem * float(f.Descent()) / float(f.UnitsPerEm());
            m.descent = d <= 0.0f ? std::floor(d) : std::ceil(d);
            return m;
        }

        int Advance(Assets& assets, const XFont& font, char16_t c)
        {
            Font& f = assets.FontFor(font.typeface, c);
            return f.PixelAdvance(f.GlyphIndex(c), font.PixelsPerEm(), font.Bold());
        }

        // XuiMeasureText 0x922290D8 with flags 0x30 (one line, no wrap) in {0, 0, 32768, 32768} (CHtmlTextRunElement::
        // Measure 0x9223BC30): the height is lines x CalculateLineSpacing(0) + 1 (FUN_92228DF8: one line, the spacing
        // ceil(LH)); the width is the line's (XUIFONT::GetLine as element.cpp models it: trailing spaces do not count).
        void MeasureRun(Assets& assets, const XFont& font, const char16_t* text, int count, int& w, int& h)
        {
            int width = 0, trailing = 0;
            for (int i = 0; i < count; i++)
            {
                const int a = Advance(assets, font, text[i]);
                width += a;
                trailing = text[i] == u' ' || text[i] == 0x3000 ? trailing + a : 0;
            }
            w = width - trailing;
            h = int(MetricsOf(assets, font).lineHeight) + 1;
        }

        // ---- Styles ----

        // CHtmlStyle (0x58 bytes, FUN_92239588): +0 flags (1 font, 2..0x10 the HTML style bits it sets, 0x20 size,
        // 0x40 name, 0x80 drop shadow, 0x100 colour, 0x200 background, 0x400 shadow colour, 0x800 / 0x1000 alignment).
        struct Style
        {
            uint32_t flags = 0;
            XFont font;             // +4
            bool hasName = false;   // +8
            U16 name;
            uint32_t color = 0;     // +0xC
            uint32_t size = 0;      // +0x10
            uint32_t bgColor = 0;   // +0x14
            uint32_t shadow = 0;    // +0x18
            uint32_t align = 0;     // +0x1C
        };

        // The style stack's current state (CHtmlStyleEffectiveState 0x92239518, stack +0x1C .. +0x54).
        struct State
        {
            bool hasFont = false;
            XFont font;                    // +0x1C
            FontMetrics metrics;           // +0x20
            uint32_t flags = 0;            // +0x38: HTML style bits (2 plain, 4 bold, 8 italic, 0x10 underline)
            uint32_t size = 0;             // +0x3C
            bool hasName = false;          // +0x40 (null: the default typeface)
            U16 name;
            uint32_t color = 0xFFFFFFFF;   // +0x44
            uint32_t shadow = 0xFF000000;  // +0x48
            uint32_t draw = 0;             // +0x4C: XUI text flags (1 drop shadow)
            uint32_t align = 0;            // +0x50: 1 left, 2 centre, 4 right, 8 top, 0x10 middle, 0x20 bottom
        };

        struct StyleStack
        {
            State state;
            std::vector<State> saved; // CHtmlStyle +0x20 keeps the state its push replaced (FUN_9223CCB8)

            // FUN_9223CCB8.
            void Push(Assets& assets, const Style& s)
            {
                saved.push_back(state);
                if (s.flags & 1)
                {
                    state.hasFont = true;
                    state.font = s.font;
                    state.metrics = MetricsOf(assets, s.font);
                }
                if (s.flags & 2)
                    state.flags = 2;
                if (s.flags & 4)
                    state.flags |= 4;
                if (s.flags & 8)
                    state.flags |= 8;
                if (s.flags & 0x10)
                    state.flags |= 0x10;
                if (s.flags & 0x20)
                    state.size = s.size;
                if (s.flags & 0x40)
                {
                    state.hasName = s.hasName;
                    state.name = s.name;
                }
                if (s.flags & 0x100)
                    state.color = s.color;
                if (s.flags & 0x80)
                    state.draw |= 1;
                if (s.flags & 0x400)
                    state.shadow = s.shadow;
                if (s.flags & 0x800)
                    state.align = (state.align & ~7u) | (s.align & 7);
                if (s.flags & 0x1000)
                    state.align = (state.align & ~0x38u) | (s.align & 0x38);
            }
            // FUN_9223CE28.
            void Pop()
            {
                state = saved.back();
                saved.pop_back();
            }
        };

        // CHtmlStyle::CreateFont 0x9223B478: XuiCreateFont(size, name, XUI style: HTML 4 -> 4, 8 -> 2, 0x10 -> 8), again
        // with the default typeface when that fails; then size (+0x10) = size, flags = `flags` | 1 (replacing them),
        // the name kept with flag 0x40. XuiCreateFont fails for a size under 1 and clamps it to 150 (0x92227604,
        // 0x92227674). The typeface lookup (_XuiLookupTypeface) failing falls back to the default typeface, which
        // Assets::TypefaceFont does for an unknown name.
        bool CreateFont(Style& s, const U16* name, uint32_t size, uint32_t flags)
        {
            float points = float(size);
            if (points < 1.0f)
                return false;
            points = std::min(points, 150.0f);
            uint32_t xstyle = 0;
            if (flags & 4)
                xstyle = 4;
            if (flags & 8)
                xstyle |= 2;
            if (flags & 0x10)
                xstyle |= 8;
            s.font = XFont{ name ? ToUtf8(*name) : std::string(), points, xstyle };
            s.size = size;
            s.flags = flags | 1;
            if (flags & 0x40)
            {
                s.hasName = name != nullptr;
                s.name = name ? *name : U16();
            }
            return true;
        }

        // ---- The element tree ----

        enum class Kind
        {
            kGeneric, kRoot, kText, kBr, kFont, kBold, kItalic, kUnderline, kDropShadow, kBig, kSmall, kBody,
            kTable, kTr, kTd, kP, kDiv, kH, kSkip, kImg,
        };

        struct HNode
        {
            Kind kind = Kind::kGeneric;
            uint32_t flags = 4; // FUN_92239F00
            bool hasTag = false;
            U16 tag;
            std::vector<std::pair<U16, U16>> attrs;
            HNode *parent = nullptr, *first = nullptr, *last = nullptr, *next = nullptr, *prev = nullptr;
            std::unique_ptr<Style> style; // +0x2C

            int x = 0, y = 0, w = 0, h = 0;      // +0x30 .. +0x3C
            int mw = 0, mh = 0, m48 = 0, m4c = 0; // +0x40 .. +0x4C
            int desc = 0;                         // +0x50
            int contentH = 0, contentW = 0;       // +0x54, +0x58
            int scroll = 0;                       // +0x5C
            uint32_t valign60 = 0;                // +0x60 (an IMG's align)
            HNode* rowspanOwner = nullptr;         // +0x64

            // Text runs (0x74 bytes, vtable 0x92019C38): the characters [start, end) of the reader's buffer.
            int start = 0, end = 0;
            HNode* splitNext = nullptr; // +0x68: the run its line break split off (FUN_92240FB8)
            XFont runFont;             // +0x6C
            int skip = 0;              // +0x70: leading white space skipped at a line's start

            // FONT (0x78 bytes, vtable 0x92019C90): its attributes (OnOpen 0x9223B8E0), indices into attrs or -1.
            int aName = -1, aSize = -1, aColor = -1, aShadow = -1;
            // BODY (vtable 0x9201A218, OnOpen 0x9223C538).
            int aText = -1, aBgColor = -1;

            // Blocks (FUN_922404E8: flags 0x41): +0x80 align / valign bits (OnOpen 0x9223C8D0 when +0x84), +0x88 an
            // H's font size.
            uint32_t align80 = 0;
            bool parseAlign84 = false;
            uint32_t hSize88 = 0;

            // TABLE (0xB4, FUN_92240648), TR (0xA4, FUN_92240720), TD (0xB0, FUN_92240780).
            HNode* link88 = nullptr;  // TR: its table; TD: its row; TABLE: its first row
            HNode* next8c = nullptr;  // TR: the next row; TD: the next cell
            HNode* first90 = nullptr; // TR: its first cell
            int rowCount = 0;        // TABLE +0x8C
            int colCount = 0;        // TABLE +0x90
            int cellCount = 0;       // TR +0x94 (the colspans' sum)
            Dim widthDim, heightDim; // TABLE +0x94 / +0x9C, TR - / +0x98, TD +0x90 / +0x98
            std::vector<Dim> cols;   // TABLE +0xA4
            int autoCols = 0;        // TABLE +0xA8
            int remaining = 0;       // TABLE +0xAC
            int colspan = 1, rowspan = 1, col = 0; // TD +0xA0, +0xA4, +0xA8
            int aBg = -1;            // TABLE +0xB0, TR +0xA0, TD +0xAC: bgcolor

            // IMG (0x84 bytes, vtable 0x92019BE8, FUN_92240440): +0x68 its image, +0x6C its src attribute, +0x70 /
            // +0x78 width / height ({type 1 pixels / 2 percent, value}, sub_92239498), +0x80 teletype.
            const Image* image = nullptr;
            int aSrc = -1;
            Dim imgW, imgH;
            bool teletype = false;

            const U16* Attr(int i) const { return i >= 0 ? &attrs[size_t(i)].second : nullptr; }
            bool IsTag(const char* name) const { return hasTag && IEquals(tag, name); }
        };
    }

    struct HtmlDocument
    {
        std::string source;
        U16 buffer; // CHtmlReader's output buffer: the text runs' characters
        std::vector<std::unique_ptr<HNode>> pool;
        HNode* root = nullptr;
        bool inited = false, initFailed = false, laidOut = false;
        int width = -1, height = -1;

        HNode* NewNode()
        {
            pool.push_back(std::make_unique<HNode>());
            return pool.back().get();
        }
        void Clear()
        {
            buffer.clear();
            pool.clear();
            root = nullptr;
            inited = initFailed = laidOut = false;
        }
    };

    namespace
    {
        void LinkLast(HNode* parent, HNode* n)
        {
            n->parent = parent;
            if (!parent->last)
                parent->first = n;
            else
            {
                parent->last->next = n;
                n->prev = parent->last;
            }
            parent->last = n;
        }

        // The tag table at 0x92019638 (FUN_9223B740, 0x23 names, compared with _wcsicmp); any other tag is a plain
        // CHtmlElement (FUN_92239F00, flags 4).
        void MakeElement(HNode* n, const U16& tag)
        {
            struct Entry { const char* name; Kind kind; };
            static const Entry kTags[] = {
                { "body", Kind::kBody }, { "font", Kind::kFont }, { "b", Kind::kBold }, { "i", Kind::kItalic },
                { "u", Kind::kUnderline }, { "ds", Kind::kDropShadow }, { "big", Kind::kBig },
                { "small", Kind::kSmall }, { "a", Kind::kGeneric }, { "img", Kind::kImg }, { "br", Kind::kBr },
                { "table", Kind::kTable }, { "tr", Kind::kTr }, { "td", Kind::kTd }, { "li", Kind::kGeneric },
                { "ul", Kind::kGeneric }, { "ol", Kind::kGeneric }, { "h1", Kind::kH }, { "h2", Kind::kH },
                { "h3", Kind::kH }, { "h4", Kind::kH }, { "h5", Kind::kH }, { "h6", Kind::kH }, { "p", Kind::kP },
                { "div", Kind::kDiv }, { "span", Kind::kGeneric }, { "strong", Kind::kBold },
                { "em", Kind::kItalic }, { "dfn", Kind::kItalic }, { "var", Kind::kItalic },
                { "cite", Kind::kItalic }, { "ins", Kind::kUnderline }, { "script", Kind::kSkip },
                { "style", Kind::kSkip }, { "head", Kind::kSkip },
            };
            n->kind = Kind::kGeneric;
            n->flags = 4;
            for (const Entry& e : kTags)
                if (IEquals(tag, e.name))
                {
                    n->kind = e.kind;
                    break;
                }
            switch (n->kind)
            {
            case Kind::kBr: n->flags = 0x10; break;     // FUN_922413A8
            case Kind::kSkip: n->flags = 0xC; break;    // FUN_922413F8 (script, style, head)
            case Kind::kImg: n->flags = 0x60; break;    // FUN_92240440
            case Kind::kTable: case Kind::kTr: case Kind::kTd: case Kind::kP: case Kind::kDiv: case Kind::kH:
                n->flags = 0x41;                        // FUN_922404E8
                n->parseAlign84 = true;
                break;
            default: break;
            }
            if (n->kind == Kind::kH)
            {
                // FUN_92241738 .. FUN_92241918: h1 20, h2 18, h3 16, h4 14, h5 12, h6 10.
                static const uint32_t kSizes[] = { 20, 18, 16, 14, 12, 10 };
                n->hSize88 = kSizes[std::clamp(int(tag[1]) - '1', 0, 5)];
            }
            // TODO: a (CHtmlAElement, vtable 0x9201A268: href / name / id 0x9223C688, link colours 0x9223E490, hover),
            // li / ul / ol (CHtmlLiElement / CHtmlOlElement: list blocks with bullets, 0x9223AFC0 / 0x9223B0D8,
            // GetMargins 0x9223B0A8, GetBaseHeight 0x9223AFA8) and span (vtable 0x92019F60: its style attribute,
            // 0x9223C768 / 0x9223F600) are plain elements here.
        }

        // CHtmlReader (0x9223FDB0; Init 0x9223D2E0, ReadNext 0x92241A58).
        struct Reader
        {
            const U16& src;
            HtmlDocument& doc;
            size_t pos = 0;
            std::vector<HNode*> stack; // +0x18: the open elements
            bool prevSpace = false;   // +0x3C
            bool pre = false;         // +0x38 (TODO: not set by any tag ported here)

            char16_t Peek(size_t at = 0) const { return pos + at < src.size() ? src[pos + at] : u'\0'; }

            // FUN_92239A88: "&#" + up to 4 decimal digits + ';', or amp; lt; gt; quot; nbsp; (the table at
            // 0x92019750, _wcsnicmp; nbsp is U+00A0).
            bool Entity(char16_t& c, size_t& length) const
            {
                if (Peek(1) == u'#')
                {
                    int16_t v = 0;
                    size_t n = 0;
                    while (Peek(2 + n) != u';')
                    {
                        const char16_t d = Peek(2 + n);
                        if (d < u'0' || d > u'9' || n > 3)
                            return false;
                        v = int16_t(v * 10 + (d - u'0'));
                        n++;
                    }
                    c = char16_t(v);
                    length = 3 + n;
                    return true;
                }
                static const std::pair<const char*, char16_t> kNames[] = {
                    { "amp;", u'&' }, { "lt;", u'<' }, { "gt;", u'>' }, { "quot;", u'"' }, { "nbsp;", 0xA0 } };
                for (const auto& [name, ch] : kNames)
                {
                    const size_t n = std::strlen(name);
                    bool match = true;
                    for (size_t i = 0; i < n && match; i++)
                        match = Lower(Peek(1 + i)) == char16_t(uint8_t(name[i]));
                    if (match)
                    {
                        c = ch;
                        length = n + 1;
                        return true;
                    }
                }
                return false;
            }

            // GetNextChar 0x92239B98: an entity as its character, CR LF and LF as a space; `append` adds the character
            // to the buffer. False at the end.
            bool Next(char16_t& c, bool append)
            {
                const char16_t p = Peek();
                if (p == 0)
                {
                    c = 0;
                    return false;
                }
                size_t length = 0;
                if (p == u'&' && Entity(c, length))
                    pos += length;
                else if (p == u'\r')
                {
                    // The console neither moves nor sets the character for a CR without an LF (0x92239C14: return 1),
                    // and its readers then never get past it; here it is read as a space, as a CR LF is.
                    c = u' ';
                    pos += Peek(1) == u'\n' ? 2 : 1;
                }
                else if (p == u'\n')
                {
                    c = u' ';
                    pos++;
                }
                else
                {
                    c = p;
                    pos++;
                }
                if (append)
                    doc.buffer.push_back(c);
                return true;
            }
            void Skip(int n)
            {
                char16_t c;
                for (int i = 0; i < n; i++)
                    Next(c, false);
            }
            void SkipWhitespace() // 0x92239D50
            {
                while (IsHtmlSpace(Peek()))
                    Skip(1);
            }

            // ReadComment 0x92239DB8: past "<!--" to the next "-->", else to just past the first '>'.
            int ReadComment()
            {
                // TODO: the decompiler drops SkipChars' count at 0x92239DE0; 4 ("<!--") is taken here.
                Skip(4);
                size_t afterFirstGt = 0;
                char16_t c;
                while (Next(c, false))
                {
                    if (c == u'-' && Peek() == u'-' && Peek(1) == u'>')
                    {
                        Skip(2);
                        return kOk;
                    }
                    if (c == u'>' && afterFirstGt == 0)
                        afterFirstGt = pos;
                }
                if (afterFirstGt != 0)
                    pos = afterFirstGt;
                return kOk;
            }
            int ReadProcessingInstruction() // 0x92239E98
            {
                Skip(2);
                char16_t c;
                do
                    if (!Next(c, false))
                        return kFail;
                while (c != u'>');
                return kOk;
            }

            // FUN_92240A70: characters up to the next '<'; outside `pre`, white space after white space is dropped.
            int ReadText()
            {
                const size_t start = doc.buffer.size();
                char16_t c;
                while (Peek() != u'<')
                {
                    if (!Next(c, false))
                        break;
                    const bool space = IsHtmlSpace(c);
                    if (pre || !prevSpace || !space)
                        doc.buffer.push_back(c);
                    prevSpace = space;
                }
                const size_t end = doc.buffer.size();
                if (end == start)
                    return kOk;
                doc.buffer.push_back(0);
                HNode* run = doc.NewNode(); // flags 0x42, vtable 0x92019C38
                run->kind = Kind::kText;
                run->flags = 0x42;
                run->start = int(start);
                run->end = int(end);
                LinkLast(stack.back(), run);
                return kOk;
            }

            // ReadAttribute 0x9223FE88: a name of letters, digits, '_', ':', '-' (IsValidAttrNameChar 0x92239A08), '='
            // and a value, quoted or up to white space or '>'. Without '=' the parse fails.
            int ReadAttribute(HNode* n)
            {
                auto nameChar = [](char16_t c) {
                    return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') ||
                           c == u'_' || c == u':' || c == u'-';
                };
                const size_t nameStart = doc.buffer.size();
                char16_t c;
                while (nameChar(Peek()))
                    if (!Next(c, true))
                        return kFail;
                U16 name = doc.buffer.substr(nameStart);
                doc.buffer.push_back(0);
                SkipWhitespace();
                if (Peek() != u'=')
                    return kFail;
                Skip(1);
                SkipWhitespace();
                const bool quoted = Peek() == u'"';
                if (quoted)
                    Skip(1);
                const size_t valueStart = doc.buffer.size();
                for (;;)
                {
                    if (quoted ? Peek() == u'"' : (IsHtmlSpace(Peek()) || Peek() == u'>'))
                        break;
                    if (!Next(c, true))
                        return kFail;
                }
                if (quoted)
                    Skip(1);
                n->attrs.emplace_back(std::move(name), doc.buffer.substr(valueStart));
                doc.buffer.push_back(0);
                return kOk;
            }

            int ReadTag(); // FUN_92240BF0

            // FUN_92241B10: the root (flags 0x44) holds the document; a failed read deletes the tree.
            bool Parse()
            {
                HNode* root = doc.NewNode();
                root->kind = Kind::kRoot;
                root->flags = 0x44;
                doc.root = root;
                stack.push_back(root);
                while (Peek() != 0)
                {
                    int hr = kOk;
                    // ReadNext 0x92241A58: comments and "<!...>" are skipped; at the end it fails (0x80070026), so a
                    // document ending in a comment is not shown.
                    for (;;)
                    {
                        if (Peek() == 0)
                        {
                            hr = kFail;
                            break;
                        }
                        if (Peek() != u'<')
                        {
                            hr = ReadText();
                            break;
                        }
                        if (Peek(1) != u'!')
                        {
                            hr = ReadTag();
                            break;
                        }
                        hr = Peek(2) == u'-' && Peek(3) == u'-' ? ReadComment() : ReadProcessingInstruction();
                        if (hr < 0)
                            break;
                    }
                    if (hr < 0)
                    {
                        doc.Clear();
                        return false;
                    }
                }
                return true;
            }
        };

        // ---- OnOpen (vtable +0x38) / OnClose (vtable +0x3C) ----

        // Blocks: FUN_9223C8D0 (align left 1 / center 2 / right 4, valign top 8 / middle 0x10 / bottom 0x20, when +0x84).
        void BlockAttributes(HNode* n)
        {
            uint32_t bits = 0;
            if (n->parseAlign84)
                for (const auto& [name, value] : n->attrs)
                {
                    if (IEquals(name, "align"))
                    {
                        if (IEquals(value, "left"))
                            bits |= 1;
                        else if (IEquals(value, "center"))
                            bits |= 2;
                        else if (IEquals(value, "right"))
                            bits |= 4;
                    }
                    else if (IEquals(name, "valign"))
                    {
                        if (IEquals(value, "top"))
                            bits |= 8;
                        else if (IEquals(value, "middle"))
                            bits |= 0x10;
                        else if (IEquals(value, "bottom"))
                            bits |= 0x20;
                    }
                }
            n->align80 = bits;
            // TODO: the style attribute (FUN_9223C768: font-family, font-size, color, shadow; used by FUN_9223F600).
        }

        void OnOpen(HNode* n)
        {
            for (size_t i = 0; i < n->attrs.size(); i++)
            {
                const U16& name = n->attrs[i].first;
                const U16& value = n->attrs[i].second;
                const int idx = int(i);
                switch (n->kind)
                {
                case Kind::kFont: // 0x9223B8E0
                    if (IEquals(name, "size"))
                        n->aSize = idx;
                    else if (IEquals(name, "color"))
                        n->aColor = idx;
                    else if (IEquals(name, "name"))
                        n->aName = idx;
                    else if (IEquals(name, "shadowcolor"))
                        n->aShadow = idx;
                    break;
                case Kind::kBody: // 0x9223C538 (link / alink / vlink: TODO with the A element)
                    if (IEquals(name, "text"))
                        n->aText = idx;
                    else if (IEquals(name, "bgcolor"))
                        n->aBgColor = idx;
                    break;
                case Kind::kTable: // 0x9223DFA8
                    if (IEquals(name, "width"))
                        ParseDim(n->widthDim, value);
                    else if (IEquals(name, "height"))
                        ParseDim(n->heightDim, value);
                    else if (IEquals(name, "bgcolor"))
                        n->aBg = idx;
                    break;
                case Kind::kTr: // 0x9223E0B0
                    if (IEquals(name, "height"))
                        ParseDim(n->heightDim, value);
                    else if (IEquals(name, "bgcolor"))
                        n->aBg = idx;
                    break;
                case Kind::kTd: // 0x9223E188
                    if (IEquals(name, "width"))
                        ParseDim(n->widthDim, value);
                    else if (IEquals(name, "height"))
                        ParseDim(n->heightDim, value);
                    else if (IEquals(name, "colspan"))
                        n->colspan = std::max(WToI(value), 1);
                    else if (IEquals(name, "rowspan"))
                        n->rowspan = std::max(WToI(value), 1);
                    else if (IEquals(name, "bgcolor"))
                        n->aBg = idx;
                    break;
                default:
                    break;
                }
            }
            if (n->flags == 0x41)
                BlockAttributes(n);
            if (n->kind == Kind::kImg)
            {
                // OnOpen 0x9223BFE0: src kept, width / height parsed (sub_92239498), align "middle" 0x10 / "top" 8 into
                // +0x60, teletype "true"; names and values compared without case (sub_9281B360).
                for (size_t i = 0; i < n->attrs.size(); i++)
                {
                    const U16& name = n->attrs[i].first;
                    const U16& value = n->attrs[i].second;
                    if (IEquals(name, "src"))
                        n->aSrc = int(i);
                    else if (IEquals(name, "width"))
                        ParseDim(n->imgW, value);
                    else if (IEquals(name, "height"))
                        ParseDim(n->imgH, value);
                    else if (IEquals(name, "align"))
                    {
                        if (IEquals(value, "middle"))
                            n->valign60 |= 0x10;
                        else if (IEquals(value, "top"))
                            n->valign60 |= 8;
                    }
                    else if (IEquals(name, "teletype") && IEquals(value, "true"))
                        n->teletype = true;
                }
            }
        }

        void OnClose(HNode* n)
        {
            if (n->kind == Kind::kTr)
            {
                // FUN_9223ABC8: the TD children become the row's cells; +0x94 = their colspans' sum.
                HNode* lastCell = nullptr;
                n->cellCount = 0;
                for (HNode* c = n->first; c; c = c->next)
                    if (c->IsTag("td"))
                    {
                        c->link88 = n;
                        n->cellCount += c->colspan;
                        (lastCell ? lastCell->next8c : n->first90) = c;
                        lastCell = c;
                    }
            }
            else if (n->kind == Kind::kTable)
            {
                // FUN_9223C2F0: the TR children are the rows; the columns are as many as the widest row's cells; a
                // column's width is its cells' (percent over pixels, the larger of the same kind); a cell's column is
                // its index in its row, moved right past the cells above that span rows into it.
                HNode* lastRow = nullptr;
                int rows = 0, cols = 0;
                for (HNode* r = n->first; r; r = r->next)
                    if (r->IsTag("tr"))
                    {
                        rows++;
                        cols = std::max(cols, r->cellCount);
                        r->link88 = n;
                        (lastRow ? lastRow->next8c : n->link88) = r;
                        lastRow = r;
                    }
                n->rowCount = rows;
                n->colCount = cols;
                n->cols.assign(size_t(std::max(cols, 0)), Dim{});
                for (HNode* r = n->link88; r; r = r->next8c)
                {
                    int i = 0;
                    for (HNode* c = r->first90; c; c = c->next8c, i++)
                    {
                        c->col = i;
                        if (c->widthDim.type == 0 || i >= cols)
                            continue;
                        Dim& d = n->cols[size_t(i)];
                        if (c->widthDim.type == d.type)
                            d.value = std::max(d.value, c->widthDim.value);
                        else if (c->widthDim.type == 2 || (c->widthDim.type == 1 && d.type != 2))
                            d = c->widthDim;
                    }
                }
                for (HNode* r = n->link88; r; r = r->next8c)
                {
                    int i = 0;
                    for (HNode* c = r->first90; c; c = c->next8c, i++)
                    {
                        int span = c->rowspan;
                        for (HNode* below = r->next8c; --span > 0 && below; below = below->next8c)
                            for (HNode* b = below->first90; b; b = b->next8c)
                                if (b->col >= i)
                                    b->col++;
                    }
                }
            }
        }

        int Reader::ReadTag()
        {
            char16_t c;
            Next(c, false); // '<'
            if (Peek() == u'/')
            {
                Skip(1);
                if (stack.empty())
                    return kUnexpected;
                HNode* top = stack.back();
                if (!top->hasTag)
                {
                    while (Next(c, false))
                        if (c == u'>')
                            break;
                    return kOk;
                }
                // The closing tag must close the innermost open element, else the parse fails.
                for (char16_t t : top->tag)
                {
                    if (!Next(c, false) || Lower(c) != Lower(t))
                        return kFail;
                }
                SkipWhitespace();
                if (Peek() != u'>')
                    return kFail;
                Skip(1);
                OnClose(top);
                stack.pop_back();
                return kOk;
            }
            const size_t nameStart = doc.buffer.size();
            for (;;)
            {
                const char16_t p = Peek();
                if (p == 0 || IsHtmlSpace(p) || p == u'>' || p == u'/')
                    break;
                if (!Next(c, true))
                    return kFail;
            }
            U16 tag = doc.buffer.substr(nameStart);
            doc.buffer.push_back(0);
            HNode* pending = doc.NewNode();
            for (;;)
            {
                SkipWhitespace();
                const char16_t p = Peek();
                if (p == 0 || p == u'>' || p == u'/')
                {
                    if (p == u'/')
                        Skip(1);
                    if (Peek() != u'>')
                        return kUnexpected;
                    Skip(1);
                    MakeElement(pending, tag);
                    pending->hasTag = true;
                    pending->tag = tag;
                    // IsEmpty (vtable +0x14): 1 for BR (0x924C1020), 0 otherwise (0x928C9F60).
                    const bool empty = pending->kind == Kind::kBr;
                    LinkLast(stack.back(), pending);
                    OnOpen(pending);
                    if (empty || p == u'/')
                        OnClose(pending);
                    else
                        stack.push_back(pending);
                    return kOk;
                }
                const int hr = ReadAttribute(pending);
                if (hr < 0)
                    return hr;
            }
        }

        // ---- InitResources (vtable +4) ----

        struct Ctx
        {
            Assets& assets;
            HtmlDocument& doc;
            StyleStack stack;
            std::string basePackage; // the HTML control's package: an IMG's relative src (InitResources 0x9223C1D8)
        };

        Style* NewStyle(HNode* n)
        {
            n->style = std::make_unique<Style>();
            return n->style.get();
        }

        bool InitTree(Ctx& ctx, HNode* n);

        // CHtmlElement::InitResources 0x9223D388: the element's style pushed over its children's.
        bool InitChildren(Ctx& ctx, HNode* n)
        {
            if (n->style)
                ctx.stack.Push(ctx.assets, *n->style);
            bool ok = true;
            for (HNode* c = n->first; c && ok; c = c->next)
                ok = InitTree(ctx, c);
            if (n->style)
                ctx.stack.Pop();
            return ok;
        }

        // Blocks: FUN_9223F848 (the align bits into the style, flags 0x800 / 0x1000), then FUN_9223F600 (the style
        // attribute: TODO) and the children.
        bool InitBlock(Ctx& ctx, HNode* n)
        {
            if (n->align80 != 0)
            {
                Style* s = n->style ? n->style.get() : NewStyle(n);
                s->align = n->align80;
                s->flags &= ~0x1800u;
                if (n->align80 & 7)
                    s->flags |= 0x800;
                if (n->align80 & 0x38)
                    s->flags |= 0x1000;
            }
            return InitChildren(ctx, n);
        }

        // TABLE 0x92240120, TR 0x922401E0, TD 0x922402A0: bgcolor (flag 0x200).
        void BgColorStyle(HNode* n)
        {
            if (n->aBg < 0)
                return;
            auto s = std::make_unique<Style>();
            uint32_t color = 0;
            if (ParseColor(*n->Attr(n->aBg), color, false))
            {
                s->flags |= 0x200;
                s->bgColor = color;
            }
            n->style = std::move(s);
        }

        bool InitTree(Ctx& ctx, HNode* n)
        {
            const State& st = ctx.stack.state;
            const U16* stackName = st.hasName ? &st.name : nullptr;
            switch (n->kind)
            {
            case Kind::kImg:
                // InitResources 0x9223C1D8: the src loaded as a texture brush (sub_922213F0), a relative one against
                // the document's base locator first (sub_92200710 / sub_922007B8). Ours: the control's
                // package (its scene's) as that base.
                n->image = nullptr;
                if (const U16* src = n->Attr(n->aSrc); src && !src->empty())
                {
                    std::string path;
                    for (char16_t c : *src)
                        path.push_back(c < 0x80 ? char(c) : '?');
                    n->image = ctx.assets.LoadImage(path, ctx.basePackage);
                }
                break;
            case Kind::kFont:
            {
                // FUN_9223D728: SIZE (_wtoi; "n%" is n x 0.01 x the current size; 0: the current size) and NAME make a
                // font (flags: the current style bits & 0x1C, 0x20 with a size, 0x40 with a name); COLOR (flag 0x100)
                // and SHADOWCOLOR (0x400, with its alpha).
                if (n->aName < 0 && n->aSize < 0 && n->aColor < 0 && n->aShadow < 0)
                    break;
                auto s = std::make_unique<Style>();
                if (n->aName >= 0 || n->aSize >= 0)
                {
                    uint32_t flags = 0, size = st.size;
                    if (n->aSize >= 0)
                    {
                        const U16& v = *n->Attr(n->aSize);
                        uint32_t value = uint32_t(WToI(v));
                        if (value != 0)
                            flags = 0x20;
                        if (v.find(u'%') != U16::npos)
                            value = uint32_t(int64_t(float(value) * 0.01f * float(st.size))); // DAT_92010888
                        size = value != 0 ? value : st.size;
                    }
                    const U16* name = stackName;
                    if (n->aName >= 0)
                    {
                        flags |= 0x40;
                        name = n->Attr(n->aName);
                    }
                    if (!CreateFont(*s, name, size, (st.flags & 0x1C) | flags))
                        return false;
                }
                uint32_t color = 0;
                if (n->aColor >= 0 && ParseColor(*n->Attr(n->aColor), color, false))
                {
                    s->flags |= 0x100;
                    s->color = color;
                }
                if (n->aShadow >= 0 && ParseColor(*n->Attr(n->aShadow), color, true))
                {
                    s->flags |= 0x400;
                    s->shadow = color;
                }
                n->style = std::move(s);
                break;
            }
            case Kind::kBold: // 0x9223D970
                if (!CreateFont(*NewStyle(n), stackName, st.size, (st.flags & ~6u) | 4))
                    return false;
                break;
            case Kind::kItalic: // 0x9223DA38 (TODO: italic glyphs are not drawn slanted)
                if (!CreateFont(*NewStyle(n), stackName, st.size, (st.flags & ~2u) | 8))
                    return false;
                break;
            case Kind::kUnderline: // 0x9223DB00 (TODO: the underline is not drawn)
                if (!CreateFont(*NewStyle(n), stackName, st.size, (st.flags & ~2u) | 0x10))
                    return false;
                break;
            case Kind::kDropShadow: // 0x9223DBC8 (TODO: the shadow is not drawn, see DrawRun)
                NewStyle(n)->flags |= 0x80;
                break;
            case Kind::kBig: // 0x9223DC60
                if (!CreateFont(*NewStyle(n), stackName, st.size + 2, (st.flags & 0x1C) | 0x20))
                    return false;
                break;
            case Kind::kSmall: // 0x9223DD30
                if (!CreateFont(*NewStyle(n), stackName, st.size > 2 ? st.size - 2 : st.size, (st.flags & 0x1C) | 0x20))
                    return false;
                break;
            case Kind::kBody:
            {
                // 0x9223E388: TEXT (colour, 0x100), BGCOLOR (0x200).
                if (n->aText < 0 && n->aBgColor < 0)
                    break;
                Style* s = NewStyle(n);
                uint32_t color = 0;
                if (n->aText >= 0 && ParseColor(*n->Attr(n->aText), color, false))
                {
                    s->flags |= 0x100;
                    s->color = color;
                }
                if (n->aBgColor >= 0 && ParseColor(*n->Attr(n->aBgColor), color, false))
                {
                    s->flags |= 0x200;
                    s->bgColor = color;
                }
                break;
            }
            case Kind::kTable: case Kind::kTr: case Kind::kTd:
                BgColorStyle(n);
                return InitBlock(ctx, n);
            case Kind::kH:
                // 0x92240360: the heading's size, bold (flags: the current style bits & 0x18 | 0x24).
                if (!CreateFont(*NewStyle(n), stackName, n->hSize88, (st.flags & 0x18) | 0x24))
                    return false;
                return InitBlock(ctx, n);
            case Kind::kP: case Kind::kDiv:
                return InitBlock(ctx, n);
            default:
                break;
            }
            return InitChildren(ctx, n);
        }

        // ---- UpdateLayoutInfo (vtable +0x10) ----

        // FUN_9223AAA0: a run split by an earlier layout takes its pieces back.
        void Rejoin(HNode* run)
        {
            if (!run->splitNext)
                return;
            HNode* lastPiece = run->splitNext;
            while (lastPiece->splitNext)
                lastPiece = lastPiece->splitNext;
            run->end = lastPiece->end;
            run->next = lastPiece->next;
            if (run->next)
                run->next->prev = run;
            else
                run->parent->last = run;
            run->splitNext = nullptr; // the pieces stay in the pool, unlinked
        }

        void UpdateLayoutInfo(Ctx& ctx, HNode* n)
        {
            auto zero = [](HNode* e) { e->m48 = e->m4c = e->mw = e->mh = e->desc = 0; };
            switch (n->kind)
            {
            case Kind::kText:
            {
                // FUN_9223DE08: measured with the current font (CHtmlTextRunElement::Measure 0x9223BC30), the descent
                // from the current metrics (stack +0x28).
                Rejoin(n);
                n->m48 = n->m4c = 0;
                n->runFont = ctx.stack.state.font;
                MeasureRun(ctx.assets, n->runFont, ctx.doc.buffer.data() + n->start, n->end - n->start, n->mw, n->mh);
                n->desc = int(ctx.stack.state.metrics.descent);
                return;
            }
            case Kind::kBr:
                // 0x9223E5D8: no width, the current line height (stack +0x20) and descent.
                n->m48 = n->m4c = n->mw = 0;
                n->mh = int(ctx.stack.state.metrics.lineHeight);
                n->desc = int(ctx.stack.state.metrics.descent);
                break;
            case Kind::kTr: // 0x9223DF70: a row outside a table has no size and lays nothing out
                if (!n->link88)
                {
                    zero(n);
                    return;
                }
                break;
            case Kind::kTd: // 0x9223E348
                if (!n->link88 || !n->link88->link88)
                {
                    zero(n);
                    return;
                }
                break;
            case Kind::kImg: // 0x9223DE98: the image's own size, a pixel width / height (type 1) overriding it; none: 0
                zero(n);
                if (n->image)
                {
                    n->mw = n->image->width;
                    n->mh = n->image->height;
                    if (n->imgW.type == 1)
                        n->mw = n->imgW.value;
                    if (n->imgH.type == 1)
                        n->mh = n->imgH.value;
                    n->m48 = n->mw;
                    n->m4c = n->mh;
                }
                break;
            default:
                break;
            }
            // CHtmlElement::UpdateLayoutInfo 0x9223D6A0.
            if (n->style)
                ctx.stack.Push(ctx.assets, *n->style);
            for (HNode* c = n->first; c; c = c->next)
                UpdateLayoutInfo(ctx, c);
            if (n->style)
                ctx.stack.Pop();
        }

        // ---- Layout (CHtmlLayoutRect / CHtmlLayoutLine) ----

        struct LayoutRect;

        // CHtmlLayoutLine (0x4C bytes, CreateNewLine 0x92246350).
        struct Line
        {
            int x = 0;             // +0: the width laid so far
            int maxW = 0;          // +4: the rect's width
            int height = 0;        // +8
            int desc = 0;          // +0xC: the tallest element's descent
            HNode* tallest = nullptr; // +0x10
            int finalH = 0;        // +0x14
            int minH = 0;          // +0x18
            std::vector<HNode*> elems; // +0x1C list
            LayoutRect* rect = nullptr; // +0x38
            HNode* brk = nullptr;   // +0x3C: where the line may break
            int brkIdx = -1;       // +0x40: the character it breaks before (-1: after the element)
            int brkX = 0;          // +0x44
            char16_t prev = 0;     // +0x48: the previous character
        };

        struct LayoutRect
        {
            std::vector<std::unique_ptr<Line>> lines; // +0 list
            Line* cur = nullptr;   // +0x1C
            int y = 0;             // +0x24
            int left = 0, top = 0, right = 0, bottom = 0; // +0x28 .. +0x34
            int maxW = 0;          // +0x38
            int contentH = 0;      // +0x3C
            StyleStack stack;      // +0x40
            int Width() const { return right - left; }
        };

        struct Layouter
        {
            Assets& assets;
            HtmlDocument& doc;

            // CreateNewLine 0x92246350.
            Line* CreateNewLine(LayoutRect& r)
            {
                auto line = std::make_unique<Line>();
                line->maxW = r.Width();
                line->rect = &r;
                r.lines.push_back(std::move(line));
                return r.lines.back().get();
            }

            // FUN_92245DD0: the line's elements placed in it (bottom-aligned on their descents, or middle / top by
            // their +0x60 or the tallest's), its height the lowest bottom, then moved down by `offset`.
            void PlaceLine(Line& l, int offset)
            {
                l.finalH = 0;
                for (HNode* e : l.elems)
                {
                    if (!(e->flags & 1) && e->h != l.height)
                    {
                        const uint32_t tallFlags = l.tallest ? l.tallest->valign60 : 0;
                        if ((e->valign60 & 0x10) || (tallFlags & 0x10))
                        {
                            const int u = l.height - e->desc - l.desc - e->h;
                            e->y += u / 2; // srawi + addze: toward 0
                        }
                        else if (!((e->valign60 & 8) || (tallFlags & 8)))
                        {
                            const int adjust = l.tallest ? l.desc - e->desc : 0;
                            e->y = e->y - e->h + l.height + adjust;
                        }
                    }
                    l.finalH = std::max(l.finalH, e->h + e->y);
                    e->y += offset;
                }
            }

            // NewLine 0x92246460: a line with elements is finished and a new one started; an empty one is kept.
            void NewLine(LayoutRect& r)
            {
                if (r.cur)
                {
                    if (r.cur->elems.empty())
                        return;
                    PlaceLine(*r.cur, r.y - r.top);
                    r.y += r.cur->finalH;
                }
                r.cur = CreateNewLine(r);
            }

            // Init 0x92246C68: the first line's height is at least `minHeight`.
            void Init(LayoutRect& r, int left, int top, int right, int bottom, int minHeight)
            {
                r.left = left;
                r.top = top;
                r.right = right;
                r.bottom = bottom;
                r.y = top;
                NewLine(r);
                r.cur->minH = r.cur->height = minHeight;
            }

            // RecomputeHeight 0x92245EF8.
            void RecomputeHeight(Line& l)
            {
                l.desc = 0;
                l.height = l.minH;
                for (HNode* e : l.elems)
                {
                    if (l.height < e->h)
                    {
                        l.height = e->h;
                        l.desc = e->desc;
                        l.tallest = e;
                    }
                    l.x = e->x + e->w;
                }
            }

            // FUN_92246278: an element at the line's end (an element that is not a run and ends a line, a BR or an
            // IMG, is where the line may break after).
            void AddToLine(Line& l, HNode* e)
            {
                if (!(e->flags & 2) && (e->flags & 0x31))
                {
                    l.brk = e;
                    l.brkX = 0;
                    l.brkIdx = -1;
                    l.prev = 0;
                }
                e->y = 0;
                e->x = l.x;
                e->w = e->mw;
                e->h = e->mh;
                if (e->h - l.desc > l.height)
                {
                    l.height = e->h;
                    l.desc = e->desc;
                    l.tallest = e;
                }
                l.x += e->w;
                l.elems.push_back(e);
            }

            // CHtmlLayoutLine::AddElement 0x92246BC8.
            void AddElement(LayoutRect& r, HNode* e)
            {
                Line* l = r.cur;
                for (;;)
                {
                    if (l->x + e->mw <= l->maxW)
                    {
                        AddToLine(*l, e);
                        return;
                    }
                    if (l->elems.empty())
                        break;
                    NewLine(r);
                    l = r.cur;
                }
                AddToLine(*l, e);
                NewLine(r);
            }

            // FUN_92240FB8: the run split before character `idx`; the rest a new run after it.
            HNode* Split(HNode* run, int idx)
            {
                HNode* rest = doc.NewNode();
                rest->kind = Kind::kText;
                rest->flags = 0x42;
                rest->start = run->start + idx;
                rest->end = run->end;
                run->end = rest->start;
                run->splitNext = rest;
                rest->parent = run->parent;
                rest->prev = run;
                rest->next = run->next;
                if (run->next)
                    run->next->prev = rest;
                else
                    run->parent->last = rest;
                run->next = rest;
                rest->mw = run->mw;
                rest->mh = run->mh;
                rest->m48 = run->m48;
                rest->m4c = run->m4c;
                rest->desc = run->desc;
                return rest;
            }

            // MoveNodesToNewLine 0x922466D8: the elements from `from` on go to a new line, after `first`.
            int MoveNodes(Line& l, size_t from, HNode* first)
            {
                if (!l.elems.empty() && from == 0)
                    return kOk;
                if (l.elems.empty() && from == SIZE_MAX)
                    return kOk;
                std::vector<HNode*> moved;
                if (from != SIZE_MAX && from < l.elems.size())
                {
                    moved.assign(l.elems.begin() + std::ptrdiff_t(from), l.elems.end());
                    l.elems.resize(from);
                }
                RecomputeHeight(l);
                LayoutRect& r = *l.rect;
                NewLine(r);
                int hr = kOk;
                if (first)
                    hr = Add(r, first);
                for (HNode* e : moved)
                {
                    if (hr < 0)
                        break;
                    hr = Add(r, e);
                }
                return hr;
            }

            // FUN_922467C0: the line breaks where it last could (before character `c`).
            int BreakLine(Line& l, char16_t c)
            {
                HNode* b = l.brk;
                if (!b)
                {
                    NewLine(*l.rect);
                    return kOk;
                }
                const auto at = std::find(l.elems.begin(), l.elems.end(), b);
                if (at == l.elems.end())
                    return kUnexpected;
                size_t idx = size_t(at - l.elems.begin());
                if (l.brkIdx < 0)
                {
                    // After the element, unless `c` may not start a line (GetBreakInfo's first flag).
                    bool noBreakBefore = false, noBreakAfter = false;
                    GetBreakInfo(c, noBreakBefore, noBreakAfter);
                    if (!noBreakBefore)
                        idx++;
                    return MoveNodes(l, idx < l.elems.size() ? idx : SIZE_MAX, nullptr);
                }
                HNode* rest = Split(b, l.brkIdx);
                b->w = l.brkX;
                // vtable +0x50 (0x9223A9F8): the rest measured with the run's font.
                rest->m48 = rest->m4c = 0;
                rest->runFont = b->runFont;
                MeasureRun(assets, rest->runFont, doc.buffer.data() + rest->start, rest->end - rest->start, rest->mw,
                           rest->mh);
                rest->desc = int(MetricsOf(assets, rest->runFont).descent);
                const size_t after = idx + 1;
                if (after < l.elems.size())
                    return MoveNodes(l, after, rest);
                return MoveNodes(l, SIZE_MAX, nullptr);
            }

            // Xui::GetBreakInfo 0x922244D0: the table at 0x92942F58 (0x93 entries of a character, "no break before",
            // "no break after"), binary searched (lo 0, hi 0x92) as the console does.
            static void GetBreakInfo(char16_t c, bool& noBefore, bool& noAfter)
            {
                struct E { char16_t c; uint8_t before, after; };
                static const E kTable[] = {
                    {0x0020,1,0}, {0x0021,1,0}, {0x0022,1,1}, {0x0024,0,1}, {0x0025,1,0}, {0x0027,1,1}, {0x0028,0,1},
                    {0x0029,1,0}, {0x002C,1,0}, {0x002E,1,1}, {0x002F,1,1}, {0x003A,1,0}, {0x003B,1,0}, {0x003F,1,0},
                    {0x005B,0,1}, {0x005C,0,1}, {0x005D,1,0}, {0x007B,0,1}, {0x007D,1,0}, {0x00A2,1,0}, {0x00A3,0,1},
                    {0x00A5,0,1}, {0x00A7,0,1}, {0x00A8,1,0}, {0x00A9,1,0}, {0x00AE,1,0}, {0x00B0,1,0}, {0x00B7,1,1},
                    {0x02C7,1,0}, {0x02C9,1,0}, {0x2013,1,0}, {0x2014,1,0}, {0x2015,1,0}, {0x2016,1,0}, {0x2018,0,1},
                    {0x2019,1,1}, {0x201C,0,1}, {0x201D,1,0}, {0x2022,1,0}, {0x2025,1,0}, {0x2026,1,0}, {0x2027,1,0},
                    {0x2032,1,0}, {0x2033,1,0}, {0x2035,0,1}, {0x2103,1,0}, {0x2236,1,0}, {0x2122,1,0}, {0x2574,1,0},
                    {0x266F,0,1}, {0x3001,1,0}, {0x3002,1,0}, {0x3003,1,0}, {0x3005,1,0}, {0x3008,0,1}, {0x3009,1,0},
                    {0x300A,0,1}, {0x300B,1,0}, {0x300C,0,1}, {0x300D,1,0}, {0x300E,0,1}, {0x300F,1,0}, {0x3010,0,1},
                    {0x3011,1,0}, {0x3012,0,1}, {0x3014,0,1}, {0x3015,1,0}, {0x3016,0,1}, {0x3017,1,0}, {0x301D,0,1},
                    {0x301E,1,0}, {0x301F,1,0}, {0x3041,1,0}, {0x3043,1,0}, {0x3045,1,0}, {0x3047,1,0}, {0x3049,1,0},
                    {0x3063,1,0}, {0x3083,1,0}, {0x3085,1,0}, {0x3087,1,0}, {0x308E,1,0}, {0x3099,1,0}, {0x309A,1,0},
                    {0x309B,1,0}, {0x309C,1,0}, {0x309D,1,0}, {0x309E,1,0}, {0x30A1,1,0}, {0x30A3,1,0}, {0x30A5,1,0},
                    {0x30A7,1,0}, {0x30A9,1,0}, {0x30C3,1,0}, {0x30E3,1,0}, {0x30E5,1,0}, {0x30E7,1,0}, {0x30EE,1,0},
                    {0x30F5,1,0}, {0x30F6,1,0}, {0x30FB,1,0}, {0x30FC,1,0}, {0x30FD,1,0}, {0x30FE,1,0}, {0xFE30,1,0},
                    {0xFE50,1,0}, {0xFE51,1,0}, {0xFE52,1,0}, {0xFE54,1,0}, {0xFE55,1,0}, {0xFE56,1,0}, {0xFE57,1,0},
                    {0xFE59,0,1}, {0xFE5A,1,0}, {0xFE5B,0,1}, {0xFE5C,1,0}, {0xFE5D,0,1}, {0xFE5E,1,0}, {0xFF01,1,0},
                    {0xFF02,1,0}, {0xFF04,0,1}, {0xFF05,1,0}, {0xFF07,1,0}, {0xFF08,0,1}, {0xFF09,1,0}, {0xFF0C,1,0},
                    {0xFF0E,1,0}, {0xFF1A,1,0}, {0xFF1B,1,0}, {0xFF1F,1,0}, {0xFF20,0,1}, {0xFF3B,0,1}, {0xFF3D,1,0},
                    {0xFF40,1,0}, {0xFF5B,0,1}, {0xFF5C,1,0}, {0xFF5D,1,0}, {0xFF5E,1,0}, {0xFF61,1,0}, {0xFF64,1,0},
                    {0xFF70,1,0}, {0xFF9E,1,0}, {0xFF9F,1,0}, {0xFFE0,1,1}, {0xFFE1,0,1}, {0xFFE5,0,1}, {0xFFE6,0,1},
                };
                noBefore = noAfter = false;
                if (c == 0)
                    return;
                int lo = 0, hi = 0x92;
                while (lo <= hi)
                {
                    const int mid = (lo + hi) / 2;
                    const E& e = kTable[mid];
                    if (e.c == c)
                    {
                        noBefore = e.before != 0;
                        noAfter = e.after != 0;
                        return;
                    }
                    if (e.c < c)
                        lo = mid + 1;
                    else
                        hi = mid - 1;
                }
            }

            // IsValidWordBreakChar 0x92245CF8: whether a line may break before `c` (after `prev`).
            static bool IsValidWordBreakChar(char16_t c, char16_t prev)
            {
                if (c == u' ' && prev == u' ')
                    return true;
                bool prevBefore = false, prevAfter = false;
                GetBreakInfo(prev, prevBefore, prevAfter);
                if (prevAfter)
                    return false;
                bool cBefore = false, cAfter = false;
                GetBreakInfo(c, cBefore, cAfter);
                if (prev == u' ' || (prev >= 0x3040 && prev < 0xF000) || prev >= 0xFF66)
                    return !cBefore;
                return prevBefore && !cBefore;
            }

            // FUN_92246900: a text run laid character by character with the current font (stack +0x1C); the line
            // breaks before the last character where IsValidWordBreakChar allows it; with no such place the word runs
            // on past the edge to the next one. At a line's start the run's leading white space is skipped.
            int LayoutText(Line& l, HNode* run)
            {
                const XFont& font = l.rect->stack.state.font;
                int x = l.x;
                run->skip = 0;
                const int n = run->end - run->start;
                const char16_t* s = doc.buffer.data() + run->start;
                if (l.elems.empty())
                    while (run->skip < n && IsHtmlSpace(s[run->skip]))
                        run->skip++;
                int i = run->skip;
                if (i == n)
                    return kOk;
                char16_t c = 0;
                for (; i < n; i++)
                {
                    c = s[i];
                    const int adv = Advance(assets, font, c); // export_10342 0x92226C28 [4], ceiled
                    if (IsValidWordBreakChar(c, l.prev))
                    {
                        l.brk = run;
                        l.brkIdx = i;
                        l.brkX = x - l.x;
                    }
                    // TODO: the console tests max(advance, (int)(metrics[2] + 0.5)) against the width (0x92246A40:
                    // XUICharMetrics [2], the glyph's right extent from Graphics::GetCharMetrics, not read); the advance
                    // alone is used here.
                    const int extent = adv;
                    if (l.maxW < extent + x)
                    {
                        if (!IsHtmlSpace(c))
                        {
                            if (l.brk)
                                return BreakAt(l, run, c);
                            // No place to break yet: the word goes on (x past the edge) to the next one.
                            for (; i < n; i++)
                            {
                                c = s[i];
                                x += Advance(assets, font, c);
                                if (IsValidWordBreakChar(c, l.prev))
                                {
                                    l.brk = run;
                                    l.brkIdx = i;
                                    l.brkX = x - l.x;
                                    run->w = x - l.x;
                                    break;
                                }
                                l.prev = c;
                            }
                            return BreakAt(l, run, c);
                        }
                    }
                    else
                        x += adv;
                    l.prev = c;
                }
                run->mw = x - l.x;
                run->w = x - l.x;
                AddToLine(l, run);
                return kOk;
            }

            // 0x92246BA0: the run added as measured, then the line broken.
            int BreakAt(Line& l, HNode* run, char16_t c)
            {
                AddToLine(l, run);
                return BreakLine(l, c);
            }

            // CHtmlLayoutRect::Add 0x92247110.
            int Add(LayoutRect& r, HNode* e)
            {
                if (e->flags & 8)
                    return kOk;
                if (e->IsTag("table"))
                    return LayoutTable(r, e);
                if (e->flags & 1)
                    return LayoutBlock(r, e);
                if (e->style)
                    r.stack.Push(assets, *e->style);
                int hr = kOk;
                if (!(e->flags & 4))
                {
                    if (!(e->flags & 2))
                        AddElement(r, e);
                    else
                        hr = LayoutText(*r.cur, e);
                    if (hr >= 0 && (e->flags & 0x10))
                        NewLine(r);
                }
                for (HNode* c = e->first; c && hr >= 0; c = c->next)
                    hr = Add(r, c);
                if (e->style)
                    r.stack.Pop();
                return hr;
            }

            // FUN_92245F58: the last line finished, the content height kept, the lines aligned (2 centre, 4 right).
            void Finish(LayoutRect& r, uint32_t align)
            {
                PlaceLine(*r.cur, r.y - r.top);
                r.y += r.cur->finalH;
                r.contentH = r.y - r.top;
                if (align == 0)
                    return;
                for (auto& line : r.lines)
                {
                    const int w = line->x;
                    int shift = 0, extent = w;
                    if (align & 2)
                    {
                        shift = (r.Width() - w) / 2; // toward 0
                        extent = shift + w;
                    }
                    else if (align & 4)
                    {
                        extent = r.Width();
                        shift = extent - w;
                    }
                    r.maxW = std::max(r.maxW, extent);
                    for (HNode* e : line->elems)
                        e->x += shift;
                }
            }

            // LayoutBlockElement 0x92247268.
            int LayoutBlockElement(LayoutRect& r, HNode* e)
            {
                if (e->style)
                    r.stack.Push(assets, *e->style);
                if (!(e->flags & 4) && (e->flags & 0x10))
                    NewLine(r);
                int hr = kOk;
                for (HNode* c = e->first; c && hr >= 0; c = c->next)
                    hr = Add(r, c);
                Finish(r, r.stack.state.align);
                if (e->style)
                    r.stack.Pop();
                return hr;
            }

            // GetMargins (vtable +0x4C): P and H1..H6 0x9223ADC0 {0, 15, 0, 15}; DIV and the others 0x9288BF90 {0}.
            static void Margins(const HNode* e, int m[4])
            {
                const bool p = e->kind == Kind::kP || e->kind == Kind::kH;
                m[0] = 0;
                m[1] = p ? 15 : 0;
                m[2] = 0;
                m[3] = p ? 15 : 0;
            }

            // FUN_92246D20: a block (P, DIV, H) in its own rect inside its margins. Its base height (vtable +0x50) is 0
            // for these (0x928C9F60).
            int LayoutBlock(LayoutRect& r, HNode* e)
            {
                NewLine(r);
                int m[4];
                Margins(e, m);
                const int baseHeight = 0;
                LayoutRect sub;
                Init(sub, 0, 0, r.Width() - m[2] - m[0], r.bottom - m[3] - m[1] - r.y, baseHeight);
                sub.stack = r.stack; // FUN_92246208
                const int hr = LayoutBlockElement(sub, e);
                if (hr < 0)
                    return hr;
                e->x = r.left + m[0];
                e->y = m[1] + r.y;
                e->w = sub.Width();
                int h = sub.contentH + m[3];
                if (h <= baseHeight)
                    h = baseHeight;
                e->h = e->contentH = h;
                e->contentW = sub.maxW;
                r.y += h + m[1];
                r.maxW = std::max(r.maxW, sub.maxW);
                CreateNewLine(r);
                return kOk;
            }

            static int DimValue(const Dim& d, int whole)
            {
                return d.type == 0 ? whole : d.type == 1 ? d.value : d.value * whole / 100;
            }

            // FUN_92246F28: a table in its own rect (its WIDTH / HEIGHT, else the rect's).
            int LayoutTable(LayoutRect& r, HNode* t)
            {
                NewLine(r);
                const int width = DimValue(t->widthDim, r.Width());
                const int height = DimValue(t->heightDim, r.bottom - r.top);
                LayoutRect sub;
                Init(sub, 0, 0, width, height, 0);
                sub.stack = r.stack;
                const int hr = LayoutTableBody(sub, t);
                if (hr < 0)
                    return hr;
                PlaceLine(*sub.cur, sub.y - sub.top);
                sub.y += sub.cur->finalH;
                t->x = r.left;
                t->y = r.y;
                t->w = width;
                const int content = sub.y - sub.top;
                t->h = t->heightDim.type != 0 && content < height ? height : content;
                t->contentH = t->h;
                t->contentW = sub.maxW;
                r.y += t->h;
                r.maxW = std::max(r.maxW, sub.maxW);
                CreateNewLine(r);
                return kOk;
            }

            // FUN_922464E8: the columns' widths (pixels or percent of the table; the rest shared by the columns
            // without one), the TR children laid out, the cells spanning rows made as tall as their rows.
            int LayoutTableBody(LayoutRect& r, HNode* t)
            {
                if (t->style)
                    r.stack.Push(assets, *t->style);
                if (!(t->flags & 4) && (t->flags & 0x10))
                    NewLine(r);
                int fixed = 0;
                t->autoCols = 0;
                for (const Dim& d : t->cols)
                {
                    if (d.type == 0)
                        t->autoCols++;
                    else
                        fixed += DimValue(d, r.Width());
                }
                t->remaining = r.Width() - fixed;
                int hr = kOk;
                for (HNode* c = t->first; c && hr >= 0; c = c->next)
                    if (c->IsTag("tr"))
                        hr = LayoutRow(r, c);
                for (HNode* row = t->link88; row; row = row->next8c)
                    for (HNode* cell = row->first90; cell; cell = cell->next8c)
                        if (cell->rowspan > 1)
                        {
                            cell->rowspanOwner = t;
                            int span = cell->rowspan;
                            for (HNode* below = row->next8c; --span > 0 && below; below = below->next8c)
                                cell->h += below->h;
                        }
                if (t->style)
                    r.stack.Pop();
                return hr;
            }

            // FUN_922475A8: a row in its own rect (its HEIGHT, else the table's), its cells laid out, every cell as
            // tall as the row and its content moved down for valign middle (half) / bottom.
            int LayoutRow(LayoutRect& r, HNode* row)
            {
                NewLine(r);
                const int rowHeight = DimValue(row->heightDim, r.bottom - r.top);
                LayoutRect sub;
                Init(sub, 0, 0, r.Width(), rowHeight, 0);
                sub.stack = r.stack;
                const int hr = LayoutCells(sub, row);
                if (hr < 0)
                    return hr;
                PlaceLine(*sub.cur, sub.y - sub.top);
                sub.y += sub.cur->finalH;
                row->x = r.left;
                row->y = r.y;
                row->w = r.Width();
                const int content = sub.y - sub.top;
                row->h = row->heightDim.type != 0 && content < rowHeight ? rowHeight : content;
                row->contentH = row->h;
                row->contentW = sub.maxW;
                if (row->style)
                    r.stack.Push(assets, *row->style);
                for (HNode* cell = row->first; cell; cell = cell->next)
                {
                    if (!cell->IsTag("td"))
                        continue;
                    const int h = row->h;
                    if (cell->style)
                        r.stack.Push(assets, *cell->style);
                    const uint32_t a = r.stack.state.align;
                    if ((a & 0x30) && cell->h < h)
                    {
                        int shift = h - cell->h;
                        if (a & 0x10)
                            shift >>= 1;
                        ShiftCellContent(cell, shift);
                    }
                    if (cell->style)
                        r.stack.Pop();
                    cell->h = h;
                }
                if (row->style)
                    r.stack.Pop();
                r.y += row->h;
                r.maxW = std::max(r.maxW, sub.maxW);
                CreateNewLine(r);
                return kOk;
            }

            // 0x922477EC .. 0x92247854: the cell's laid-out elements moved down: elements with flag 4 are walked into,
            // others moved, then their next sibling; the walk ends at an element with no next sibling or at the cell
            // (and, as the console's, climbs past the cell when a container ends the cell's last branch).
            static void ShiftCellContent(HNode* cell, int shift)
            {
                HNode* n = cell->first;
                while (n && n != cell)
                {
                    if (n->flags & 4)
                    {
                        if (n->first)
                            n = n->first;
                        else if (n->next)
                            n = n->next;
                        else
                        {
                            HNode* p = n->parent;
                            if (p == cell)
                                return;
                            while (p && !p->next)
                                p = p->parent;
                            if (!p)
                                return;
                            n = p->next;
                        }
                        continue;
                    }
                    n->y += shift;
                    n = n->next;
                }
            }

            // FUN_92247318: the row's cells side by side, each in its own rect as wide as its columns (a column without
            // a width: the table's free width over those columns); the row as tall as its tallest cell.
            int LayoutCells(LayoutRect& r, HNode* row)
            {
                if (row->style)
                    r.stack.Push(assets, *row->style);
                int hr = kOk;
                if (!(row->flags & 4) && (row->flags & 0x10))
                    NewLine(r);
                HNode* table = row->link88;
                if (!table)
                    hr = kUnexpected;
                else if (table->colCount > 0)
                {
                    int x = r.left, tallest = 0, widest = 0, col = 0;
                    // The console's loop only ends with the last cell; a cell whose column it never reaches would
                    // hold it forever. Bounded here.
                    const int guard = table->colCount + 4096;
                    for (HNode* cell = row->first90; cell && col < guard;)
                    {
                        int w = 0;
                        for (int k = 0; k < cell->colspan && col + k < table->colCount; k++)
                        {
                            const Dim& d = table->cols[size_t(col + k)];
                            w += d.type == 0 ? table->remaining / table->autoCols : DimValue(d, r.Width());
                        }
                        if (cell->col == col)
                        {
                            LayoutRect sub;
                            Init(sub, 0, 0, w, r.bottom, 0);
                            sub.stack = r.stack;
                            hr = LayoutBlockElement(sub, cell);
                            if (hr < 0)
                                break;
                            cell->x = x;
                            cell->y = r.y;
                            cell->w = sub.Width();
                            cell->h = cell->contentH = sub.contentH;
                            cell->contentW = sub.maxW;
                            tallest = std::max(tallest, cell->h);
                            widest = std::max(widest, sub.maxW);
                            cell = cell->next8c;
                        }
                        x += w;
                        col++;
                    }
                    if (hr >= 0)
                    {
                        r.y += tallest;
                        r.maxW = std::max(r.maxW, widest);
                    }
                }
                if (row->style)
                    r.stack.Pop();
                return hr;
            }

            // FUN_92241C10: the root in the rect {0, 0, w, h}.
            void LayoutRoot(int width, int height)
            {
                LayoutRect r; // its style stack in CHtmlStyleEffectiveState's defaults (FUN_9223F9D0)
                Init(r, 0, 0, width, height, 0);
                if (Add(r, doc.root) >= 0)
                {
                    Finish(r, 0);
                    doc.root->contentH = r.contentH;
                    doc.root->contentW = r.maxW;
                    doc.root->w = width;
                    doc.root->h = height;
                }
            }
        };

        // ---- Render (vtable +0xC) ----

        struct IRect { int l = 0, t = 0, r = 0, b = 0; };

        // FUN_9223A638: the characters of a subtree (vtable +0x34: a run's length past its skipped white space), walked
        // as the console walks it.
        int CharCount(const HNode* top)
        {
            auto len = [](const HNode* e) { return e->kind == Kind::kText ? e->end - e->skip - e->start : 0; };
            int total = len(top);
            const HNode* n = top->first;
            while (n)
            {
                total += len(n);
                if (n->first)
                {
                    n = n->first;
                    continue;
                }
                if (n->next)
                {
                    n = n->next;
                    continue;
                }
                const HNode* p = n->parent;
                if (p == top || !p)
                    return total;
                while (p && !p->next)
                    p = p->parent;
                if (!p)
                    return total;
                n = p->next;
            }
            return total;
        }
    }

    namespace
    {
        std::mutex g_htmlMutex; // the overlay is drawn in bands on several threads
    }

    // The element's document parsed from its text, its resources made and laid out in {0, 0, w, h}: what render and
    // measure both do first. Null when there is nothing to draw (no tree, or InitResources failed). Called with
    // g_htmlMutex held.
    std::shared_ptr<HtmlDocument> Element::PrepareHtml(Assets& assets)
    {
        const int width = int(Width()), height = int(Height());
        std::shared_ptr<HtmlDocument> doc;
        {
            if (!html_)
                html_ = std::make_shared<HtmlDocument>();
            doc = html_;
            // XuiHtmlPresenter (FUN_9223FBE0) draws its control's text (XuiHtmlControl, XuiHtmlSetText 0x922F1770 on
            // the control): the control's "Text".
            Element* control = className_ == "XuiHtmlPresenter" ? Control() : nullptr;
            const std::string text = className_ == "XuiHtmlPresenter" ? (control ? control->GetString("Text") : std::string())
                                                                     : GetString("Text");
            if (doc->source != text)
            {
                // FUN_92243C38: a changed text is parsed again (FUN_92243960); a failed parse leaves no tree.
                doc->Clear();
                doc->source = text;
                if (!text.empty())
                {
                    const U16 source = FromUtf8(text);
                    Reader reader{ source, *doc };
                    reader.Parse();
                }
            }
            if (!doc->root)
                return nullptr;
            if (!doc->inited)
            {
                // FUN_922439D0: the root's default style, then InitResources over the tree.
                doc->inited = true;
                auto style = std::make_unique<Style>();
                CreateFont(*style, nullptr, 14, 0x62);
                style->color = 0xFF000000;
                style->shadow = 0xFFFFFFFF;
                style->flags |= 0x500;
                doc->root->style = std::move(style);
                Ctx ctx{ assets, *doc, {}, control ? control->BasePackage() : BasePackage() };
                doc->initFailed = !InitTree(ctx, doc->root);
                doc->laidOut = false;
            }
            if (doc->initFailed) // FUN_92245298 draws nothing when FUN_92243B30 fails
                return nullptr;
            if (!doc->laidOut || doc->width != width || doc->height != height)
            {
                // FUN_92243B90: UpdateLayoutInfo over the tree, then the layout in {0, 0, w, h}.
                Ctx ctx{ assets, *doc, {} };
                UpdateLayoutInfo(ctx, doc->root);
                Layouter layouter{ assets, *doc };
                layouter.LayoutRoot(width, height);
                doc->laidOut = true;
                doc->width = width;
                doc->height = height;
            }
        }
        return doc;
    }

    bool Element::MeasureHtml(Assets& assets, float& width, float& height)
    {
        // XuiHtmlElement's measure 0x3D (its handler FUN_9223B550, which XuiHtmlPresenter's FUN_9223B6E8 falls back
        // to): FUN_92245428, the document readied and laid out at the element's size, then the element's width and
        // the root's content height (root +0x54, set by the layout FUN_92241C10). No tree: not answered.
        std::lock_guard lock(g_htmlMutex);
        const std::shared_ptr<HtmlDocument> doc = PrepareHtml(assets);
        if (!doc)
            return false;
        width = Width();
        height = float(doc->root->contentH);
        return true;
    }

    void Element::RenderHtml(Assets& assets, Surface& canvas, const Affine& world, float opacity, const ClipRect& clip)
    {
        const int width = int(Width()), height = int(Height());
        std::shared_ptr<HtmlDocument> doc;
        {
            std::lock_guard lock(g_htmlMutex);
            doc = PrepareHtml(assets);
        }
        if (!doc)
            return;

        // FUN_92245298: the root drawn with the clip {0, 0, w, h} and TeletypeCount characters (negative: all).
        int64_t teletype = GetInt("TeletypeCount", -1);
        int remaining = teletype < 0 ? INT_MAX : int(std::min<int64_t>(teletype, INT_MAX));
        const float scale = std::sqrt(std::abs(world.a * world.d - world.b * world.c));
        const uint32_t factor = renderFactor_;
        StyleStack stack;

        // CHtmlTextRunElement's Render (FUN_9223B9F8): the run's characters (past its skipped white space, at most the
        // TeletypeCount left) drawn as XUIFONT::DrawText draws one line (flags: the stack's +0x4C | 0x20) in the rect
        // {left, 0, right, bottom} at (x, y): the element clipped to the clip rect, a run above the clip's top moved
        // down by what is cut; the current font (stack +0x1C) and colour (stack +0x44 with the render's alpha:
        // CHtmlStyleStack::Apply 0x92239630).
        auto drawRun = [&](const HNode* run, const Affine& parent, const IRect& c) {
            if (remaining <= 0)
                return;
            const float left = run->x < 0 ? float(-run->x) : 0.0f;
            const int right = c.r <= run->w + run->x ? c.r - run->x : run->w;
            const float top = run->y < c.t ? float(c.t - run->y) : 0.0f;
            const int bottom = c.b <= run->h + run->y ? c.b - run->y : run->h;
            const Affine m = Affine::Translate(float(run->x), float(run->y) + top).Then(parent);
            const int length = run->end - run->skip - run->start;
            const int count = std::min(remaining, length);
            remaining -= count;
            const State& st = stack.state;
            if (!st.hasFont || count <= 0)
                return;
            // TODO: the drop shadow (flag 1 from DS): Apply's second call (0x92239674, XuiSetColorFactor with stack
            // +0x48) is not read; no shadow is drawn.
            const XFont& font = st.font;
            const float ppem = font.PixelsPerEm();
            const int boxWidth = right - int(left);
            if (boxWidth <= 0 || bottom < 0)
                return;
            const std::u16string chars(doc->buffer.data() + run->start + run->skip, size_t(count));
            const uint32_t style = 0x20 | (font.Bold() ? 4u : 0u); // a bold font: Font::PixelAdvance's bold
            const std::vector<TextLine> lines = BreakLines(assets, chars, style, boxWidth, ppem, &font.typeface);
            if (lines.empty())
                return;
            Font& face = assets.TypefaceFont(font.typeface);
            const float ascent = float(face.AscentFor(font.Bold())) * ppem / float(face.UnitsPerEm());
            Rgba color = ArgbToRgba(MulColor(0xFF000000u | (st.color & 0xFFFFFF), factor));
            color.a *= opacity;
            float penX = left;
            const TextLine& line = lines.front();
            for (size_t i = line.start; i < line.start + line.count; i++)
            {
                const char16_t ch = chars[i];
                Font& f = assets.FontFor(font.typeface, ch);
                const GlyphBitmap& g = f.Rasterize(f.GlyphIndex(ch), ppem / float(f.UnitsPerEm()) * scale, 0.0f, 0.0f);
                if (g.width != 0)
                {
                    const Image& image = GlyphTexture(g);
                    const Vec2 p = m.Apply({ penX, ascent });
                    const Affine turn{ m.a / scale, m.b / scale, m.c / scale, m.d / scale, p.x, p.y };
                    canvas.DrawImage(image, Affine::Translate(float(g.left - 1), float(g.top - 1)).Then(turn), color,
                                     clip);
                }
                penX += float(f.PixelAdvance(f.GlyphIndex(ch), ppem, font.Bold()));
            }
        };

        // CHtmlElement's Render 0x9223D418: the element's style pushed; an element with flag 0x40 clips to itself
        // (FUN_92239FF8, in its own coordinates, its +0x5C scroll applied); its background (CHtmlStyle::PreRender
        // 0x9223B7C0, flag 0x200: the clip rect filled); its children translated by (x, y - scroll), those with
        // flag 0x40 outside the clip's rows skipped (their characters counted off the TeletypeCount), flag 8 never.
        std::function<void(const HNode*, const Affine&, const IRect&)> renderNode;
        renderNode = [&](const HNode* e, const Affine& parent, const IRect& c) {
            if (remaining < 1)
                return;
            if (e->kind == Kind::kText)
            {
                drawRun(e, parent, c);
                return;
            }
            if (e->kind == Kind::kImg)
            {
                // Render 0x9223BCD8: with an image (and, teletype, characters left) the image stretched over the
                // element's box {x, y, w, h}, the part inside the clip rect drawn (its texture coordinates cut to
                // match), white with the render's alpha; a teletype image counts one character (vtable +0x34).
                if (e->image && e->w > 0 && e->h > 0 && (!e->teletype || remaining > 0))
                {
                    const float x0 = float(std::max(e->x, c.l)), x1 = float(std::min(e->x + e->w, c.r));
                    const float y0 = float(std::max(e->y, c.t)), y1 = float(std::min(e->y + e->h, c.b));
                    if (x1 > x0 && y1 > y0)
                    {
                        const float sx = float(e->image->width) / float(e->w), sy = float(e->image->height) / float(e->h);
                        const Affine toDevice = Affine{ 1.0f / sx, 0, 0, 1.0f / sy, float(e->x), float(e->y) }.Then(parent);
                        Rgba tint = ArgbToRgba(MulColor(0xFFFFFFFFu, factor));
                        tint.a *= opacity;
                        canvas.DrawImagePart(*e->image, (x0 - float(e->x)) * sx, (y0 - float(e->y)) * sy,
                                             (x1 - float(e->x)) * sx, (y1 - float(e->y)) * sy, toDevice, tint, clip);
                    }
                    if (e->teletype)
                        remaining -= 1;
                }
                return;
            }
            if (e->style)
                stack.Push(assets, *e->style);
            IRect local = c;
            if (e->flags & 0x40)
            {
                local.l = std::max(e->x, c.l);
                local.r = std::min(e->w + e->x, c.r);
                local.t = std::max(e->y, c.t);
                local.b = std::min(e->h + e->y, c.b);
                local.l -= e->x;
                local.r -= e->x;
                local.t = local.t - e->y + e->scroll;
                local.b = local.b - e->y + e->scroll;
                local.r = std::max(local.r, local.l);
                local.b = std::max(local.b, local.t);
            }
            const Affine m = Affine::Translate(float(e->x), float(e->y - e->scroll)).Then(parent);
            if (e->style && (e->style->flags & 0x200))
            {
                // INFER: XuiFillRect's solid brush (the background colour) times the DC colour PreRender sets first,
                // the render's alpha over white (0x9223B7E8).
                Paint paint;
                paint.color = ArgbToRgba(MulColor(e->style->bgColor, factor));
                paint.color.a *= opacity;
                const std::vector<Vec2> quad = {
                    m.Apply({ float(local.l), float(local.t) }), m.Apply({ float(local.r), float(local.t) }),
                    m.Apply({ float(local.r), float(local.b) }), m.Apply({ float(local.l), float(local.b) }) };
                canvas.FillPaint(quad, paint, clip);
            }
            for (const HNode* child = e->first; child && remaining > 0; child = child->next)
            {
                if ((child->flags & 0x40) && !(local.t <= child->h + child->y && child->y < local.b))
                {
                    remaining -= CharCount(child);
                    continue;
                }
                if (child->flags & 8)
                    continue;
                IRect childClip = local;
                if (child->rowspanOwner)
                    childClip.b = std::min(c.b, child->rowspanOwner->h - e->h + local.b);
                renderNode(child, m, childClip);
            }
            if (e->style)
                stack.Pop();
        };
        renderNode(doc->root, world, IRect{ 0, 0, width, height });
    }
}
