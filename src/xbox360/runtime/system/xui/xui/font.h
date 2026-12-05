#pragma once

// The console's system fonts (.xtt, e.g. xenonclatin.xtt = "Xbox TC", the Guide's Latin face) and a glyph rasteriser.
//
// .xtt ("xttf"): a 0x118-byte header (u32 at 0x10C: compressed size of the table directory, u32 at 0x110: its size),
// then the zlib-compressed sfnt table directory with its tables (cmap, head, hhea, hmtx, name, ... and xchk, xttf,
// xloc, xglf). The glyph outlines (TrueType glyf records) are not in the directory: the xglf entry's offset is a file
// offset, where 4 KiB pages of independent zlib streams follow; xloc holds one u32 per glyph (+1): page << 16 |
// offset inside the inflated page. Glyphs are rasterised from their outlines without hinting, with exact area coverage.

#include <cmath>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace xui
{
    struct GlyphBitmap
    {
        int left = 0, top = 0;      // offset of the bitmap from the pen position (pixels, y down)
        int width = 0, height = 0;
        std::vector<uint8_t> coverage; // 0-255
    };

    class Font
    {
    public:
        bool Load(std::vector<uint8_t> data, std::string& error);

        const std::string& Name() const { return name_; }
        int UnitsPerEm() const { return unitsPerEm_; }
        int Ascent() const { return ascent_; }   // font units, up
        int Descent() const { return descent_; } // font units, negative
        int LineGap() const { return lineGap_; }
        // The font's line height at `pixelsPerEm` (17559 dash.xex's XUI, statically linked): XUIFONT's height
        // (font+0x34, set at 0x92226F4C: the renderer's GetFontMetrics line height minus fBaselineAdjust times it;
        // the dash registers every typeface with fBaselineAdjust 0: FUN_922655D8, FUN_9235D940) is GdipFont's line
        // height (GdipFont::Init 0x9222A120: XGdipGetFontLineHeight 0x9222EE50 / 8 of the font made at 8 x
        // dpi 96 x pt / 72) = size x (hhea ascender - descender + lineGap) / head unitsPerEm (TrueType_Load
        // 0x922316D0 keeps that sum at +0x16C). A bold font (XFont flag 2, TextStyle 4) adds BoldExtra() units
        // (XGdipGetFontLineHeight 0x9222EE50: + ceil(XFont+0x18 x 2.0), XFont+0x18 = unitsPerEm x 0.0122 from
        // XFont_Initialize 0x9222E740). Not modelled: the max with the fallback typeface's height (0x92226F6C); all
        // the system fonts (xenonclatin, xenonjklatin, SegoeXbox-Light) have the same hhea (2210 / -514 / 0 of 2048).
        float LineHeight(float pixelsPerEm, bool bold = false) const
        {
            return pixelsPerEm * float(ascent_ - descent_ + lineGap_ + (bold ? BoldExtra() : 0)) / float(unitsPerEm_);
        }
        // The ascent glyph cells are placed from (XUIFONT+0xE4, FUN_92226758 0x922268D8; GdipFont::Init's +0x1C):
        // XGdipGetFontMaxAscent (0x9222EFB0) adds BoldExtra() for a bold font as the line height does, so a bold
        // line's baseline is that much lower; the descent (XGdipGetFontMaxDescent 0x9222F058) adds nothing.
        int AscentFor(bool bold) const { return ascent_ + (bold ? BoldExtra() : 0); }
        // A bold font's extra units: ceil(unitsPerEm x 0.0122 x 2) (XFont_Initialize 0x9222E6A8; 50 of 2048).
        int BoldExtra() const { return int(std::ceil(float(unitsPerEm_) * 0.0122f * 2.0f)); }

        uint32_t GlyphIndex(char32_t c) const;
        int Advance(uint32_t glyph) const; // font units
        // A character's advance in whole pixels as XUI 17559 measures and places it (XUIFONT::GetGlyphAdvance
        // 0x92227378: the glyph cache's +2, FUN_92226758 = ceil of GdipFontRenderer::GetCharMetrics' advance): the
        // font is made at 8 x the size (GdipFont::Init 0x9222A120), its scale (XFont_SetupMetadata 0x9222E820) =
        // (0x10000 x size in 1/16 px) / (unitsPerEm x 16); XFont_GetCharAdvance (0x9222F360) = (scale x (units +
        // bold extra) + 0x800) >> 12 in 1/16 px, the bold extra = ceil(unitsPerEm x 0.0122 x 2) units (XFont_Initialize
        // 0x9222E6A8; XFont flag 2 = TextStyle 4: XuiCreateFont keeps style & 0xE, 0x922275E0, GdipFontRenderer::
        // CreateFont 0x9222A894 maps 2 to flag 1 (italic) and 4 to flag 2); XGdipGetCharAdvance
        // (0x9222FF40) rounds that up to whole font pixels, GdipFont::GetCharAdvance (0x922297B0) x 0.125.
        int PixelAdvance(uint32_t glyph, float pixelsPerEm, bool bold) const;
        // `scale` = pixels per font unit; (subX, subY) (0..1) the fractional position of the pen / baseline, so the
        // bitmap is placed at whole pixels (offsets relative to floor(pen), floor(baseline)).
        const GlyphBitmap& Rasterize(uint32_t glyph, float scale, float subX, float subY);

    private:
        struct Point { float x, y; bool on; };
        bool GlyphData(uint32_t glyph, const uint8_t*& data, size_t& size);
        void Outline(uint32_t glyph, std::vector<std::vector<Point>>& contours, int depth);
        const uint8_t* Table(const char* tag, size_t& size) const;

        std::vector<uint8_t> file_, directory_;
        std::map<std::string, std::pair<uint32_t, uint32_t>> tables_;
        std::vector<uint32_t> locations_;
        std::map<uint32_t, std::vector<uint8_t>> pages_;
        size_t glyphBase_ = 0, glyphSize_ = 0;
        std::map<char32_t, uint32_t> cmap_;
        std::vector<uint16_t> advances_;
        std::string name_;
        int unitsPerEm_ = 2048, ascent_ = 0, descent_ = 0, lineGap_ = 0;
        std::map<uint64_t, GlyphBitmap> cache_;
        std::mutex cacheMutex_; // the overlay is drawn in bands on several threads (cache_ and pages_)
    };
}
